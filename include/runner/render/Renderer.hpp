#pragma once

#include <runner/Export.hpp>

#include <runner/render/Backend.hpp>
#include <runner/render/DirectFrame.hpp>
#include <runner/render/DrawTypes.hpp>
#include <runner/render/PassObserver.hpp>
#include <runner/render/RenderTypes.hpp>
#include <runner/support/ByteArena.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace runner::render
{
    /// Luminance mapping from the title's SDR image to an HDR10 display.
    struct HDROutput
    {
        float PaperWhite = 200.f; ///< Luminance in nits assigned to SDR white before highlight expansion.
        float Peak = 1000.f;      ///< Maximum display luminance in nits.
        /// Whether to lift highlights toward Peak while preserving hue, bringing white to Peak.
        bool ExpandHighlights = false;

        /// Compares encoder settings.
        ///
        /// @return True when both luminances and the expansion choice match.
        bool operator==(const HDROutput&) const = default;
    };

    /// Number of vec4 fragment constants for HDR encoding.
    ///
    /// The vector holds PaperWhite, Peak, a highlight flag of zero or one, and padding.
    constexpr std::uint32_t HDROutputConstants = 1;

    /// Records NV2A work as frames and passes and dispatches it to the selected backend in order.
    ///
    /// Threaded playback copies transient data into batches. This lets the NV2A layer decode the next frame while
    /// the backend submits the last one. Present() bounds the lead to one frame. With synchronous playback each
    /// call completes before returning and can borrow the caller's data.
    ///
    /// @note Record on one thread at a time. Callbacks run on the playback thread, which is the recording thread
    ///       for synchronous playback.
    class RUNNER_API Renderer
    {
    public:
        /// Takes ownership of a backend and starts the playback thread if requested.
        ///
        /// @param implementation Non-null backend responsible for the device and its resources.
        /// @param separateThread True to run backend calls on a dedicated thread.
        explicit Renderer(std::unique_ptr<Backend> implementation, bool separateThread = true);
        /// Drains recorded work and joins the playback thread before releasing the backend.
        ~Renderer();
        /// Keeps the command stream and backend under one owner.
        Renderer(const Renderer&) = delete;
        /// Prevents replacement of a renderer with live commands and observers.
        Renderer& operator=(const Renderer&) = delete;

        /// Reports the backend's fixed capabilities.
        ///
        /// @return Backend-owned limits and optional features.
        /// @note Callable from any thread while the renderer lives.
        const Capabilities& GetCapabilities() const noexcept
        {
            return backend->GetCapabilities();
        }

        /// Reports the GPU time recent frames took, where Capabilities::FrameTiming says the backend measures it.
        ///
        /// @return Smoothed busy time per frame, zero when unknown.
        /// @note Callable from any thread while the renderer lives.
        std::chrono::nanoseconds GetFrameTime() const noexcept
        {
            return backend->GetFrameTime();
        }

        /// Reserves a target identifier on the recording thread for use by a playback observer.
        ///
        /// @return A unique handle. Its owner creates storage on the backend and retires it after its last use.
        TargetHandle ReserveTarget() noexcept;
        /// Reserves an identifier for a playback observer that creates its own shader.
        /// @return Unique shader handle with no device storage.
        ShaderHandle ReserveShader() noexcept;
        /// Reserves an identifier for a playback observer that creates its own texture.
        /// @return Unique texture handle with no device storage.
        TextureHandle ReserveTexture() noexcept;

        /// Reserves a target handle and records creation of its storage.
        ///
        /// @param description Dimensions, format and optional title address.
        /// @return The identifier to use in subsequent commands until DestroyTarget().
        /// @note Handles are assigned before playback. If creation fails, later commands see the same missing
        ///       resource as after destruction.
        TargetHandle CreateTarget(const TargetDescription& description);
        /// Retires a target after previously recorded uses, deferring storage release until the GPU is done.
        ///
        /// @param target Handle to retire, ignored if zero.
        void DestroyTarget(TargetHandle target);
        /// Adds a second colour attachment to the passes that begin afterwards with a colour target and this depth
        /// target. Draws write it only through PipelineDescription::MaterialWriteMask. Up to MaterialDepths depth
        /// targets carry one each; further associations are ignored.
        ///
        /// @param depth Depth target whose passes carry the material.
        /// @param material Colour target with the depth target's size and samples, or zero to stop attaching one.
        /// @note Clear the association before destroying either target.
        void SetMaterialTarget(TargetHandle depth, TargetHandle material) noexcept;

        /// Records a shader whose SPIR-V entry point is main.
        ///
        /// @param stage Stage for which the shader was compiled.
        /// @param module SPIR-V words needed only until this call returns.
        /// @return Shader handle for subsequent commands, or zero if @p module is empty.
        ShaderHandle CreateShader(ShaderStage stage, std::span<const std::uint32_t> module);
        /// Retires a shader after its recorded uses.
        ///
        /// @param shader Existing shader handle, ignored if zero.
        void DestroyShader(ShaderHandle shader);
        /// Requests early preparation of a general shader on backends supporting Capabilities::FallbackShaders.
        ///
        /// @param shader Existing shader handle, ignored if zero.
        void PrepareFallback(ShaderHandle shader);
        /// Reserves texture storage with undefined contents until uploaded.
        ///
        /// @param description Texture shape, format, mip levels and optional title address.
        /// @return Handle assigned for subsequent commands until DestroyTexture().
        TextureHandle CreateTexture(const TextureDescription& description);
        /// Replaces a complete mip level for one face, including all slices of a volume.
        ///
        /// Uploads may be recorded inside a pass. Each slice occupies the row count times @p rowPitch bytes. An
        /// empty upload is ignored.
        ///
        /// @param texture Texture handle, ignored if zero.
        /// @param level Mip level starting at zero.
        /// @param face Cube face from zero to five, zero for other textures.
        /// @param texels Formatted data needed only during this call.
        /// @param rowPitch Byte spacing between rows of texels or compressed blocks.
        void UpdateTexture(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch);
        /// Retires a sampled texture after its recorded uses.
        ///
        /// @param texture Texture handle, ignored if zero.
        void DestroyTexture(TextureHandle texture);
        /// Requests persistent storage for vertices.
        ///
        /// @param size Requested byte capacity.
        /// @return Buffer handle, or zero if the size is zero or Capabilities::Buffers is false. A draw can
        ///         supply vertices directly in that case.
        BufferHandle CreateBuffer(std::size_t size);
        /// Replaces a byte range in recording order, including inside a pass.
        ///
        /// Earlier draws see the original bytes and later draws see the replacement. Empty uploads are ignored.
        ///
        /// @param buffer Buffer handle, ignored if zero.
        /// @param offset First byte to replace within the buffer.
        /// @param bytes Replacement bytes that must fit from @p offset to the end of the buffer.
        void UpdateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> bytes);
        /// Retires a vertex buffer after its recorded uses.
        ///
        /// @param buffer Buffer handle, ignored if zero.
        void DestroyBuffer(BufferHandle buffer);

        /// Registers for playback callbacks on subsequent work, ignoring repeat registrations.
        ///
        /// @param observer Recipient of frame and pass notifications.
        /// @note Keep the observer alive through RemoveObserver() or until the renderer finishes using it.
        void AddObserver(PassObserver& observer);
        /// Unregisters an observer and waits until no further callback can reach it.
        ///
        /// @param observer Previously registered recipient, ignored if absent.
        /// @note Like Finish(), call this from the recording side, outside playback callbacks.
        void RemoveObserver(PassObserver& observer);

        /// Marks a completed scene for observers before its foreground is composited.
        ///
        /// @param source Back buffer containing the scene.
        /// @param size Pixel extent of that image.
        /// @param sample Raster sample used for this frame.
        /// @return Scene for a subsequent resolve pass, empty on subsequent calls in this frame.
        SceneInfo BeforeInterface(TargetHandle source, Extent size, SceneSample sample = {});
        /// Closes the active render pass and delivers a marker to a registered observer on playback.
        ///
        /// Between passes the marker refers to the frame's last ended pass, whose attachments nothing has drawn to
        /// since. Before the frame's first pass no marker is sent.
        ///
        /// @param observer Recipient registered through the renderer until all submitted work has drained.
        /// @param data Opaque value bytes copied before returning.
        void MarkPass(PassObserver& observer, std::span<const std::byte> data);

        /// Ends any open pass and binds targets for the next one, opening the frame if necessary.
        ///
        /// @param color Colour target, or an empty handle for none.
        /// @param depth Depth or depth-stencil target, or an empty handle for none.
        /// @param size Extent in target pixels.
        /// @param backBuffer Whether the pass draws into the title's presentation target.
        /// @param resolve Scene being transferred if this pass is the foreground stretch.
        /// @param sample Sampling applied to world draws in this pass.
        void BeginPass(TargetHandle color, TargetHandle depth, Extent size, bool backBuffer, SceneInfo resolve = {}, SceneSample sample = {});
        /// Closes the current pass if one is open.
        void EndPass();

        /// Checks the recording side for an active pass.
        ///
        /// @return True between BeginPass() and its explicit or implicit end.
        bool IsInPass() const noexcept
        {
            return pass.has_value();
        }

        /// @return Attachments and sampling on the recording thread, or null outside a pass.
        /// @note Borrowed until the next pass change.
        const PassInfo* GetCurrentPass() const noexcept;

        /// Records a target clear, ignored outside a pass.
        ///
        /// @param values Aspects, region and replacement values.
        void Clear(const ClearValues& values);

        /// Records a draw in the current pass, ignoring empty draws and draws outside a pass.
        ///
        /// @param call Pipeline, state and data for this draw.
        /// @note Pipeline attachment formats must match the pass. The caller may reuse its input bytes on return.
        void Draw(const DrawCall& call);

        /// Ends the pass and frame, optionally keeping the previous image visible.
        ///
        /// With threaded playback, submits the current batch and throttles recording to at most one outstanding
        /// present.
        ///
        /// @param source Target containing the completed image.
        /// @param size Extent in target pixels.
        /// @param format Storage of source, BGRA8 or Capabilities::TitleColor.
        /// @param shown True to display this image, false to keep the previous one.
        void Present(TargetHandle source, Extent size, Format format, bool shown = true);

        /// Presents a gamma-corrected frame and identifies the lookup for observers.
        ///
        /// @param source Corrected target.
        /// @param size Extent in target pixels.
        /// @param format Storage of source.
        /// @param shown Whether to display this image.
        /// @param ramp Applied RGB ramp, or an empty handle for identity.
        void Present(TargetHandle source, Extent size, Format format, bool shown, TextureHandle ramp);

        /// Sets the console display proportions for the next and following presentations.
        ///
        /// @param aspect Display width divided by height, zero to preserve native pixel proportions.
        void SetDisplayAspect(float aspect) noexcept
        {
            displayAspect = aspect;
        }

        /// Reads the aspect used to record presentations.
        ///
        /// @return Display width divided by height, or zero to use the source dimensions.
        float GetDisplayAspect() const noexcept
        {
            return displayAspect;
        }

        /// Sets the pacing requested from the next recorded present onward.
        ///
        /// @param on True to synchronize with vertical blank, false for immediate display when available.
        /// @note Callable from any thread. Immediate presentation may tear and depends on backend support.
        void SetVerticalSync(bool on) noexcept
        {
            verticalSync.store(on, std::memory_order_relaxed);
        }

        /// Installs the shaders for applying a colour matrix to the frame in a separate target.
        ///
        /// The same pass reduces frames deeper than BGRA8 to it when no HDR10 encoder reads them, with the identity
        /// matrix if none is set.
        ///
        /// @param vertex Vertex shader for the full-screen triangle.
        /// @param fragment Fragment shader applying the matrix to the source.
        /// @note Set before the title runs and keep the shaders alive during playback. The fragment stage reads
        ///       the image at FilterSourceBinding and three vec4 rows of RGB coefficients. The first row's fourth
        ///       component is the amplitude of the noise to add before the target rounds, zero for none.
        void SetColourFilter(ShaderHandle vertex, ShaderHandle fragment);
        /// Image binding read by both presentation filters.
        static constexpr std::uint32_t FilterSourceBinding = binding::FirstTexture;
        /// Selects the colour transformation applied before presentation observers run.
        ///
        /// @param matrix Row-major three by three RGB transform, or no value to bypass filtering.
        /// @note Callable from any thread. Playback reads the matrix when it processes a present.
        void SetColourMatrix(std::optional<std::array<float, 9>> matrix);

        /// Installs the shaders for converting a frame to RGB10A2 after presentation observers run.
        ///
        /// @param vertex Vertex shader for the full-screen triangle.
        /// @param fragment Fragment shader converting SDR to HDR10.
        /// @note Set before the title runs and keep the shaders alive during playback. The encoder reads the
        ///       frame at FilterSourceBinding and uses HDROutputConstants fragment vectors.
        void SetHDREncoder(ShaderHandle vertex, ShaderHandle fragment);
        /// Requests HDR10 encoding where Capabilities::HDROutput permits it.
        ///
        /// @param output Luminance mapping and highlight policy, or no value to keep SDR output.
        /// @note Callable from any thread. Playback reads the settings at presentation.
        void SetHDROutput(std::optional<HDROutput> output);

        /// Reserves an independent presentation target before recording begins.
        ///
        /// @param vertex Native surface vertex shader.
        /// @param fragment Native surface fragment shader.
        /// @note Requires a dedicated playback thread. Call from the recording thread at startup.
        void SetDirectShaders(ShaderHandle vertex, ShaderHandle fragment);

        /// Replaces the current display with an owned host picture, or clears the override.
        ///
        /// @param picture Complete picture, null to return to the title at its next present.
        /// @return False for unsupported playback or invalid geometry.
        /// @note Callable from any thread. Keeps only the most recent pending picture.
        bool SubmitDirect(std::shared_ptr<const DirectFrame> picture);

        /// Returns presentation to the title and releases all producer-owned images and geometry.
        /// @note Call after stopping the producer, before unloading its module. Never call on playback.
        void ReleaseDirect();

        /// Counts presentations on the recording side.
        ///
        /// @return Current frame index, or the next one between frames, starting at zero.
        std::uint64_t GetFrameIndex() const noexcept
        {
            return frame.Index;
        }

        /// Submits pending work and waits for the backend to process every recorded command.
        ///
        /// @note This synchronizes CPU playback only. GPU work may remain outstanding. Never wait from a playback
        ///       callback.
        void Finish();

        /// Borrows the underlying implementation for operations requiring direct backend access.
        ///
        /// @return Backend owned by this renderer.
        /// @note Use only in an observer callback or after Finish() while playback remains idle.
        Backend& GetBackend() noexcept
        {
            return *backend;
        }

    private:
        /// @param depth Depth target of a pass.
        /// @return Its material target, zero if none.
        TargetHandle MaterialOf(TargetHandle depth) const noexcept;

        /// Associates a new target handle with its requested storage during playback.
        struct CreateTargetCommand
        {
            TargetHandle Target;           ///< Handle reserved by the recording thread.
            TargetDescription Description; ///< Target dimensions, format and title address.
        };

        /// Retires target storage in command order.
        struct DestroyTargetCommand
        {
            TargetHandle Target; ///< Handle to remove from the target table.
        };

        /// Carries a portable shader module to backend creation.
        struct CreateShaderCommand
        {
            ShaderHandle Shader;                   ///< New identifier for the compiled shader.
            ShaderStage Stage;                     ///< Stage that executes the module.
            std::span<const std::uint32_t> Module; ///< SPIR-V words kept alive through playback.
        };

        /// Retires a shader after earlier draws.
        struct DestroyShaderCommand
        {
            ShaderHandle Shader; ///< Shader identifier to remove.
        };

        /// Requests shader preparation ahead of fallback draws.
        struct PrepareFallbackCommand
        {
            ShaderHandle Shader; ///< Existing general shader to prepare.
        };

        /// Allocates a sampled image before its first upload.
        struct CreateTextureCommand
        {
            TextureHandle Texture;          ///< New identifier for the sampled image.
            TextureDescription Description; ///< Shape, levels, format and title address.
        };

        /// Replaces texels at one mip level and face.
        struct UpdateTextureCommand
        {
            TextureHandle Texture;             ///< Destination image handle.
            std::uint32_t Level;               ///< Zero-based mip level.
            std::uint32_t Face;                ///< Cube layer from zero to five, or zero otherwise.
            std::uint32_t RowPitch;            ///< Byte distance between consecutive rows of texels or blocks.
            std::span<const std::byte> Texels; ///< Image bytes kept alive through playback.
        };

        /// Retires a sampled image in recording order.
        struct DestroyTextureCommand
        {
            TextureHandle Texture; ///< Texture identifier to remove.
        };

        /// Reserves persistent storage for vertex streams.
        struct CreateBufferCommand
        {
            BufferHandle Buffer; ///< New vertex buffer identifier.
            std::size_t Size;    ///< Allocation size in bytes.
        };

        /// Writes a byte range between earlier and later uses of a vertex buffer.
        struct UpdateBufferCommand
        {
            BufferHandle Buffer;              ///< Destination vertex buffer.
            std::size_t Offset;               ///< First byte to replace relative to the buffer start.
            std::span<const std::byte> Bytes; ///< Replacement data kept alive through playback.
        };

        /// Retires a persistent vertex buffer after recorded reads.
        struct DestroyBufferCommand
        {
            BufferHandle Buffer; ///< Buffer identifier to remove.
        };

        /// Starts a new attachment scope on playback.
        struct BeginPassCommand
        {
            PassInfo Pass;     ///< Frame and pass indices, attachments and drawable area.
            SceneInfo Resolve; ///< A nonempty source permits an observer to replace the stretch.
        };

        /// Closes the active playback pass without repeating the attachment data.
        struct EndPassCommand
        {
            PassObserver* Observer = nullptr;  ///< Optional recipient of an explicitly marked pass.
            std::span<const std::byte> Data{}; ///< Snapshot in the recording batch's arena.
        };

        /// Delivers a marker for a pass that has already ended, with no draws since.
        struct MarkCommand
        {
            PassInfo Pass;                     ///< The frame's last ended pass.
            PassObserver* Observer;            ///< Recipient of the marker.
            std::span<const std::byte> Data{}; ///< Snapshot in the recording batch's arena.
        };

        /// Replaces selected parts of the active attachments.
        struct ClearCommand
        {
            ClearValues Values; ///< Aspects, clear values and region for the operation.
        };

        /// Refers to a draw stored separately to keep all other commands compact.
        struct DrawCommand
        {
            std::size_t Index; ///< Position of the draw in this batch's Draws array.
        };

        /// Closes a frame and applies its display choices.
        struct PresentCommand
        {
            PresentInfo Info; ///< Source and presentation settings as recorded, before playback filters.
        };

        /// Adds a callback recipient at this point in the stream.
        struct AddObserverCommand
        {
            PassObserver* Observer; ///< Borrowed recipient of later callbacks.
        };

        /// Ends an observer's registration in playback order.
        struct RemoveObserverCommand
        {
            PassObserver* Observer; ///< Recipient to remove before further notifications.
        };

        /// One operation in the ordered stream from recording to playback.
        using Command = std::variant<CreateTargetCommand, DestroyTargetCommand, CreateShaderCommand, DestroyShaderCommand, PrepareFallbackCommand, CreateTextureCommand, UpdateTextureCommand, DestroyTextureCommand, CreateBufferCommand, UpdateBufferCommand, DestroyBufferCommand, BeginPassCommand, EndPassCommand, SceneInfo, ClearCommand, DrawCommand, PresentCommand, AddObserverCommand, RemoveObserverCommand, MarkCommand>;

        /// Unit of work transferred to the render thread with storage retained for reuse.
        struct Batch
        {
            std::vector<Command> Commands; ///< Operations in recording order.
            std::vector<DrawCall> Draws;   ///< Draw inputs stored outside the command variant to keep it small.
            support::ByteArena Bytes;      ///< Arena backing transient data referenced by the batch.
            std::uint32_t Presents = 0;    ///< Number of frame boundaries charged to playback until this batch completes.
        };

        /// State of the frame being executed, independent of recording progress.
        struct Playback
        {
            std::vector<PassObserver*> Observers;  ///< Borrowed recipients currently registered in the playback stream.
            std::uint64_t TitleFrame = 0;          ///< Logical index seen by observers across independent presents.
            bool FrameOpen = false;                ///< Whether the backend has begun a frame without presenting it.
            std::optional<PassInfo> Pass;          ///< Active attachments and pass identity during playback.
            Extent FilterSize;                     ///< Current dimensions of the reusable colour-filter target.
            Format FilterFormat = Format::Unknown; ///< Current storage of the reusable colour-filter target.
            /// Three RGB matrix rows padded to vec4 alignment, the first one's padding holding the noise amplitude.
            std::array<float, 12> FilterRows = {};
            Extent EncoderSize; ///< Current dimensions of the reusable HDR10 target.
            /// Luminance settings and highlight flag packed for the fragment stage.
            std::array<float, 4> EncoderConstants = {};
        };

        /// Draws and presents an independent picture, preserving any open title pass.
        ///
        /// @param picture Most recently submitted picture, null to release the display.
        void ShowDirect(const std::shared_ptr<const DirectFrame>& picture);

        /// Appends an operation to the batch or executes it immediately for synchronous playback.
        ///
        /// @param command Operation to process.
        void Record(Command command);
        /// Constructs an operation in place to avoid copying it into the command stream.
        ///
        /// @tparam Kind Command variant alternative to construct.
        /// @tparam Arguments Constructor argument types.
        /// @param arguments Forwarded payload of the command.
        template <typename Kind, typename... Arguments>
        void Emplace(Arguments&&... arguments);
        /// Counts a recorded presentation and submits the batch when either size limit is reached.
        ///
        /// @param present Whether this operation ends a frame.
        void Recorded(bool present);
        /// Retains input for playback.
        ///
        /// @param bytes Transient source bytes to retain.
        /// @return Batch-owned copy when threaded, otherwise the original range.
        std::span<const std::byte> Copy(std::span<const std::byte> bytes);
        /// Retains a uniform block, reusing a matching nonzero version and size within this batch.
        ///
        /// @param uniforms Current stage's bytes and version.
        /// @param lastVersion Cached version for this stage, updated when copying.
        /// @param lastBytes Cached byte range for this stage, updated when copying.
        /// @return Block referencing retained bytes and carrying the caller's version.
        UniformData Copy(const UniformData& uniforms, std::uint64_t& lastVersion, std::span<const std::byte>& lastBytes);
        /// Opens the recording frame and restarts pass numbering.
        void BeginFrame();
        /// Transfers a nonempty batch to playback and starts another with no borrowed uniform copies.
        void Submit();
        /// Blocks until playback is within the requested presentation limit, counting the active batch.
        ///
        /// @param frames Maximum unfinished presents, or zero to wait for all batches to finish.
        void WaitForQueue(std::uint32_t frames);
        /// Processes queued batches on the render thread until stopped, recycling their storage.
        void Run();
        /// Plays the entire batch in order and resets its storage for reuse.
        ///
        /// @param queued Batch owning the command data and referenced bytes.
        void Execute(Batch& queued);
        /// Dispatches one command and emits observer callbacks at frame and pass boundaries.
        ///
        /// @param queued Batch owning the command data and referenced bytes.
        /// @param command Operation to process.
        void Execute(Batch& queued, const Command& command);
        /// Sends a draw to the backend if a playback pass is open.
        ///
        /// @param call Inputs kept alive through the draw.
        void Play(const DrawCall& call);
        /// Draws the source through the current colour matrix, or reduces a deeper source to dithered BGRA8.
        ///
        /// @param implementation Backend currently processing the frame.
        /// @param present Recorded source, updated with the filtered target and its format when the filter runs.
        /// @param encoded Whether the HDR10 encoder reads the result, which then keeps the source's depth.
        void FilterColours(Backend& implementation, PresentInfo& present, bool encoded);
        /// Draws into the encoder target when HDR10 is enabled and supported, marking the resulting presentation.
        ///
        /// @param implementation Backend currently processing the frame.
        /// @param present Presentation updated with the encoded source and HDR flag when conversion runs.
        /// @param output Luminance mapping, or no value when this frame is not encoded.
        void EncodeHDR(Backend& implementation, PresentInfo& present, const std::optional<HDROutput>& output);
        /// Reads the HDR10 settings that apply to the frame being presented.
        ///
        /// @param implementation Backend currently processing the frame.
        /// @return Settings when HDR10 is requested, supported and its encoder is installed.
        std::optional<HDROutput> Encoding(const Backend& implementation);

        std::unique_ptr<Backend> backend; ///< Implementation owned for the lifetime of playback.
        bool threaded;                    ///< Whether a dedicated thread executes the recorded batches.

        std::unique_ptr<Batch> batch;           ///< Current recording batch owned by the title side.
        FrameInfo frame;                        ///< Frame number assigned to new commands.
        bool sceneSent = false;                 ///< The current frame has reached its first interface draw.
        bool frameOpen = false;                 ///< Whether recording has started the current frame.
        float displayAspect = 0.f;              ///< Width divided by height copied into future presents, zero for native proportions.
        std::atomic<bool> verticalSync{ true }; ///< Pacing request sampled when recording a presentation.
        ShaderHandle filterVertex,              ///< Vertex stage of the colour filter.
            filterFragment;                     ///< Fragment stage applying the RGB matrix.
        TargetHandle filterTarget;              ///< Handle reserved at filter setup for a target allocated during playback.
        std::mutex outputMutex;                 ///< Protects both the colour matrix and HDR settings across threads.
        /// Optional row-major RGB transform read at presentation.
        std::optional<std::array<float, 9>> colourMatrix;
        ShaderHandle encoderVertex,                      ///< Vertex stage of the HDR encoder.
            encoderFragment;                             ///< Fragment stage producing HDR10 output.
        TargetHandle encoderTarget;                      ///< Handle reserved at encoder setup for the reusable RGB10A2 output.
        std::optional<HDROutput> hdrOutput;              ///< Requested HDR mapping, absent for SDR output.
        std::uint32_t passCount = 0;                     ///< Next zero-based pass index in the current recording frame.
        std::optional<PassInfo> pass;                    ///< Pass currently accepting recorded clears and draws.
        std::optional<PassInfo> closed;                  ///< The current frame's last closed pass, while nothing has drawn since.
        static constexpr std::size_t MaterialDepths = 4; ///< Depth targets that can carry a material target.
        /// Material target of each depth target's passes, empty entries with a zero depth.
        std::array<std::pair<TargetHandle, TargetHandle>, MaterialDepths> materials{};
        std::uint32_t nextTarget = 1;             ///< Next unused target identifier, including internal presentation targets.
        std::uint32_t nextShader = 1;             ///< Next unused shader identifier, reserving zero for absence.
        std::uint32_t nextTexture = 1;            ///< Next unused texture identifier, reserving zero for absence.
        std::uint32_t nextBuffer = 1;             ///< Next unused vertex buffer identifier, reserving zero for absence.
        std::uint64_t vertexVersion = 0;          ///< Last vertex uniform version retained in the current batch.
        std::uint64_t fragmentVersion = 0;        ///< Last fragment uniform version retained in the current batch.
        std::span<const std::byte> vertexBytes;   ///< Batch storage reusable for a matching vertex uniform version.
        std::span<const std::byte> fragmentBytes; ///< Batch storage reusable for a matching fragment uniform version.

        std::mutex mutex;                         ///< Protects the batch queues, playback status and stop request.
        std::condition_variable queueChanged;     ///< Signals work arrival, batch completion and shutdown.
        std::deque<std::unique_ptr<Batch>> queue; ///< Submitted batches waiting in playback order.
        std::vector<std::unique_ptr<Batch>> free; ///< Completed batches whose allocated storage can be reused.
        std::uint32_t queuedPresents = 0;         ///< Presents waiting in the queue or being executed.
        bool busy = false;                        ///< Whether the render thread is executing a dequeued batch.
        bool stopping = false;                    ///< Whether the worker should exit once the queue empties.

        struct DirectOutput;
        std::unique_ptr<DirectOutput> direct;              ///< Playback resources allocated only for independent drawing.
        std::shared_ptr<const DirectFrame> pendingPicture; ///< Latest complete picture, guarded by mutex.
        bool pictureChanged = false;                       ///< True until playback takes the latest submission.
        bool drawingPicture = false;                       ///< Whether playback holds producer-owned geometry outside the queue lock.
        Playback playback;                                 ///< Frame, pass and filter state used only on the playback side.
        std::thread thread;                                ///< Worker joined before backend destruction, absent for synchronous playback.
    };
}
