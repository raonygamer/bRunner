#pragma once

#include <runner/Export.hpp>

#include <runner/nv2a/GPU.hpp>
#include <runner/support/ByteArena.hpp>

#include <bjit/guest/Memory.hpp>

#include <atomic>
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
    // Hands the NV2A layer its work, in the order the Direct3D replacement gives it.
    //
    // Threaded, the layer works on a thread of its own, as the console's GPU works apart
    // from its CPU: the title's thread records the work, with copies of what the title may
    // reuse as soon as the library returns (the methods, indices and vertices the library
    // would have copied into the push buffer), and goes on. The GPU's time, which the
    // library reads to know when the GPU is done with a resource, follows the layer's
    // progress, so the title keeps the resources a draw reads, such as its vertex arrays
    // and textures, until the layer has read them. Recording runs at most one frame ahead
    // of the layer.
    //
    // Unthreaded, each call runs on the layer before it returns, and the GPU's time is
    // reached as soon as it is set.
    //
    // Calls come from one thread at a time.
    class RUNNER_API GPUThread
    {
    public:
        GPUThread(GPU& emulatedGPU, bool separateThread);
        // Waits for the work recorded so far.
        ~GPUThread();
        GPUThread(const GPUThread&) = delete;
        GPUThread& operator=(const GPUThread&) = delete;

        // Methods the title's library wrote, which may end in the middle of one: the rest of
        // it is taken from the next words.
        void Execute(std::span<const std::uint32_t> words);
        // The library starts writing methods again from the push buffer's start; a method
        // still incomplete is dropped.
        void Restart();
        void SetSurfaces(const ColorSurface& color, const ZetaSurface& zeta);
        void SetBackBuffer(bjit::guest::Address address, render::Extent size);
        void SetInterface(bool drawing);
        void RepeatFrame();
        void DrawArrays(Primitive primitive, std::uint32_t first, std::uint32_t count);
        void DrawElements(Primitive primitive, std::span<const std::uint16_t> elements);
        void DrawInline(Primitive primitive, std::span<const std::byte> vertices);
        void SetGammaRamp(std::span<const std::uint8_t, GPU::GammaEntries> red, std::span<const std::uint8_t, GPU::GammaEntries> green, std::span<const std::uint8_t, GPU::GammaEntries> blue);
        void Present(const ColorSurface& source);
        // Native drawing; see GPU. The texels and vertices are copied as they are recorded.
        void CreateNativeImage(std::uint32_t image, render::Extent size);
        void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch);
        void DestroyNativeImage(std::uint32_t image);
        void DrawNative(std::uint32_t image, std::span<const NativeVertex> vertices, NativeClip clip);

        // Once the layer has done the work recorded so far, the GPU has reached time: it is
        // stored at timeAddress in title memory, where the library reads it, unless that is
        // 0.
        void Reach(bjit::guest::Address timeAddress, std::uint32_t time);
        // Returns once the GPU's time has passed time, or the layer has done all the work
        // recorded, which reaches every time set.
        void WaitFor(std::uint32_t time);
        // Returns once the layer has done the work recorded so far.
        void Finish();

        // The last time reached.
        std::uint32_t GetReached() const noexcept
        {
            return reached.load(std::memory_order_acquire);
        }

    private:
        struct ExecuteCommand
        {
            std::span<const std::uint32_t> Words;
        };

        struct RestartCommand
        {
        };

        struct SetSurfacesCommand
        {
            ColorSurface Color;
            ZetaSurface Zeta;
        };

        struct SetBackBufferCommand
        {
            bjit::guest::Address Address;
            render::Extent Size;
        };

        struct SetInterfaceCommand
        {
            bool Drawing;
        };

        struct RepeatFrameCommand
        {
        };

        struct DrawArraysCommand
        {
            Primitive Mode;
            std::uint32_t First;
            std::uint32_t Count;
        };

        struct DrawElementsCommand
        {
            Primitive Mode;
            std::span<const std::uint16_t> Elements;
        };

        struct DrawInlineCommand
        {
            Primitive Mode;
            std::span<const std::byte> Vertices;
        };

        // Red, green and blue, GammaEntries each.
        struct SetGammaRampCommand
        {
            std::span<const std::uint8_t> Ramps;
        };

        struct PresentCommand
        {
            ColorSurface Source;
        };

        struct CreateNativeImageCommand
        {
            std::uint32_t Image;
            render::Extent Size;
        };

        struct UpdateNativeImageCommand
        {
            std::uint32_t Image;
            std::span<const std::byte> Texels;
            std::uint32_t RowPitch;
        };

        struct DestroyNativeImageCommand
        {
            std::uint32_t Image;
        };

        struct DrawNativeCommand
        {
            std::uint32_t Image;
            std::span<const NativeVertex> Vertices;
            NativeClip Clip;
        };

        struct ReachCommand
        {
            bjit::guest::Address TimeAddress;
            std::uint32_t Time;
        };

        using Command = std::variant<ExecuteCommand, RestartCommand, SetSurfacesCommand, SetBackBufferCommand, SetInterfaceCommand, RepeatFrameCommand, DrawArraysCommand, DrawElementsCommand, DrawInlineCommand, SetGammaRampCommand, PresentCommand, CreateNativeImageCommand, UpdateNativeImageCommand, DestroyNativeImageCommand, DrawNativeCommand, ReachCommand>;

        // Recorded work handed to the layer's thread at once, kept with its storage for the
        // batches after it.
        struct Batch
        {
            std::vector<Command> Commands;
            support::ByteArena Bytes;
            std::uint32_t Presents = 0;
        };

        void Record(Command command);
        // Records a Kind made of arguments where the batch keeps it, so that a draw's
        // command is written once, not built and copied in.
        template <typename Kind, typename... Arguments>
        void Emplace(Arguments&&... arguments);
        // What follows recording a command: the batch goes to the layer's thread once full.
        void Recorded(bool present);
        std::span<const std::byte> Copy(std::span<const std::byte> bytes);
        void Submit();
        void Run();
        void Execute(const Command& command);
        void ExecuteWords(std::span<const std::uint32_t> words);

        GPU& gpu;
        bool threaded;

        // Recording, on the title's thread.
        std::unique_ptr<Batch> batch;

        // Handed between the threads.
        std::mutex mutex;
        std::condition_variable queueChanged;
        std::condition_variable progressed;
        std::deque<std::unique_ptr<Batch>> queue;
        std::vector<std::unique_ptr<Batch>> free;
        std::uint32_t queuedPresents = 0;
        bool busy = false;
        bool stopping = false;
        std::atomic<std::uint32_t> reached{ 0 };

        // On the layer's thread.
        // The start of a method the words so far ended inside.
        std::vector<std::uint32_t> incomplete;
        bool reportedUnsupported = false;
        std::thread thread;
    };
}
