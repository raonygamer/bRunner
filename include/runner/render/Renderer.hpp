#pragma once

#include <runner/Export.hpp>

#include <runner/render/Backend.hpp>
#include <runner/render/DrawTypes.hpp>
#include <runner/render/PassObserver.hpp>
#include <runner/render/RenderTypes.hpp>
#include <runner/support/ByteArena.hpp>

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

namespace runner::render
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
    class RUNNER_API Renderer
    {
    public:
        explicit Renderer(std::unique_ptr<Backend> implementation, bool separateThread = true);
        ~Renderer();
        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;

        const Capabilities& GetCapabilities() const noexcept
        {
            return backend->GetCapabilities();
        }

        // Targets live until destroyed; destroying one a recorded frame uses is deferred by
        // the backend until the frame has finished on the GPU. Handles are given at once;
        // one the backend cannot make draws nothing, as a destroyed one would.
        TargetHandle CreateTarget(const TargetDescription& description);
        void DestroyTarget(TargetHandle target);

        // Shaders and textures live until destroyed, as targets do. A shader is made from a
        // SPIR-V module whose entry point is main.
        ShaderHandle CreateShader(ShaderStage stage, std::span<const std::uint32_t> module);
        void DestroyShader(ShaderHandle shader);
        // Readies a shader that draws give as a fallback, ahead of the first of them, where
        // the renderer reports Capabilities::FallbackShaders.
        void PrepareFallback(ShaderHandle shader);
        TextureHandle CreateTexture(const TextureDescription& description);
        // Replaces one level of one face or slice range with texels laid out as the texture's
        // format is, rows rowPitch bytes apart. A volume's level takes all of its slices,
        // each rows × rowPitch bytes. Uploads may happen inside a pass.
        void UpdateTexture(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch);
        void DestroyTexture(TextureHandle texture);
        // Buffers of vertex data live until destroyed, as textures do. An update replaces
        // bytes from offset: draws recorded before it read the bytes it replaced, and draws
        // after it the new ones. Updates may happen inside a pass. A renderer without
        // Capabilities::Buffers makes none, and draws give their vertices instead.
        BufferHandle CreateBuffer(std::size_t size);
        void UpdateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> bytes);
        void DestroyBuffer(BufferHandle buffer);

        // Observers see the work recorded after they are added, on the render thread. One
        // removed sees nothing more once RemoveObserver returns.
        void AddObserver(PassObserver& observer);
        void RemoveObserver(PassObserver& observer);

        // Opens a pass into color and depth, either of which may be absent, ending the open
        // one. Begins a frame first if none is open.
        void BeginPass(TargetHandle color, TargetHandle depth, Extent size, bool backBuffer);
        void EndPass();

        bool IsInPass() const noexcept
        {
            return pass.has_value();
        }

        // Clears inside the open pass.
        void Clear(const ClearValues& values);

        // Draws inside the open pass. A draw's pipeline formats must be the pass's.
        void Draw(const DrawCall& call);

        // Ends the frame, showing source, or keeping the image shown before where not shown.
        void Present(TargetHandle source, Extent size, bool shown = true);

        // The width over the height frames are shown at from the next present on, whatever
        // their size: the console's display's. Zero shows them at their pixels' own.
        void SetDisplayAspect(float aspect) noexcept
        {
            displayAspect = aspect;
        }

        float GetDisplayAspect() const noexcept
        {
            return displayAspect;
        }

        // Whether frames are shown at the display's vertical blank, from the next present on:
        // otherwise at once where the backend can, tearing. From any thread.
        void SetVerticalSync(bool on) noexcept
        {
            verticalSync.store(on, std::memory_order_relaxed);
        }

        // A matrix of the red, green and blue rows, through which frames are drawn as they
        // are presented: the presenting thread draws each into a target of its own through
        // vertex and fragment, the filter's shaders, which read the frame at binding 2 and
        // the matrix's rows, as vec4, at the fragment uniforms. Set before the title runs.
        void SetColourFilter(ShaderHandle vertex, ShaderHandle fragment);
        static constexpr std::uint32_t FilterSourceBinding = binding::FirstTexture;
        // The matrix from the next present on, or none to show frames as they are. From any
        // thread.
        void SetColourMatrix(std::optional<std::array<float, 9>> matrix);

        // HDR10 output, where the backend has it (Capabilities::HDROutput): the presenting
        // thread draws each frame, once observers have seen it, into an RGB10A2 target of its
        // own through vertex and fragment, the encoder's shaders, which read the frame at
        // FilterSourceBinding and the output's HDROutputConstants at the fragment uniforms.
        // Set before the title runs.
        void SetHDREncoder(ShaderHandle vertex, ShaderHandle fragment);
        // Frames shown as HDR10 from the next present on, with these luminances, or as they
        // are. From any thread.
        void SetHDROutput(std::optional<HDROutput> output);

        // The frame being recorded, or the next one between frames: the frames presented.
        std::uint64_t GetFrameIndex() const noexcept
        {
            return frame.Index;
        }

        // Returns once the backend has carried out everything recorded so far.
        void Finish();

        // The backend, for what only it can answer. Its work runs on the render thread:
        // call into it only after finish, or from an observer.
        Backend& GetBackend() noexcept
        {
            return *backend;
        }

    private:
        struct CreateTargetCommand
        {
            TargetHandle Target;
            TargetDescription Description;
        };

        struct DestroyTargetCommand
        {
            TargetHandle Target;
        };

        struct CreateShaderCommand
        {
            ShaderHandle Shader;
            ShaderStage Stage;
            std::span<const std::uint32_t> Module;
        };

        struct DestroyShaderCommand
        {
            ShaderHandle Shader;
        };

        struct PrepareFallbackCommand
        {
            ShaderHandle Shader;
        };

        struct CreateTextureCommand
        {
            TextureHandle Texture;
            TextureDescription Description;
        };

        struct UpdateTextureCommand
        {
            TextureHandle Texture;
            std::uint32_t Level;
            std::uint32_t Face;
            std::uint32_t RowPitch;
            std::span<const std::byte> Texels;
        };

        struct DestroyTextureCommand
        {
            TextureHandle Texture;
        };

        struct CreateBufferCommand
        {
            BufferHandle Buffer;
            std::size_t Size;
        };

        struct UpdateBufferCommand
        {
            BufferHandle Buffer;
            std::size_t Offset;
            std::span<const std::byte> Bytes;
        };

        struct DestroyBufferCommand
        {
            BufferHandle Buffer;
        };

        struct BeginPassCommand
        {
            PassInfo Pass;
        };

        struct EndPassCommand
        {
        };

        struct ClearCommand
        {
            ClearValues Values;
        };

        // The batch's draw at this index.
        struct DrawCommand
        {
            std::size_t Index;
        };

        struct PresentCommand
        {
            PresentInfo Info;
        };

        struct AddObserverCommand
        {
            PassObserver* Observer;
        };

        struct RemoveObserverCommand
        {
            PassObserver* Observer;
        };

        using Command = std::variant<CreateTargetCommand, DestroyTargetCommand, CreateShaderCommand, DestroyShaderCommand, PrepareFallbackCommand, CreateTextureCommand, UpdateTextureCommand, DestroyTextureCommand, CreateBufferCommand, UpdateBufferCommand, DestroyBufferCommand, BeginPassCommand, EndPassCommand, ClearCommand, DrawCommand, PresentCommand, AddObserverCommand, RemoveObserverCommand>;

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

        void Record(Command command);
        // Records a Kind made of arguments where the batch keeps it, so that a draw's
        // command is written once, not built and copied in.
        template <typename Kind, typename... Arguments>
        void Emplace(Arguments&&... arguments);
        // What follows recording a command: the batch goes to the render thread once full.
        void Recorded(bool present);
        std::span<const std::byte> Copy(std::span<const std::byte> bytes);
        UniformData Copy(const UniformData& uniforms, std::uint64_t& lastVersion, std::span<const std::byte>& lastBytes);
        void BeginFrame();
        // Hands the batch being recorded to the render thread.
        void Submit();
        // Waits until no more than frames presents are queued, which is to say recorded but
        // not yet carried out.
        void WaitForQueue(std::uint32_t frames);
        void Run();
        void Execute(Batch& queued);
        void Execute(Batch& queued, const Command& command);
        void Play(const DrawCall& call);
        // Draws present's source through the colour matrix where one is set, returning what
        // to show instead, or the source.
        TargetHandle FilterColours(Backend& implementation, const PresentInfo& present);
        // Encodes present's source as HDR10 where the output is, so marking present.
        void EncodeHDR(Backend& implementation, PresentInfo& present);

        std::unique_ptr<Backend> backend;
        bool threaded;

        // Recording, on the title's thread.
        std::unique_ptr<Batch> batch;
        FrameInfo frame;
        bool frameOpen = false;
        // Set before the title runs, read on the thread that presents.
        float displayAspect = 0.f;
        std::atomic<bool> verticalSync{ true };
        ShaderHandle filterVertex, filterFragment;
        // Given when the filter is set, made by the presenting thread.
        TargetHandle filterTarget;
        // Guards the colour matrix and the HDR output, set from any thread.
        std::mutex outputMutex;
        std::optional<std::array<float, 9>> colourMatrix;
        ShaderHandle encoderVertex, encoderFragment;
        TargetHandle encoderTarget;
        std::optional<HDROutput> hdrOutput;
        std::uint32_t passCount = 0;
        std::optional<PassInfo> pass;
        std::uint32_t nextTarget = 1;
        std::uint32_t nextShader = 1;
        std::uint32_t nextTexture = 1;
        std::uint32_t nextBuffer = 1;
        std::uint64_t vertexVersion = 0;
        std::uint64_t fragmentVersion = 0;
        std::span<const std::byte> vertexBytes;
        std::span<const std::byte> fragmentBytes;

        // Handed between the threads.
        std::mutex mutex;
        std::condition_variable queueChanged;
        std::deque<std::unique_ptr<Batch>> queue;
        std::vector<std::unique_ptr<Batch>> free;
        // Presents queued or being carried out.
        std::uint32_t queuedPresents = 0;
        bool busy = false;
        bool stopping = false;

        // Carrying out, on the render thread.
        Playback playback;
        std::thread thread;
    };
}
