#pragma once

#include <runner/Export.hpp>

#include <runner/nv2a/GPU.hpp>
#include <runner/support/ByteArena.hpp>

#include <bjit/guest/Memory.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <variant>
#include <vector>

namespace runner::nv2a
{
    /// Delivers Direct3D commands to the NV2A layer in submission order.
    ///
    /// With a worker, the title records batches and may run one frame ahead. Each batch owns copies of the
    /// methods, indices and inline vertices the XDK would have copied into its push buffer. GPU time advances as
    /// the worker consumes commands. In synchronous mode every operation completes before the call returns.
    ///
    /// @note Submit from one thread at a time. The title must retain resources referenced by address, including
    ///       vertex arrays and textures, until the GPU reaches their fence.
    class RUNNER_API GPUThread
    {
    public:
        /// Connects the Direct3D submission path to the NV2A layer.
        ///
        /// @param emulatedGPU Consumer of the commands, which must outlive this object.
        /// @param separateThread True to start a worker, false to execute on the calling thread.
        GPUThread(GPU& emulatedGPU, bool separateThread);
        /// Drains recorded work and joins the worker before releasing its queue and payload storage.
        ~GPUThread();
        /// Prevents multiple producers from owning the same worker and command storage.
        GPUThread(const GPUThread&) = delete;
        /// Preserves the worker's references to its queue and progress state.
        GPUThread& operator=(const GPUThread&) = delete;

        /// Reports the GPU time recent frames took, as the renderer measures it.
        ///
        /// @return Smoothed busy time per frame, zero when unknown.
        /// @note Callable from any thread.
        std::chrono::nanoseconds GetFrameTime() const noexcept
        {
            return gpu.GetRenderer().GetFrameTime();
        }

        /// Submits a sequence of push buffer methods, retaining an incomplete final method for the next call.
        ///
        /// @param words Title method words, safe to reuse on return.
        void Execute(std::span<const std::uint32_t> words);
        /// Marks a return to the start of the push buffer, discarding any unfinished method.
        void Restart();
        /// Selects the destinations for subsequent draws and clears.
        ///
        /// @param color Color surface descriptor, empty to detach.
        /// @param zeta Depth and stencil surface descriptor, empty to detach.
        void SetSurfaces(const ColorSurface& color, const ZetaSurface& zeta);
        /// Identifies the surface used for back buffer rendering and resolution scaling.
        ///
        /// @param address Title address of the back buffer pixels.
        /// @param size Back buffer extent in title pixels.
        void SetBackBuffer(bjit::guest::Address address, render::Extent size);
        /// Marks the boundary between scene and interface drawing.
        ///
        /// @param drawing True while subsequent draws belong to the interface.
        void SetInterface(bool drawing);
        /// Closes the active render pass and delivers a marker to a registered observer on playback.
        ///
        /// @param observer Recipient registered through the renderer until all submitted work has drained.
        /// @param data Opaque value bytes copied before returning. No marker is sent before the frame's first pass.
        void MarkPass(render::PassObserver& observer, std::span<const std::byte> data);
        /// Requests that the next presentation keep the previous frame on display.
        void RepeatFrame();
        /// Submits a contiguous range of the currently bound arrays.
        ///
        /// @param primitive Primitive topology.
        /// @param first First vertex in the arrays.
        /// @param count Number of vertices to read.
        void DrawArrays(Primitive primitive, std::uint32_t first, std::uint32_t count);
        /// Submits an indexed draw using the bound vertex arrays.
        ///
        /// @param primitive Primitive topology.
        /// @param elements 16-bit indices, safe to reuse on return.
        void DrawElements(Primitive primitive, std::span<const std::uint16_t> elements);
        /// Submits a draw whose complete vertex data is supplied by the caller.
        ///
        /// @param primitive Primitive topology.
        /// @param vertices Packed vertex bytes in enabled attribute order, safe to reuse on return.
        void DrawInline(Primitive primitive, std::span<const std::byte> vertices);
        /// Records all three display lookup tables before returning.
        ///
        /// @param red Red intensities in input byte order.
        /// @param green Green intensities in input byte order.
        /// @param blue Blue intensities in input byte order.
        void SetGammaRamp(std::span<const std::uint8_t, GPU::GammaEntries> red, std::span<const std::uint8_t, GPU::GammaEntries> green, std::span<const std::uint8_t, GPU::GammaEntries> blue);
        /// Ends the frame and submits the batch, waiting until at most one presentation remains outstanding.
        ///
        /// @param source Surface to display through the current gamma ramp.
        void Present(const ColorSurface& source);
        /// Schedules allocation of a BGRA8 image for native draws.
        ///
        /// @param image Unique image number assigned by the caller.
        /// @param size Image dimensions in pixels.
        void CreateNativeImage(std::uint32_t image, render::Extent size);
        /// Replaces a native image's pixels in command order.
        ///
        /// @param image Live image number.
        /// @param texels Complete BGRA8 image, safe to reuse on return.
        /// @param rowPitch Byte distance between successive rows.
        void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch);
        /// Schedules release of the image after its preceding uses.
        ///
        /// @param image Image number to retire.
        void DestroyNativeImage(std::uint32_t image);
        /// Submits textured triangles in order with the title's drawing.
        ///
        /// @param image Native image number to sample.
        /// @param vertices Three vertices per triangle, safe to reuse on return.
        /// @param clip Clipping rectangle in title surface pixels.
        /// @param depthMode Depth policy for this batch.
        void DrawNative(std::uint32_t image, std::span<const NativeVertex> vertices, NativeClip clip, NativeDepth depthMode = NativeDepth::Overlay);

