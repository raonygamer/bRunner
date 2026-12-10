#pragma once

#include <runner/Export.hpp>

#include <runner/nv2a/GPU.hpp>
#include <runner/support/ByteArena.hpp>

#include <bjit/Memory.hpp>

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
        GPUThread(GPU& gpu, bool threaded);
        // Waits for the work recorded so far.
        ~GPUThread();
        GPUThread(const GPUThread&) = delete;
        GPUThread& operator=(const GPUThread&) = delete;

        // Whether the layer works on a thread of its own, or on the caller's.
        bool threaded() const noexcept
        {
            return m_Threaded;
        }

        // Methods the title's library wrote, which may end in the middle of one: the rest of
        // it is taken from the next words.
        void execute(std::span<const std::uint32_t> words);
        // The library starts writing methods again from the push buffer's start; a method
        // still incomplete is dropped.
        void restart();
        void setSurfaces(const ColorSurface& color, const ZetaSurface& zeta);
        void setBackBuffer(bjit::Address address, render::Extent size);
        void setInterface(bool drawing);
        void repeatFrame();
        void drawArrays(Primitive primitive, std::uint32_t first, std::uint32_t count);
        void drawElements(Primitive primitive, std::span<const std::uint16_t> elements);
        void drawInline(Primitive primitive, std::span<const std::byte> vertices);
        void setGammaRamp(std::span<const std::uint8_t, GPU::GammaEntries> red, std::span<const std::uint8_t, GPU::GammaEntries> green, std::span<const std::uint8_t, GPU::GammaEntries> blue);
        void present(const ColorSurface& source);
        // Native drawing; see GPU. The texels and vertices are copied as they are recorded.
        void createNativeImage(std::uint32_t image, render::Extent size);
        void updateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch);
        void destroyNativeImage(std::uint32_t image);
        void drawNative(std::uint32_t image, std::span<const NativeVertex> vertices, NativeClip clip);

        // Once the layer has done the work recorded so far, the GPU has reached time: it is
        // stored at timeAddress in title memory, where the library reads it, unless that is
        // 0.
        void reach(bjit::Address timeAddress, std::uint32_t time);
        // Returns once the GPU's time has passed time, or the layer has done all the work
        // recorded, which reaches every time set.
        void waitFor(std::uint32_t time);
        // Returns once the layer has done the work recorded so far.
        void finish();

        // The last time reached.
        std::uint32_t reached() const noexcept
        {
            return m_Reached.load(std::memory_order_acquire);
        }

    private:
        struct Execute
        {
            std::span<const std::uint32_t> Words;
        };

        struct Restart
        {
        };

        struct SetSurfaces
        {
            ColorSurface Color;
            ZetaSurface Zeta;
        };

        struct SetBackBuffer
        {
            bjit::Address Address;
            render::Extent Size;
        };

        struct SetInterface
        {
            bool Drawing;
        };

        struct RepeatFrame
        {
        };

        struct DrawArrays
        {
            Primitive Mode;
            std::uint32_t First;
            std::uint32_t Count;
        };

        struct DrawElements
        {
            Primitive Mode;
            std::span<const std::uint16_t> Elements;
        };

        struct DrawInline
        {
            Primitive Mode;
            std::span<const std::byte> Vertices;
        };

        // Red, green and blue, GammaEntries each.
        struct SetGammaRamp
        {
            std::span<const std::uint8_t> Ramps;
        };

        struct Present
        {
            ColorSurface Source;
        };

        struct CreateNativeImage
        {
            std::uint32_t Image;
            render::Extent Size;
        };

        struct UpdateNativeImage
        {
            std::uint32_t Image;
            std::span<const std::byte> Texels;
            std::uint32_t RowPitch;
        };

        struct DestroyNativeImage
        {
            std::uint32_t Image;
        };

        struct DrawNative
        {
            std::uint32_t Image;
            std::span<const NativeVertex> Vertices;
            NativeClip Clip;
        };

        struct Reach
        {
            bjit::Address TimeAddress;
            std::uint32_t Time;
        };

        using Command = std::variant<Execute, Restart, SetSurfaces, SetBackBuffer, SetInterface, RepeatFrame, DrawArrays, DrawElements, DrawInline, SetGammaRamp, Present, CreateNativeImage, UpdateNativeImage, DestroyNativeImage, DrawNative, Reach>;

        // Recorded work handed to the layer's thread at once, kept with its storage for the
        // batches after it.
        struct Batch
        {
            std::vector<Command> Commands;
            support::ByteArena Bytes;
            std::uint32_t Presents = 0;
        };

        void record(Command command);
        // Records a Kind made of arguments where the batch keeps it, so that a draw's
        // command is written once, not built and copied in.
        template <typename Kind, typename... Arguments>
        void emplace(Arguments&&... arguments);
        // What follows recording a command: the batch goes to the layer's thread once full.
        void recorded(bool present);
        std::span<const std::byte> copy(std::span<const std::byte> bytes);
        void submit();
        void run();
        void execute(const Command& command);
        void executeWords(std::span<const std::uint32_t> words);

        GPU& m_GPU;
        bool m_Threaded;

        // Recording, on the title's thread.
        std::unique_ptr<Batch> m_Batch;

        // Handed between the threads.
        std::mutex m_Mutex;
        std::condition_variable m_QueueChanged;
        std::condition_variable m_Progressed;
        std::deque<std::unique_ptr<Batch>> m_Queue;
        std::vector<std::unique_ptr<Batch>> m_Free;
        std::uint32_t m_QueuedPresents = 0;
        bool m_Busy = false;
        bool m_Stopping = false;
        std::atomic<std::uint32_t> m_Reached{ 0 };

        // On the layer's thread.
        // The start of a method the words so far ended inside.
        std::vector<std::uint32_t> m_Incomplete;
        bool m_ReportedUnsupported = false;
        std::thread m_Thread;
    };
}
