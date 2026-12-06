#pragma once

#include <brunner/Export.hpp>

#include <brunner/render/Backend.hpp>
#include <brunner/render/DrawTypes.hpp>
#include <brunner/render/PassObserver.hpp>
#include <brunner/render/RenderTypes.hpp>
#include <brunner/support/ByteArena.hpp>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <variant>
#include <vector>

namespace brunner::render
{
    // How frames are shown as HDR10: the frame, taken as SDR, its white at PaperWhite.
    struct HDROutput
    {
        // The luminance of the frame's white, and the most the display shows, in nits.
        float PaperWhite = 200.f;
        float Peak = 1000.f;
        // Whether brighter colours are lifted toward Peak, white reaching it, keeping their
        // hue; otherwise the frame is shown as it is, at PaperWhite.
        bool ExpandHighlights = false;

        bool operator==(const HDROutput&) const = default;
    };

    // The HDR encoder's fragment uniforms: one vec4 of PaperWhite, Peak, and 1 where
    // highlights expand, else 0.
    constexpr std::uint32_t HDROutputConstants = 1;

    // The renderer abstraction the NV2A layer draws through. It keeps the frame and pass
    // structure, the same way for every backend, and hands the work to its Backend.
    //
    // Threaded, the work is recorded into batches, with copies of the data it reads, and
    // the backend carries it out on a render thread of its own, so that the NV2A layer
    // decodes the next frame while the backend records and submits the last one.
    // Recording runs at most one frame ahead of the render thread. Unthreaded, the backend
    // carries out each call before it returns, reading what the call gives without
    // copying it.
    //
    // Recording happens on one thread at a time.
    class BRUNNER_API Renderer
    {
    public:
        explicit Renderer(std::unique_ptr<Backend> backend, bool threaded = true);
        ~Renderer();
        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;

        const Capabilities& capabilities() const noexcept
        {
            return m_Backend->capabilities();
        }

        // Targets live until destroyed; destroying one a recorded frame uses is deferred by
        // the backend until the frame has finished on the GPU. Handles are given at once;
        // one the backend cannot make draws nothing, as a destroyed one would.
        TargetHandle createTarget(const TargetDescription& description);
        void destroyTarget(TargetHandle target);

        // Shaders and textures live until destroyed, as targets do. A shader is made from a
        // SPIR-V module whose entry point is main.
        ShaderHandle createShader(ShaderStage stage, std::span<const std::uint32_t> module);
        void destroyShader(ShaderHandle shader);
        // Readies a shader that draws give as a fallback, ahead of the first of them, where
        // the renderer reports Capabilities::FallbackShaders.
        void prepareFallback(ShaderHandle shader);
        TextureHandle createTexture(const TextureDescription& description);
        // Replaces one level of one face or slice range with texels laid out as the texture's
        // format is, rows rowPitch bytes apart. A volume's level takes all of its slices,
        // each rows × rowPitch bytes. Uploads may happen inside a pass.
        void updateTexture(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch);
        void destroyTexture(TextureHandle texture);
        // Buffers of vertex data live until destroyed, as textures do. An update replaces
        // bytes from offset: draws recorded before it read the bytes it replaced, and draws
        // after it the new ones. Updates may happen inside a pass. A renderer without
        // Capabilities::Buffers makes none, and draws give their vertices instead.
        BufferHandle createBuffer(std::size_t size);
        void updateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> bytes);
        void destroyBuffer(BufferHandle buffer);

        // Observers see the work recorded after they are added, on the render thread. One
        // removed sees nothing more once removeObserver returns.
        void addObserver(PassObserver& observer);
        void removeObserver(PassObserver& observer);

        // Opens a pass into color and depth, either of which may be absent, ending the open
        // one. Begins a frame first if none is open.
        void beginPass(TargetHandle color, TargetHandle depth, Extent size, bool backBuffer);
        void endPass();

        bool inPass() const noexcept
        {
            return m_Pass.has_value();
        }

        // Clears inside the open pass.
        void clear(const ClearValues& values);

        // Draws inside the open pass. A draw's pipeline formats must be the pass's.
        void draw(const DrawCall& call);