        /// Submits all preceding work and publishes @p time once the NV2A layer has consumed it.
        ///
        /// @note The title can poll the time word without calling Finish. Keep the word mapped until the command
        ///       executes.
        /// @param timeAddress Title address of the aligned 32-bit time word, zero to publish only to the host.
        /// @param time Device fence value to publish.
        void Reach(bjit::guest::Address timeAddress, std::uint32_t time);
        /// Submits recorded work and waits for the given fence or for the worker to run out of work.
        ///
        /// @param time Device time to reach, compared across 32-bit wraparound.
        void WaitFor(std::uint32_t time);
        /// Submits the current batch and waits until the NV2A layer has processed all recorded commands.
        void Finish();

        /// Reads the latest fence without waiting.
        ///
        /// @return Last device time published by Reach, initially zero.
        std::uint32_t GetReached() const noexcept
        {
            return reached.load(std::memory_order_acquire);
        }

    private:
        /// A fragment of the method stream, which can cross batch boundaries.
        struct ExecuteCommand
        {
            /// Push words in batch storage or borrowed during synchronous execution.
            std::span<const std::uint32_t> Words;
        };

        /// Boundary at which any partial method loses its continuation.
        struct RestartCommand
        {
        };

        /// Replacement color and depth bindings for later commands.
        struct SetSurfacesCommand
        {
            ColorSurface Color; ///< Color attachment, empty if unbound.
            ZetaSurface Zeta;   ///< Depth and stencil attachment, empty if unbound.
        };

        /// Back buffer identity and reference dimensions for scaling.
        struct SetBackBufferCommand
        {
            bjit::guest::Address Address; ///< Title address of the pixels.
            render::Extent Size;          ///< Display extent in the title's coordinate space.
        };

        /// Transition between scene and interface drawing.
        struct SetInterfaceCommand
        {
            bool Drawing; ///< True on entry to the interface, false on return to the scene.
        };

        /// Ordered marker placed after all preceding push methods.
        struct MarkPassCommand
        {
            render::PassObserver* Observer;  ///< Registered on the renderer until this queue drains.
            std::span<const std::byte> Data; ///< Bytes held by this batch until recording.
        };

        /// Request to leave the prior frame visible at the next present.
        struct RepeatFrameCommand
        {
        };

        /// Contiguous vertex range read from the current array bindings.
        struct DrawArraysCommand
        {
            Primitive Mode;      ///< Topology used to assemble the supplied vertices.
            std::uint32_t First; ///< Index of the first vertex in the arrays.
            std::uint32_t Count; ///< Number of consecutive vertices.
        };

        /// Indexed primitive that reads its vertices from the current arrays.
        struct DrawElementsCommand
        {
            Primitive Mode; ///< Topology used to assemble the supplied vertices.
            /// Index stream retained until execution by the batch or synchronous caller.
            std::span<const std::uint16_t> Elements;
        };

        /// Primitive whose packed vertices travel with the command.
        struct DrawInlineCommand
        {
            Primitive Mode;                      ///< Topology used to assemble the supplied vertices.
            std::span<const std::byte> Vertices; ///< Enabled attribute bytes in vertex order, valid through execution.
        };

        /// Complete set of per-channel display lookup tables.
        struct SetGammaRampCommand
        {
            /// Consecutive red, green and blue tables of GPU::GammaEntries bytes each.
            std::span<const std::uint8_t> Ramps;
        };

        /// End of a frame counted against the recording lead.
        struct PresentCommand
        {
            ColorSurface Source; ///< Color surface whose contents are to be shown.
        };

        /// Allocation request for a caller-numbered native image.
        struct CreateNativeImageCommand
        {
            std::uint32_t Image; ///< New image number.
            render::Extent Size; ///< Dimensions of the allocation in pixels.
        };

        /// Complete upload for an existing native image.
        struct UpdateNativeImageCommand
        {
            std::uint32_t Image;               ///< Image number receiving the upload.
            std::span<const std::byte> Texels; ///< BGRA8 rows retained until the command executes.
            std::uint32_t RowPitch;            ///< Bytes between consecutive row starts.
        };

