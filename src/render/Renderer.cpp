#include <brunner/render/Renderer.hpp>

#include <brunner/platform/ThreadName.hpp>

#include <algorithm>
#include <type_traits>
#include <utility>

namespace brunner::render
{
    namespace
    {
        // A batch goes to the render thread at each present, or sooner once it holds this
        // much, so that the render thread starts on a long frame before it ends.
        constexpr std::size_t BatchCommands = 1024;
        constexpr std::size_t BatchBytes = 4 << 20;
        // Frames recorded but not yet carried out that recording may run ahead by.
        constexpr std::uint32_t FramesAhead = 1;

        template <typename... Ts>
        struct Overloads : Ts...
        {
            using Ts::operator()...;
        };
    }

    std::size_t hashOf(const PipelineDescription& description) noexcept
    {
        // FNV-1a over the fields; the attributes and bindings past their counts are left
        // out, as equality still compares them.
        std::uint64_t hash = 14695981039346656037ull;
        const auto mix = [&hash](std::uint64_t value)
        {
            for (int i = 0; i < 8; i++)
            {
                hash = (hash ^ (value & 0xFF)) * 1099511628211ull;
                value >>= 8;
            }
        };
        mix(description.VertexShader.Value | std::uint64_t{ description.FragmentShader.Value } << 32);
        mix(static_cast<std::uint64_t>(description.PrimitiveTopology) | std::uint64_t{ description.AttributeCount } << 8 | std::uint64_t{ description.BindingCount } << 16 |
            static_cast<std::uint64_t>(description.ColorFormat) << 24 | static_cast<std::uint64_t>(description.DepthFormat) << 32);
        for (std::uint32_t i = 0; i < description.AttributeCount; i++)
        {
            const VertexAttribute& attribute = description.Attributes[i];
            mix(attribute.Location | attribute.Binding << 8 | static_cast<std::uint64_t>(attribute.Format.Type) << 16 | std::uint64_t{ attribute.Format.Count } << 24 |
                std::uint64_t{ attribute.Offset } << 32);
        }
        for (std::uint32_t i = 0; i < description.BindingCount; i++)
        {
            mix(description.Bindings[i].Stride);
        }
        const BlendState& blend = description.Blend;
        mix(static_cast<std::uint64_t>(blend.Enable) | static_cast<std::uint64_t>(blend.SourceColor) << 8 | static_cast<std::uint64_t>(blend.DestinationColor) << 16 |
            static_cast<std::uint64_t>(blend.SourceAlpha) << 24 | static_cast<std::uint64_t>(blend.DestinationAlpha) << 32 |
            static_cast<std::uint64_t>(blend.ColorOperation) << 40 | static_cast<std::uint64_t>(blend.AlphaOperation) << 48 | std::uint64_t{ blend.WriteMask } << 56);
        return static_cast<std::size_t>(hash);
    }

    Renderer::Renderer(std::unique_ptr<Backend> backend, bool threaded) :
        m_Backend(std::move(backend)),
        m_Threaded(threaded),
        m_Batch(std::make_unique<Batch>())
    {
        if (m_Threaded)
        {
            m_Thread = std::thread([this]
            {
                platform::nameThisThread("Render Thread");
                run();
            });
        }
    }

    Renderer::~Renderer()
    {
        finish();
        if (m_Threaded)
        {
            {
                std::scoped_lock lock(m_Mutex);
                m_Stopping = true;
            }
            m_QueueChanged.notify_all();
            m_Thread.join();
        }
    }

    TargetHandle Renderer::createTarget(const TargetDescription& description)
    {
        const TargetHandle target{ m_NextTarget++ };
        record(CreateTarget{ target, description });
        return target;
    }

    void Renderer::destroyTarget(TargetHandle target)
    {
        if (target)
        {
            record(DestroyTarget{ target });
        }
    }

    ShaderHandle Renderer::createShader(ShaderStage stage, std::span<const std::uint32_t> module)
    {
        if (module.empty())
        {
            return {};
        }
        const ShaderHandle shader{ m_NextShader++ };
        const std::span<const std::byte> bytes = copy(std::as_bytes(module));
        record(CreateShader{ shader, stage, { reinterpret_cast<const std::uint32_t*>(bytes.data()), module.size() } });
        return shader;
    }