        // Ends the frame, showing source, or keeping the image shown before where not shown.
        void present(TargetHandle source, Extent size, bool shown = true);

        // The width over the height frames are shown at from the next present on, whatever
        // their size: the console's display's. Zero shows them at their pixels' own.
        void setDisplayAspect(float aspect) noexcept
        {
            m_DisplayAspect = aspect;
        }

        float displayAspect() const noexcept
        {
            return m_DisplayAspect;
        }

        // Whether frames are shown at the display's vertical blank, from the next present on:
        // otherwise at once where the backend can, tearing. From any thread.
        void setVerticalSync(bool on) noexcept
        {
            m_VerticalSync.store(on, std::memory_order_relaxed);
        }

        // A matrix of the red, green and blue rows, through which frames are drawn as they
        // are presented: the presenting thread draws each into a target of its own through
        // vertex and fragment, the filter's shaders, which read the frame at binding 2 and
        // the matrix's rows, as vec4, at the fragment uniforms. Set before the title runs.
        void setColourFilter(ShaderHandle vertex, ShaderHandle fragment);
        static constexpr std::uint32_t FilterSourceBinding = binding::FirstTexture;
        // The matrix from the next present on, or none to show frames as they are. From any
        // thread.
        void setColourMatrix(std::optional<std::array<float, 9>> matrix);

        // HDR10 output, where the backend has it (Capabilities::HDROutput): the presenting
        // thread draws each frame, once observers have seen it, into an RGB10A2 target of its
        // own through vertex and fragment, the encoder's shaders, which read the frame at
        // FilterSourceBinding and the output's HDROutputConstants at the fragment uniforms.
        // Set before the title runs.
        void setHDREncoder(ShaderHandle vertex, ShaderHandle fragment);
        // Frames shown as HDR10 from the next present on, with these luminances, or as they
        // are. From any thread.
        void setHDROutput(std::optional<HDROutput> output);

        // The frame being recorded, or the next one between frames: the frames presented.
        std::uint64_t frameIndex() const noexcept
        {
            return m_Frame.Index;
        }

        // Returns once the backend has carried out everything recorded so far.
        void finish();

        // The backend, for what only it can answer. Its work runs on the render thread:
        // call into it only after finish, or from an observer.
        Backend& backend() noexcept
        {
            return *m_Backend;
        }

    private:
        struct CreateTarget
        {
            TargetHandle Target;
            TargetDescription Description;
        };

        struct DestroyTarget
        {
            TargetHandle Target;
        };

        struct CreateShader
        {
            ShaderHandle Shader;
            ShaderStage Stage;
            std::span<const std::uint32_t> Module;
        };

        struct DestroyShader
        {
            ShaderHandle Shader;
        };

        struct PrepareFallback
        {
            ShaderHandle Shader;
        };

        struct CreateTexture
        {
            TextureHandle Texture;
            TextureDescription Description;
        };

        struct UpdateTexture
        {
            TextureHandle Texture;
            std::uint32_t Level;
            std::uint32_t Face;
            std::uint32_t RowPitch;
            std::span<const std::byte> Texels;
        };

        struct DestroyTexture
        {
            TextureHandle Texture;
        };

        struct CreateBuffer
        {
            BufferHandle Buffer;
            std::size_t Size;
        };

        struct UpdateBuffer
        {
            BufferHandle Buffer;
            std::size_t Offset;
            std::span<const std::byte> Bytes;
        };

        struct DestroyBuffer
        {
            BufferHandle Buffer;
        };

        struct BeginPass
        {
            PassInfo Pass;
        };

        struct EndPass
        {
        };

        struct Clear
        {
            ClearValues Values;
        };

        // The batch's draw at this index.
        struct Draw
        {
            std::size_t Index;
        };

        struct Present
        {
            PresentInfo Info;
        };

        struct AddObserver
        {
            PassObserver* Observer;
        };

        struct RemoveObserver
        {
            PassObserver* Observer;
        };