        /// Release of a native image after the commands that sample it.
        struct DestroyNativeImageCommand
        {
            std::uint32_t Image; ///< Image number to retire.
        };

        /// Clipped triangle list blended over the current color surface.
        struct DrawNativeCommand
        {
            std::uint32_t Image;                    ///< Image number sampled by the triangles.
            std::span<const NativeVertex> Vertices; ///< Vertices retained through execution, three per triangle.
            NativeDepth DepthMode;                  ///< Scene depth interaction.
            NativeClip Clip;                        ///< Bounds in title surface pixels.
        };

        /// Fence published after the preceding commands have been processed.
        struct ReachCommand
        {
            bjit::guest::Address TimeAddress; ///< Optional title address of the fence word.
            std::uint32_t Time;               ///< Device time published to the host and any title time word.
        };

        /// One operation in the ordered stream from Direct3D to the NV2A layer.
        using Command = std::variant<ExecuteCommand, RestartCommand, SetSurfacesCommand, SetBackBufferCommand, SetInterfaceCommand, MarkPassCommand, RepeatFrameCommand, DrawArraysCommand, DrawElementsCommand, DrawInlineCommand, SetGammaRampCommand, PresentCommand, CreateNativeImageCommand, UpdateNativeImageCommand, DestroyNativeImageCommand, DrawNativeCommand, ReachCommand>;

        /// Unit of work passed to the worker together with the payload storage its commands reference.
        struct Batch
        {
            std::vector<Command> Commands; ///< Operations to execute in recording order.
            support::ByteArena Bytes;      ///< Stable storage for copied spans, reset after the entire batch finishes.
            std::uint32_t Presents = 0;    ///< Present commands counted against the outstanding frame limit.
        };

        /// Moves an operation into the active batch or executes it immediately in synchronous mode.
        ///
        /// @param command Command whose spans must remain valid through execution.
        void Record(Command command);
        /// Constructs an operation directly in its batch slot, or dispatches it immediately in synchronous mode.
        ///
        /// @tparam Kind Command alternative to construct.
        /// @tparam Arguments Types forwarded to the selected command.
        /// @param arguments Constructor arguments in command field order.
        template <typename Kind, typename... Arguments>
        void Emplace(Arguments&&... arguments);
        /// Accounts for the appended operation and submits when either the command or byte limit is reached.
        ///
        /// @param present True for an operation that presents a frame.
        void Recorded(bool present);
        /// Keeps transient caller data available until the command consumes it.
        ///
        /// @param bytes Payload to retain.
        /// @return View into the batch's arena, or the original span for immediate execution.
        std::span<const std::byte> Copy(std::span<const std::byte> bytes);
        /// Transfers a nonempty batch to the worker and starts recording into recycled or new storage.
        void Submit();
        /// Consumes batches in order until shutdown, executing outside the queue lock and returning storage for
        /// reuse.
        void Run();
        /// Dispatches one recorded operation, publishing progress for fences.
        ///
        /// @param command Operation whose payload remains valid until dispatch returns.
        void Execute(const Command& command);
        /// Joins the previous partial method to the new words and retains any unfinished tail. Unsupported
        /// control flow discards the undecoded remainder.
        ///
        /// @param words Next words of the title's push stream.
        void ExecuteWords(std::span<const std::uint32_t> words);

        GPU& gpu;      ///< Borrowed NV2A layer, accessed by the worker or synchronously by the producer.
        bool threaded; ///< Whether batches are consumed on a dedicated worker.

        /// Batch exclusively owned by the recording thread until submission.
        std::unique_ptr<Batch> batch;

        /// Protects the submitted queue, free list and worker status.
        std::mutex mutex;
        std::condition_variable queueChanged; ///< Wakes the worker when a batch arrives or shutdown begins.
        /// Wakes producers waiting for fence progress, batch completion or room for another frame.
        std::condition_variable progressed;
        std::deque<std::unique_ptr<Batch>> queue; ///< Batches waiting for the worker in submission order.
        std::vector<std::unique_ptr<Batch>> free; ///< Completed batches whose command and byte capacities can be reused.
        std::uint32_t queuedPresents = 0;         ///< Pending presentations including those in the batch being executed.
        bool busy = false;                        ///< Whether the worker has removed a batch and is still executing it.
        bool stopping = false;                    ///< Requests worker exit once the submitted queue is empty.
        /// Last device time published after completing its preceding operations.
        std::atomic<std::uint32_t> reached{ 0 };

        /// Prefix of the next method retained by the consumer between submissions.
        std::vector<std::uint32_t> incomplete;
        bool reportedUnsupported = false; ///< Whether an unsupported push buffer jump or call has already been logged.
        std::thread thread;               ///< Consumer of submitted batches, inactive for synchronous execution.
    };
}
