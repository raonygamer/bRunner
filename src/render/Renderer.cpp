#include <runner/render/Renderer.hpp>

#include "render/DirectOutput.hpp"
#include <runner/platform/ThreadName.hpp>

#include <algorithm>
#include <type_traits>
#include <utility>

namespace runner::render
{
    namespace
    {
        /// Command threshold for handing a long frame to playback before presentation.
        constexpr std::size_t BatchCommands = 1024;
        /// Transient byte threshold for submitting a partially recorded frame.
        constexpr std::size_t BatchBytes = 4 << 20;
        /// Maximum unfinished presentations allowed when recording resumes after Present().
        constexpr std::uint32_t FramesAhead = 1;

        /// Combines the command handlers into a visitor for one variant dispatch.
        ///
        /// @tparam Ts Callable types with an overload for each command alternative.
        template <typename... Ts>
        struct Overloads : Ts...
        {
            /// Exposes each handler to overload resolution for the active command type.
            using Ts::operator()...;
        };
    }

    std::size_t HashOf(const PipelineDescription& description) noexcept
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
            static_cast<std::uint64_t>(description.ColorFormat) << 24 | static_cast<std::uint64_t>(description.DepthFormat) << 32 | std::uint64_t{ description.Samples } << 40 |
            static_cast<std::uint64_t>(description.MaterialFormat) << 48 | std::uint64_t{ description.MaterialWriteMask } << 56);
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

    Renderer::Renderer(std::unique_ptr<Backend> implementation, bool separateThread) :
        backend(std::move(implementation)),
        threaded(separateThread),
        batch(std::make_unique<Batch>())
    {
        if (threaded)
        {
            thread = std::thread([this]
            {
                platform::NameThisThread("Render Thread");
                Run();
            });
        }
    }

    Renderer::~Renderer()
    {
        Finish();
        if (threaded)
        {
            {
                std::scoped_lock lock(mutex);
                stopping = true;
            }
            queueChanged.notify_all();
            thread.join();
        }
    }

    TargetHandle Renderer::ReserveTarget() noexcept
    {
        return TargetHandle{ nextTarget++ };
    }

    ShaderHandle Renderer::ReserveShader() noexcept
    {
        return ShaderHandle{ nextShader++ };
    }

    TextureHandle Renderer::ReserveTexture() noexcept
    {
        return TextureHandle{ nextTexture++ };
    }

    TargetHandle Renderer::CreateTarget(const TargetDescription& description)
    {
        const auto target = ReserveTarget();
        Record(CreateTargetCommand{ target, description });
        return target;
    }

    void Renderer::DestroyTarget(TargetHandle target)
    {
        if (target)
        {
            Record(DestroyTargetCommand{ target });
        }
    }

    ShaderHandle Renderer::CreateShader(ShaderStage stage, std::span<const std::uint32_t> module)
    {
        if (module.empty())
        {
            return {};
        }
        const auto shader = ReserveShader();
        const std::span<const std::byte> bytes = Copy(std::as_bytes(module));
        Record(CreateShaderCommand{ shader, stage, { reinterpret_cast<const std::uint32_t*>(bytes.data()), module.size() } });
        return shader;
    }

    void Renderer::DestroyShader(ShaderHandle shader)
    {
        if (shader)
        {
            Record(DestroyShaderCommand{ shader });
        }
    }

    void Renderer::PrepareFallback(ShaderHandle shader)
    {
        if (shader)
        {
            Record(PrepareFallbackCommand{ shader });
        }
    }

    TextureHandle Renderer::CreateTexture(const TextureDescription& description)
    {
        const auto texture = ReserveTexture();
        Record(CreateTextureCommand{ texture, description });
        return texture;
    }

    void Renderer::UpdateTexture(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        if (texture && !texels.empty())
        {
            Record(UpdateTextureCommand{ texture, level, face, rowPitch, Copy(texels) });
        }
    }

    void Renderer::DestroyTexture(TextureHandle texture)
    {
        if (texture)
        {
            Record(DestroyTextureCommand{ texture });
        }
    }

    BufferHandle Renderer::CreateBuffer(std::size_t size)
    {
        if (size == 0 || !GetCapabilities().Buffers)
        {
            return {};
        }
        const BufferHandle buffer{ nextBuffer++ };
        Record(CreateBufferCommand{ buffer, size });
        return buffer;
    }

    void Renderer::UpdateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> bytes)
    {
        if (buffer && !bytes.empty())
        {
            Emplace<UpdateBufferCommand>(buffer, offset, Copy(bytes));
        }
    }

    void Renderer::DestroyBuffer(BufferHandle buffer)
    {
        if (buffer)
        {
            Record(DestroyBufferCommand{ buffer });
        }
    }

    void Renderer::AddObserver(PassObserver& observer)
    {
        Record(AddObserverCommand{ &observer });
    }

    void Renderer::RemoveObserver(PassObserver& observer)
    {
        Record(RemoveObserverCommand{ &observer });
        Finish();
    }

    void Renderer::BeginFrame()
    {
        frameOpen = true;
        sceneSent = false;
        passCount = 0;
        closed.reset();
    }

    void Renderer::MarkPass(PassObserver& observer, std::span<const std::byte> data)
    {
        if (pass)
        {
            closed = std::exchange(pass, std::nullopt);
            Record(EndPassCommand{ &observer, Copy(data) });
        }
        else if (closed)
            Record(MarkCommand{ *closed, &observer, Copy(data) });
    }

    SceneInfo Renderer::BeforeInterface(TargetHandle source, Extent size, SceneSample sample)
    {
        if (!frameOpen || sceneSent || !source)
            return {};
        sceneSent = true;
        EndPass();
        const SceneInfo scene{ frame.Index, source, size, sample };
        Record(scene);
        return scene;
    }

    void Renderer::BeginPass(TargetHandle color, TargetHandle depth, Extent size, bool backBuffer, SceneInfo resolve, SceneSample sample)
    {
        EndPass();
        if (!frameOpen)
        {
            BeginFrame();
        }
        pass = PassInfo{
            .Frame = frame.Index,
            .Index = passCount++,
            .Color = color,
            .Depth = depth,
            .Material = color && depth ? MaterialOf(depth) : TargetHandle{},
            .Size = size,
            .BackBuffer = backBuffer,
            .Sample = sample,
        };
        Record(BeginPassCommand{ *pass, resolve });
    }

    void Renderer::SetMaterialTarget(TargetHandle depth, TargetHandle target) noexcept
    {
        if (!depth)
            return;
        auto entry = std::ranges::find(materials, depth, &std::pair<TargetHandle, TargetHandle>::first);
        if (entry == materials.end())
            entry = std::ranges::find(materials, TargetHandle{}, &std::pair<TargetHandle, TargetHandle>::first);
        if (entry != materials.end())
            *entry = target ? std::pair{ depth, target } : std::pair<TargetHandle, TargetHandle>{};
    }

    TargetHandle Renderer::MaterialOf(TargetHandle depth) const noexcept
    {
        const auto entry = std::ranges::find(materials, depth, &std::pair<TargetHandle, TargetHandle>::first);
        return entry == materials.end() ? TargetHandle{} : entry->second;
    }

    void Renderer::EndPass()
    {
        if (pass)
        {
            closed = std::exchange(pass, std::nullopt);
            Record(EndPassCommand{});
        }
    }

    const PassInfo* Renderer::GetCurrentPass() const noexcept
    {
        return pass ? &*pass : nullptr;
    }

    void Renderer::Clear(const ClearValues& values)
    {
        if (pass)
        {
            Record(ClearCommand{ values });
        }
    }

    void Renderer::Draw(const DrawCall& call)
    {
        if (!pass || call.Count == 0)
        {
            return;
        }
        if (!threaded)
        {
            Play(call);
            return;
        }
        // The draw keeps what it reads in the batch: the title may change its memory, and
        // the NV2A layer its own buffers, before the render thread gets to it.
        DrawCall& recorded = batch->Draws.emplace_back(call);
        for (std::uint32_t i = 0; i < binding::MaxVertexAttributes; i++)
        {
            recorded.Vertices[i] = call.VertexBuffers[i].Buffer ? std::span<const std::byte>{} : Copy(call.Vertices[i]);
        }
        recorded.Indices = Copy(call.Indices);
        recorded.VertexUniforms = Copy(call.VertexUniforms, vertexVersion, vertexBytes);
        recorded.FragmentUniforms = Copy(call.FragmentUniforms, fragmentVersion, fragmentBytes);
        const bool fallback = call.Fallback.VertexShader && call.Fallback.FragmentShader;
        recorded.FallbackVertexData = fallback ? Copy(call.FallbackVertexData) : std::span<const std::byte>{};
        recorded.FallbackFragmentData = fallback ? Copy(call.FallbackFragmentData) : std::span<const std::byte>{};
        Emplace<DrawCommand>(batch->Draws.size() - 1);
    }

    void Renderer::Present(TargetHandle source, Extent size, Format format, bool shown)
    {
        Present(source, size, format, shown, {});
    }

    void Renderer::Present(TargetHandle source, Extent size, Format format, bool shown, TextureHandle ramp)
    {
        EndPass();
        if (!frameOpen)
        {
            BeginFrame();
        }
        Record(PresentCommand{ { .Frame = frame.Index, .Source = source, .Size = size, .Aspect = displayAspect, .VerticalSync = verticalSync.load(std::memory_order_relaxed), .Shown = shown, .SourceFormat = format, .GammaRamp = ramp } });
        frameOpen = false;
        closed.reset();
        frame.Index++;
        if (threaded)
        {
            Submit();
            WaitForQueue(FramesAhead);
        }
    }

    void Renderer::SetColourFilter(ShaderHandle vertex, ShaderHandle fragment)
    {
        filterVertex = vertex;
        filterFragment = fragment;
        filterTarget = ReserveTarget();
    }

    void Renderer::SetColourMatrix(std::optional<std::array<float, 9>> matrix)
    {
        const std::lock_guard lock(outputMutex);
        colourMatrix = matrix;
    }

    void Renderer::FilterColours(Backend& implementation, PresentInfo& present, bool encoded)
    {
        std::optional<std::array<float, 9>> matrix;
        {
            const std::lock_guard lock(outputMutex);
            matrix = colourMatrix;
        }
        Playback& state = playback;
        constexpr std::array<float, 9> Identity = { 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        // The title can reuse its back buffer before the next stop. Keep the completed
        // output in the colour pass's own target while independent drawing is armed.
        if (direct && present.Shown && !matrix)
        {
            matrix = Identity;
        }
        // A deeper frame rounded straight to eight bits steps through smooth gradients.
        const bool reduced = present.SourceFormat != Format::BGRA8 && !encoded;
        if (reduced && !matrix)
        {
            matrix = Identity;
        }
        if (!matrix || !present.Source || !filterVertex || !filterFragment || present.Size.Width == 0 || present.Size.Height == 0)
        {
            return;
        }
        const Format format = encoded ? present.SourceFormat : Format::BGRA8;
        if (state.FilterSize != present.Size || state.FilterFormat != format)
        {
            if (state.FilterSize.Width != 0)
            {
                implementation.DestroyTarget(filterTarget);
            }
            state.FilterSize = present.Size;
            state.FilterFormat = format;
            implementation.CreateTarget(filterTarget, { .Size = present.Size, .PixelFormat = format });
        }
        for (std::size_t row = 0; row < 3; row++)
        {
            for (std::size_t column = 0; column < 3; column++)
            {
                state.FilterRows[row * 4 + column] = (*matrix)[row * 3 + column];
            }
        }
        // Noise just under one eight-bit step wide: every BGRA8 value still rounds back to itself.
        constexpr float Step = 0.998f / 255.f;
        state.FilterRows[3] = reduced ? Step : 0.f;
        DrawCall call;
        call.Pipeline.VertexShader = filterVertex;
        call.Pipeline.FragmentShader = filterFragment;
        call.Pipeline.ColorFormat = format;
        call.State.Viewport = { 0, 0, present.Size.Width, present.Size.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        call.FragmentUniforms = { std::as_bytes(std::span(state.FilterRows)), 0 };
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
        const PassInfo filterPass{ .Frame = present.Frame, .Index = UINT32_MAX, .Color = filterTarget, .Depth = {}, .Size = present.Size };
        implementation.BeginPass(filterPass);
        implementation.Draw(filterPass, call);
        implementation.EndPass(filterPass);
        present.ColourRows = &state.FilterRows;
        present.Source = filterTarget;
        present.SourceFormat = format;
    }

    void Renderer::SetHDREncoder(ShaderHandle vertex, ShaderHandle fragment)
    {
        encoderVertex = vertex;
        encoderFragment = fragment;
        encoderTarget = ReserveTarget();
    }

    void Renderer::SetHDROutput(std::optional<HDROutput> output)
    {
        const std::lock_guard lock(outputMutex);
        hdrOutput = output;
    }

    std::optional<HDROutput> Renderer::Encoding(const Backend& implementation)
    {
        if (!implementation.GetCapabilities().HDROutput || !encoderVertex || !encoderFragment)
        {
            return std::nullopt;
        }
        const std::lock_guard lock(outputMutex);
        return hdrOutput;
    }

    void Renderer::EncodeHDR(Backend& implementation, PresentInfo& present, const std::optional<HDROutput>& output)
    {
        Playback& state = playback;
        if (!output || !present.Source || present.Size.Width == 0 || present.Size.Height == 0)
        {
            return;
        }
        if (state.EncoderSize != present.Size)
        {
            if (state.EncoderSize.Width != 0)
            {
                implementation.DestroyTarget(encoderTarget);
            }
            state.EncoderSize = present.Size;
            implementation.CreateTarget(encoderTarget, { .Size = present.Size, .PixelFormat = Format::RGB10A2 });
        }
        state.EncoderConstants = { output->PaperWhite, output->Peak, output->ExpandHighlights ? 1.f : 0.f, 0.f };
        DrawCall call;
        call.Pipeline.VertexShader = encoderVertex;
        call.Pipeline.FragmentShader = encoderFragment;
        call.Pipeline.ColorFormat = Format::RGB10A2;
        call.State.Viewport = { 0, 0, present.Size.Width, present.Size.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        call.FragmentUniforms = { std::as_bytes(std::span(state.EncoderConstants)), 0 };
        TextureBinding& source = call.Textures[FilterSourceBinding - binding::FirstTexture];
        source.Target = present.Source;
        source.Sampler = {
            .Minify = Filter::Nearest,
            .Magnify = Filter::Nearest,
            .U = AddressMode::ClampToEdge,
            .V = AddressMode::ClampToEdge,
            .W = AddressMode::ClampToEdge,
        };
        const PassInfo encoderPass{ .Frame = present.Frame, .Index = UINT32_MAX, .Color = encoderTarget, .Depth = {}, .Size = present.Size };
        implementation.BeginPass(encoderPass);
        implementation.Draw(encoderPass, call);
        implementation.EndPass(encoderPass);
        present.Source = encoderTarget;
        present.HDR10 = true;
    }

    void Renderer::Finish()
    {
        if (threaded)
        {
            Submit();
            WaitForQueue(0);
        }
    }

    void Renderer::Record(Command command)
    {
        Batch& current = *batch;
        if (!threaded)
        {
            Execute(current, command);
            return;
        }
        const bool present = std::holds_alternative<PresentCommand>(command);
        current.Commands.push_back(std::move(command));
        Recorded(present);
    }

    template <typename Kind, typename... Arguments>
    void Renderer::Emplace(Arguments&&... arguments)
    {
        if (!threaded)
        {
            Execute(*batch, Command(std::in_place_type<Kind>, std::forward<Arguments>(arguments)...));
            return;
        }
        batch->Commands.emplace_back(std::in_place_type<Kind>, std::forward<Arguments>(arguments)...);
        Recorded(std::is_same_v<Kind, PresentCommand>);
    }

    void Renderer::Recorded(bool present)
    {
        Batch& current = *batch;
        if (present)
        {
            current.Presents++;
        }
        if (current.Commands.size() >= BatchCommands || current.Bytes.GetUsed() >= BatchBytes)
        {
            Submit();
        }
    }

    std::span<const std::byte> Renderer::Copy(std::span<const std::byte> bytes)
    {
        // Unthreaded, the backend reads the bytes before the call returns.
        return threaded ? batch->Bytes.Copy(bytes) : bytes;
    }

    UniformData Renderer::Copy(const UniformData& uniforms, std::uint64_t& lastVersion, std::span<const std::byte>& lastBytes)
    {
        // A version the draw before gave reuses its copy, as the backend reuses its own.
        if (uniforms.Version == 0 || uniforms.Version != lastVersion || lastBytes.size() != uniforms.Bytes.size())
        {
            // Returned as made, rather than read back from lastBytes as soon as it is
            // stored there, which the processor cannot forward.
            const std::span<const std::byte> copied = Copy(uniforms.Bytes);
            lastBytes = copied;
            lastVersion = uniforms.Version;
            return { copied, uniforms.Version };
        }
        return { lastBytes, uniforms.Version };
    }

    void Renderer::Submit()
    {
        if (batch->Commands.empty())
        {
            return;
        }
        std::unique_ptr<Batch> next;
        {
            std::scoped_lock lock(mutex);
            queuedPresents += batch->Presents;
            queue.push_back(std::move(batch));
            if (!free.empty())
            {
                next = std::move(free.back());
                free.pop_back();
            }
        }
        queueChanged.notify_all();
        batch = next ? std::move(next) : std::make_unique<Batch>();
        // The copies the last batch held are gone with it.
        vertexVersion = 0;
        fragmentVersion = 0;
        vertexBytes = {};
        fragmentBytes = {};
    }

    void Renderer::WaitForQueue(std::uint32_t frames)
    {
        std::unique_lock lock(mutex);
        queueChanged.wait(lock, [&]
        {
            return frames == 0 ? queue.empty() && !busy && !pictureChanged : queuedPresents <= frames;
        });
    }

    void Renderer::Run()
    {
        std::unique_lock lock(mutex);
        while (true)
        {
            queueChanged.wait(lock, [this]
            {
                return stopping || !queue.empty() || pictureChanged;
            });
            if (pictureChanged)
            {
                auto picture = std::move(pendingPicture);
                pictureChanged = false;
                drawingPicture = true;
                busy = true;
                lock.unlock();
                ShowDirect(picture);
                picture.reset();
                lock.lock();
                drawingPicture = false;
                busy = false;
                queueChanged.notify_all();
            }
            if (queue.empty())
            {
                if (stopping)
                {
                    return;
                }
                continue;
            }
            std::unique_ptr<Batch> dequeued = std::move(queue.front());
            queue.pop_front();
            busy = true;
            const std::uint32_t presents = dequeued->Presents;
            lock.unlock();
            Execute(*dequeued);
            lock.lock();
            queuedPresents -= presents;
            free.push_back(std::move(dequeued));
            busy = false;
            queueChanged.notify_all();
        }
    }

    void Renderer::Execute(Batch& queued)
    {
        for (const Command& command : queued.Commands)
        {
            Execute(queued, command);
        }
        queued.Commands.clear();
        queued.Draws.clear();
        queued.Bytes.Reset();
        queued.Presents = 0;
    }

    void Renderer::Play(const DrawCall& call)
    {
        if (playback.Pass)
        {
            backend->Draw(*playback.Pass, call);
        }
    }

    void Renderer::Execute(Batch& queued, const Command& command)
    {
        Backend& implementation = *backend;
        Playback& state = playback;
        const auto beginFrame = [&]
        {
            if (state.FrameOpen)
            {
                return;
            }
            state.FrameOpen = true;
            const FrameInfo frameInfo{ state.TitleFrame };
            implementation.BeginFrame(frameInfo);
            for (PassObserver* observer : state.Observers)
            {
                observer->FrameBegin(implementation, frameInfo);
            }
        };
        std::visit(Overloads{
                       [&](const CreateTargetCommand& c)
        {
            implementation.CreateTarget(c.Target, c.Description);
        },
                       [&](const DestroyTargetCommand& c)
        {
            implementation.DestroyTarget(c.Target);
        },
                       [&](const CreateShaderCommand& c)
        {
            implementation.CreateShader(c.Shader, c.Stage, c.Module);
        },
                       [&](const DestroyShaderCommand& c)
        {
            implementation.DestroyShader(c.Shader);
        },
                       [&](const PrepareFallbackCommand& c)
        {
            implementation.PrepareFallback(c.Shader);
        },
                       [&](const CreateTextureCommand& c)
        {
            implementation.CreateTexture(c.Texture, c.Description);
        },
                       [&](const UpdateTextureCommand& c)
        {
            implementation.UpdateTexture(c.Texture, c.Level, c.Face, c.Texels, c.RowPitch);
        },
                       [&](const DestroyTextureCommand& c)
        {
            implementation.DestroyTexture(c.Texture);
        },
                       [&](const CreateBufferCommand& c)
        {
            implementation.CreateBuffer(c.Buffer, c.Size);
        },
                       [&](const UpdateBufferCommand& c)
        {
            implementation.UpdateBuffer(c.Buffer, c.Offset, c.Bytes);
        },
                       [&](const DestroyBufferCommand& c)
        {
            implementation.DestroyBuffer(c.Buffer);
        },
                       [&](const BeginPassCommand& c)
        {
            beginFrame();
            if (c.Resolve.Source)
            {
                for (PassObserver* observer : state.Observers)
                {
                    if (observer->ResolveScene(implementation, c.Resolve, c.Pass))
                        return;
                }
            }
            state.Pass = c.Pass;
            for (PassObserver* observer : state.Observers)
            {
                observer->PassBegin(implementation, c.Pass);
            }
            implementation.BeginPass(c.Pass);
        },
                       [&](const EndPassCommand& c)
        {
            if (!state.Pass)
            {
                return;
            }
            const PassInfo ended = *state.Pass;
            implementation.EndPass(ended);
            state.Pass.reset();
            for (PassObserver* observer : state.Observers)
            {
                observer->PassEnd(implementation, ended);
            }
            if (c.Observer && std::ranges::find(state.Observers, c.Observer) != state.Observers.end())
                c.Observer->MarkedPass(implementation, ended, c.Data);
        },
                       [&](const MarkCommand& c)
        {
            if (!state.Pass && std::ranges::find(state.Observers, c.Observer) != state.Observers.end())
                c.Observer->MarkedPass(implementation, c.Pass, c.Data);
        },
                       [&](const SceneInfo& scene)
        {
            for (PassObserver* observer : state.Observers)
                observer->BeforeInterface(implementation, scene);
        },
                       [&](const ClearCommand& c)
        {
            if (state.Pass)
            {
                implementation.Clear(*state.Pass, c.Values);
            }
        },
                       [&](const DrawCommand& c)
        {
            Play(queued.Draws[c.Index]);
        },
                       [&](const PresentCommand& c)
        {
            beginFrame();
            PresentInfo present = c.Info;
            const std::optional<HDROutput> encoding = Encoding(implementation);
            if (!direct || present.Shown)
            {
                FilterColours(implementation, present, encoding.has_value());
            }
            if (direct && present.Shown && present.Source == filterTarget && present.Source)
            {
                direct->Aspect = present.Aspect;
            }
            for (PassObserver* observer : state.Observers)
            {
                observer->Present(implementation, present);
            }
            if (direct && direct->Visible)
            {
                present.Source = direct->Target;
                present.SourceFormat = Format::BGRA8;
                present.Size = direct->Size;
                present.Aspect = 0.f;
            }
            EncodeHDR(implementation, present, encoding);
            implementation.Present(present);
            const FrameInfo frameInfo{ state.TitleFrame };
            for (PassObserver* observer : state.Observers)
            {
                observer->FrameEnd(implementation, frameInfo);
            }
            state.FrameOpen = false;
            state.TitleFrame++;
            implementation.frameIndex++;
        },
                       [&](const AddObserverCommand& c)
        {
            if (std::ranges::find(state.Observers, c.Observer) == state.Observers.end())
            {
                state.Observers.push_back(c.Observer);
            }
        },
                       [&](const RemoveObserverCommand& c)
        {
            if (std::erase(state.Observers, c.Observer))
                implementation.ReleaseObserver(*c.Observer);
        },
                   },
                   command);
    }
}