        using Command = std::variant<CreateTarget, DestroyTarget, CreateShader, DestroyShader, PrepareFallback, CreateTexture, UpdateTexture, DestroyTexture, CreateBuffer, UpdateBuffer, DestroyBuffer, BeginPass, EndPass, Clear, Draw, Present, AddObserver, RemoveObserver>;

        // Recorded work handed to the render thread at once. Kept, with its storage, for
        // the batches after it.
        struct Batch
        {
            std::vector<Command> Commands;
            // Draws apart from the commands, which they would make large.
            std::vector<DrawCall> Draws;
            support::ByteArena Bytes;
            std::uint32_t Presents = 0;
        };

        // What the render thread knows of the frame it carries out.
        struct Playback
        {
            std::vector<PassObserver*> Observers;
            bool FrameOpen = false;
            std::optional<PassInfo> Pass;
            // The colour filter's target, made at the size of the frames it draws, and the
            // matrix's rows as its shader reads them.
            Extent FilterSize;
            std::array<float, 12> FilterRows = {};
            // The HDR encoder's, alike.
            Extent EncoderSize;
            std::array<float, 4> EncoderConstants = {};
        };

        void record(Command command);
        // Records a Kind made of arguments where the batch keeps it, so that a draw's
        // command is written once, not built and copied in.
        template <typename Kind, typename... Arguments>
        void emplace(Arguments&&... arguments);
        // What follows recording a command: the batch goes to the render thread once full.
        void recorded(bool present);
        std::span<const std::byte> copy(std::span<const std::byte> bytes);
        UniformData copy(const UniformData& uniforms, std::uint64_t& lastVersion, std::span<const std::byte>& lastBytes);
        void beginFrame();
        // Hands the batch being recorded to the render thread.
        void submit();
        // Waits until no more than frames presents are queued, which is to say recorded but
        // not yet carried out.
        void waitForQueue(std::uint32_t frames);
        void run();
        void execute(Batch& batch);
        void execute(Batch& batch, const Command& command);
        void play(const DrawCall& call);
        // Draws present's source through the colour matrix where one is set, returning what
        // to show instead, or the source.
        TargetHandle filterColours(Backend& backend, const PresentInfo& present);
        // Encodes present's source as HDR10 where the output is, so marking present.
        void encodeHDR(Backend& backend, PresentInfo& present);

        std::unique_ptr<Backend> m_Backend;
        bool m_Threaded;

        // Recording, on the title's thread.
        std::unique_ptr<Batch> m_Batch;
        FrameInfo m_Frame;
        bool m_FrameOpen = false;
        // Set before the title runs, read on the thread that presents.
        float m_DisplayAspect = 0.f;
        std::atomic<bool> m_VerticalSync{ true };
        ShaderHandle m_FilterVertex, m_FilterFragment;
        // Given when the filter is set, made by the presenting thread.
        TargetHandle m_FilterTarget;
        // Guards the colour matrix and the HDR output, set from any thread.
        std::mutex m_OutputMutex;
        std::optional<std::array<float, 9>> m_ColourMatrix;
        ShaderHandle m_EncoderVertex, m_EncoderFragment;
        TargetHandle m_EncoderTarget;
        std::optional<HDROutput> m_HDROutput;
        std::uint32_t m_PassCount = 0;
        std::optional<PassInfo> m_Pass;
        std::uint32_t m_NextTarget = 1;
        std::uint32_t m_NextShader = 1;
        std::uint32_t m_NextTexture = 1;
        std::uint32_t m_NextBuffer = 1;
        std::uint64_t m_VertexVersion = 0;
        std::uint64_t m_FragmentVersion = 0;
        std::span<const std::byte> m_VertexBytes;
        std::span<const std::byte> m_FragmentBytes;

        // Handed between the threads.
        std::mutex m_Mutex;
        std::condition_variable m_QueueChanged;
        std::deque<std::unique_ptr<Batch>> m_Queue;
        std::vector<std::unique_ptr<Batch>> m_Free;
        // Presents queued or being carried out.
        std::uint32_t m_QueuedPresents = 0;
        bool m_Busy = false;
        bool m_Stopping = false;

        // Carrying out, on the render thread.
        Playback m_Playback;
        std::thread m_Thread;
    };
}