    void Renderer::destroyShader(ShaderHandle shader)
    {
        if (shader)
        {
            record(DestroyShader{ shader });
        }
    }

    void Renderer::prepareFallback(ShaderHandle shader)
    {
        if (shader)
        {
            record(PrepareFallback{ shader });
        }
    }

    TextureHandle Renderer::createTexture(const TextureDescription& description)
    {
        const TextureHandle texture{ m_NextTexture++ };
        record(CreateTexture{ texture, description });
        return texture;
    }

    void Renderer::updateTexture(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        if (texture && !texels.empty())
        {
            record(UpdateTexture{ texture, level, face, rowPitch, copy(texels) });
        }
    }

    void Renderer::destroyTexture(TextureHandle texture)
    {
        if (texture)
        {
            record(DestroyTexture{ texture });
        }
    }

    BufferHandle Renderer::createBuffer(std::size_t size)
    {
        if (size == 0 || !capabilities().Buffers)
        {
            return {};
        }
        const BufferHandle buffer{ m_NextBuffer++ };
        record(CreateBuffer{ buffer, size });
        return buffer;
    }

    void Renderer::updateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> bytes)
    {
        if (buffer && !bytes.empty())
        {
            emplace<UpdateBuffer>(buffer, offset, copy(bytes));
        }
    }

    void Renderer::destroyBuffer(BufferHandle buffer)
    {
        if (buffer)
        {
            record(DestroyBuffer{ buffer });
        }
    }

    void Renderer::addObserver(PassObserver& observer)
    {
        record(AddObserver{ &observer });
    }

    void Renderer::removeObserver(PassObserver& observer)
    {
        record(RemoveObserver{ &observer });
        finish();
    }

    void Renderer::beginFrame()
    {
        m_FrameOpen = true;
        m_PassCount = 0;
    }

    void Renderer::beginPass(TargetHandle color, TargetHandle depth, Extent size, bool backBuffer)
    {
        endPass();
        if (!m_FrameOpen)
        {
            beginFrame();
        }
        m_Pass = PassInfo{
            .Frame = m_Frame.Index,
            .Index = m_PassCount++,
            .Color = color,
            .Depth = depth,
            .Size = size,
            .BackBuffer = backBuffer,
        };
        record(BeginPass{ *m_Pass });
    }

    void Renderer::endPass()
    {
        if (m_Pass)
        {
            m_Pass.reset();
            record(EndPass{});
        }
    }

    void Renderer::clear(const ClearValues& values)
    {
        if (m_Pass)
        {
            record(Clear{ values });
        }
    }

    void Renderer::draw(const DrawCall& call)
    {
        if (!m_Pass || call.Count == 0)
        {
            return;
        }
        if (!m_Threaded)
        {
            play(call);
            return;
        }
        // The draw keeps what it reads in the batch: the title may change its memory, and
        // the NV2A layer its own buffers, before the render thread gets to it.
        DrawCall& recorded = m_Batch->Draws.emplace_back(call);
        for (std::uint32_t i = 0; i < binding::MaxVertexAttributes; i++)
        {
            recorded.Vertices[i] = call.VertexBuffers[i].Buffer ? std::span<const std::byte>{} : copy(call.Vertices[i]);
        }
        recorded.Indices = copy(call.Indices);
        recorded.VertexUniforms = copy(call.VertexUniforms, m_VertexVersion, m_VertexBytes);
        recorded.FragmentUniforms = copy(call.FragmentUniforms, m_FragmentVersion, m_FragmentBytes);
        const bool fallback = call.Fallback.VertexShader && call.Fallback.FragmentShader;
        recorded.FallbackVertexData = fallback ? copy(call.FallbackVertexData) : std::span<const std::byte>{};
        recorded.FallbackFragmentData = fallback ? copy(call.FallbackFragmentData) : std::span<const std::byte>{};
        emplace<Draw>(m_Batch->Draws.size() - 1);
    }

    void Renderer::present(TargetHandle source, Extent size, bool shown)
    {
        endPass();
        if (!m_FrameOpen)
        {
            beginFrame();
        }
        record(Present{ { .Frame = m_Frame.Index, .Source = source, .Size = size, .Aspect = m_DisplayAspect, .VerticalSync = m_VerticalSync.load(std::memory_order_relaxed), .Shown = shown } });
        m_FrameOpen = false;
        m_Frame.Index++;
        if (m_Threaded)
        {
            submit();
            waitForQueue(FramesAhead);
        }
    }

    void Renderer::setColourFilter(ShaderHandle vertex, ShaderHandle fragment)
    {
        m_FilterVertex = vertex;
        m_FilterFragment = fragment;
        m_FilterTarget = TargetHandle{ m_NextTarget++ };
    }

    void Renderer::setColourMatrix(std::optional<std::array<float, 9>> matrix)
    {
        const std::lock_guard lock(m_OutputMutex);
        m_ColourMatrix = matrix;
    }

    TargetHandle Renderer::filterColours(Backend& backend, const PresentInfo& present)
    {
        std::optional<std::array<float, 9>> matrix;
        {
            const std::lock_guard lock(m_OutputMutex);
            matrix = m_ColourMatrix;
        }
        Playback& playback = m_Playback;
        if (!matrix || !present.Source || !m_FilterVertex || !m_FilterFragment || present.Size.Width == 0 || present.Size.Height == 0)
        {
            return present.Source;
        }
        if (playback.FilterSize != present.Size)
        {
            if (playback.FilterSize.Width != 0)
            {
                backend.destroyTarget(m_FilterTarget);
            }
            playback.FilterSize = present.Size;
            backend.createTarget(m_FilterTarget, { .Size = present.Size, .PixelFormat = Format::BGRA8 });
        }
        for (std::size_t row = 0; row < 3; row++)
        {
            for (std::size_t column = 0; column < 3; column++)
            {
                playback.FilterRows[row * 4 + column] = (*matrix)[row * 3 + column];
            }
        }
        DrawCall call;
        call.Pipeline.VertexShader = m_FilterVertex;
        call.Pipeline.FragmentShader = m_FilterFragment;
        call.Pipeline.ColorFormat = Format::BGRA8;
        call.State.Viewport = { 0, 0, present.Size.Width, present.Size.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        call.FragmentUniforms = { std::as_bytes(std::span(playback.FilterRows)), 0 };
        // The frame is read pixel for pixel.
        TextureBinding& source = call.Textures[FilterSourceBinding - binding::FirstTexture];
        source.Target = present.Source;
        source.Sampler = {
            .Minify = Filter::Nearest,
            .Magnify = Filter::Nearest,
            .U = AddressMode::ClampToEdge,
            .V = AddressMode::ClampToEdge,
            .W = AddressMode::ClampToEdge,
        };
        const PassInfo pass{ .Frame = present.Frame, .Index = UINT32_MAX, .Color = m_FilterTarget, .Depth = {}, .Size = present.Size };
        backend.beginPass(pass);
        backend.draw(pass, call);
        backend.endPass(pass);
        return m_FilterTarget;
    }

    void Renderer::setHDREncoder(ShaderHandle vertex, ShaderHandle fragment)
    {
        m_EncoderVertex = vertex;
        m_EncoderFragment = fragment;
        m_EncoderTarget = TargetHandle{ m_NextTarget++ };
    }

    void Renderer::setHDROutput(std::optional<HDROutput> output)
    {
        const std::lock_guard lock(m_OutputMutex);
        m_HDROutput = output;
    }

    void Renderer::encodeHDR(Backend& backend, PresentInfo& present)
    {
        std::optional<HDROutput> output;
        {
            const std::lock_guard lock(m_OutputMutex);
            output = m_HDROutput;
        }
        Playback& playback = m_Playback;
        if (!output || !backend.capabilities().HDROutput || !present.Source || !m_EncoderVertex || !m_EncoderFragment || present.Size.Width == 0 || present.Size.Height == 0)
        {
            return;
        }
        if (playback.EncoderSize != present.Size)
        {
            if (playback.EncoderSize.Width != 0)
            {
                backend.destroyTarget(m_EncoderTarget);
            }
            playback.EncoderSize = present.Size;
            backend.createTarget(m_EncoderTarget, { .Size = present.Size, .PixelFormat = Format::RGB10A2 });
        }
        playback.EncoderConstants = { output->PaperWhite, output->Peak, output->ExpandHighlights ? 1.f : 0.f, 0.f };
        DrawCall call;
        call.Pipeline.VertexShader = m_EncoderVertex;
        call.Pipeline.FragmentShader = m_EncoderFragment;
        call.Pipeline.ColorFormat = Format::RGB10A2;
        call.State.Viewport = { 0, 0, present.Size.Width, present.Size.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        call.FragmentUniforms = { std::as_bytes(std::span(playback.EncoderConstants)), 0 };
        TextureBinding& source = call.Textures[FilterSourceBinding - binding::FirstTexture];
        source.Target = present.Source;
        source.Sampler = {
            .Minify = Filter::Nearest,
            .Magnify = Filter::Nearest,
            .U = AddressMode::ClampToEdge,
            .V = AddressMode::ClampToEdge,
            .W = AddressMode::ClampToEdge,
        };
        const PassInfo pass{ .Frame = present.Frame, .Index = UINT32_MAX, .Color = m_EncoderTarget, .Depth = {}, .Size = present.Size };
        backend.beginPass(pass);
        backend.draw(pass, call);
        backend.endPass(pass);
        present.Source = m_EncoderTarget;
        present.HDR10 = true;
    }

    void Renderer::finish()
    {
        if (m_Threaded)
        {
            submit();
            waitForQueue(0);
        }
    }

    void Renderer::record(Command command)
    {
        Batch& batch = *m_Batch;
        if (!m_Threaded)
        {
            execute(batch, command);
            return;
        }
        const bool present = std::holds_alternative<Present>(command);
        batch.Commands.push_back(std::move(command));
        recorded(present);
    }

    template <typename Kind, typename... Arguments>
    void Renderer::emplace(Arguments&&... arguments)
    {
        if (!m_Threaded)
        {
            execute(*m_Batch, Command(std::in_place_type<Kind>, std::forward<Arguments>(arguments)...));
            return;
        }
        m_Batch->Commands.emplace_back(std::in_place_type<Kind>, std::forward<Arguments>(arguments)...);
        recorded(std::is_same_v<Kind, Present>);
    }

    void Renderer::recorded(bool present)
    {
        Batch& batch = *m_Batch;
        if (present)
        {
            batch.Presents++;
        }
        if (batch.Commands.size() >= BatchCommands || batch.Bytes.used() >= BatchBytes)
        {
            submit();
        }
    }

    std::span<const std::byte> Renderer::copy(std::span<const std::byte> bytes)
    {
        // Unthreaded, the backend reads the bytes before the call returns.
        return m_Threaded ? m_Batch->Bytes.copy(bytes) : bytes;
    }

    UniformData Renderer::copy(const UniformData& uniforms, std::uint64_t& lastVersion, std::span<const std::byte>& lastBytes)
    {
        // A version the draw before gave reuses its copy, as the backend reuses its own.
        if (uniforms.Version == 0 || uniforms.Version != lastVersion || lastBytes.size() != uniforms.Bytes.size())
        {
            // Returned as made, rather than read back from lastBytes as soon as it is
            // stored there, which the processor cannot forward.
            const std::span<const std::byte> copied = copy(uniforms.Bytes);
            lastBytes = copied;
            lastVersion = uniforms.Version;
            return { copied, uniforms.Version };
        }
        return { lastBytes, uniforms.Version };
    }

    void Renderer::submit()
    {
        if (m_Batch->Commands.empty())
        {
            return;
        }
        std::unique_ptr<Batch> next;
        {
            std::scoped_lock lock(m_Mutex);
            m_QueuedPresents += m_Batch->Presents;
            m_Queue.push_back(std::move(m_Batch));
            if (!m_Free.empty())
            {
                next = std::move(m_Free.back());
                m_Free.pop_back();
            }
        }
        m_QueueChanged.notify_all();
        m_Batch = next ? std::move(next) : std::make_unique<Batch>();
        // The copies the last batch held are gone with it.
        m_VertexVersion = 0;
        m_FragmentVersion = 0;
        m_VertexBytes = {};
        m_FragmentBytes = {};
    }

    void Renderer::waitForQueue(std::uint32_t frames)
    {
        std::unique_lock lock(m_Mutex);
        m_QueueChanged.wait(lock, [&]
        {
            return frames == 0 ? m_Queue.empty() && !m_Busy : m_QueuedPresents <= frames;
        });
    }

    void Renderer::run()
    {
        std::unique_lock lock(m_Mutex);
        while (true)
        {
            m_QueueChanged.wait(lock, [this]
            {
                return m_Stopping || !m_Queue.empty();
            });
            if (m_Queue.empty())
            {
                return;
            }
            std::unique_ptr<Batch> batch = std::move(m_Queue.front());
            m_Queue.pop_front();
            m_Busy = true;
            const std::uint32_t presents = batch->Presents;
            lock.unlock();
            execute(*batch);
            lock.lock();
            m_QueuedPresents -= presents;
            m_Free.push_back(std::move(batch));
            m_Busy = false;
            m_QueueChanged.notify_all();
        }
    }

    void Renderer::execute(Batch& batch)
    {
        for (const Command& command : batch.Commands)
        {
            execute(batch, command);
        }
        batch.Commands.clear();
        batch.Draws.clear();
        batch.Bytes.reset();
        batch.Presents = 0;
    }

    void Renderer::play(const DrawCall& call)
    {
        if (m_Playback.Pass)
        {
            m_Backend->draw(*m_Playback.Pass, call);
        }
    }

    void Renderer::execute(Batch& batch, const Command& command)
    {
        Backend& backend = *m_Backend;
        Playback& playback = m_Playback;
        const auto beginFrame = [&]
        {
            if (playback.FrameOpen)
            {
                return;
            }
            playback.FrameOpen = true;
            const FrameInfo frame{ backend.m_FrameIndex };
            backend.beginFrame(frame);
            for (PassObserver* observer : playback.Observers)
            {
                observer->frameBegin(backend, frame);
            }
        };
        std::visit(Overloads{
                       [&](const CreateTarget& c)
        {
            backend.createTarget(c.Target, c.Description);
        },
                       [&](const DestroyTarget& c)
        {
            backend.destroyTarget(c.Target);
        },
                       [&](const CreateShader& c)
        {
            backend.createShader(c.Shader, c.Stage, c.Module);
        },
                       [&](const DestroyShader& c)
        {
            backend.destroyShader(c.Shader);
        },
                       [&](const PrepareFallback& c)
        {
            backend.prepareFallback(c.Shader);
        },
                       [&](const CreateTexture& c)
        {
            backend.createTexture(c.Texture, c.Description);
        },
                       [&](const UpdateTexture& c)
        {
            backend.updateTexture(c.Texture, c.Level, c.Face, c.Texels, c.RowPitch);
        },
                       [&](const DestroyTexture& c)
        {
            backend.destroyTexture(c.Texture);
        },
                       [&](const CreateBuffer& c)
        {
            backend.createBuffer(c.Buffer, c.Size);
        },
                       [&](const UpdateBuffer& c)
        {
            backend.updateBuffer(c.Buffer, c.Offset, c.Bytes);
        },
                       [&](const DestroyBuffer& c)
        {
            backend.destroyBuffer(c.Buffer);
        },
                       [&](const BeginPass& c)
        {
            beginFrame();
            playback.Pass = c.Pass;
            for (PassObserver* observer : playback.Observers)
            {
                observer->passBegin(backend, c.Pass);
            }
            backend.beginPass(c.Pass);
        },
                       [&](const EndPass&)
        {
            if (!playback.Pass)
            {
                return;
            }
            const PassInfo pass = *playback.Pass;
            backend.endPass(pass);
            playback.Pass.reset();
            for (PassObserver* observer : playback.Observers)
            {
                observer->passEnd(backend, pass);
            }
        },
                       [&](const Clear& c)
        {
            if (playback.Pass)
            {
                backend.clear(*playback.Pass, c.Values);
            }
        },
                       [&](const Draw& c)
        {
            play(batch.Draws[c.Index]);
        },
                       [&](const Present& c)
        {
            beginFrame();
            PresentInfo present = c.Info;
            present.Source = filterColours(backend, present);
            for (PassObserver* observer : playback.Observers)
            {
                observer->present(backend, present);
            }
            encodeHDR(backend, present);
            backend.present(present);
            const FrameInfo frame{ backend.m_FrameIndex };
            for (PassObserver* observer : playback.Observers)
            {
                observer->frameEnd(backend, frame);
            }
            playback.FrameOpen = false;
            backend.m_FrameIndex++;
        },
                       [&](const AddObserver& c)
        {
            if (std::ranges::find(playback.Observers, c.Observer) == playback.Observers.end())
            {
                playback.Observers.push_back(c.Observer);
            }
        },
                       [&](const RemoveObserver& c)
        {
            std::erase(playback.Observers, c.Observer);
        },
                   },
                   command);
    }
}
