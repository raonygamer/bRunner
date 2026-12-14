#include <runner/nv2a/GPUThread.hpp>

#include "Log.hpp"
#include <array>
#include <cstring>
#include <runner/platform/ThreadName.hpp>
#include <type_traits>
#include <utility>

namespace runner::nv2a
{
    namespace
    {
        /// Command count that submits a batch before the next present or time update.
        constexpr std::size_t BatchCommands = 512;
        /// Copied byte threshold for submitting a partially recorded batch.
        constexpr std::size_t BatchBytes = 2 << 20;
        /// Maximum number of outstanding presents allowed when the recorder continues.
        constexpr std::uint32_t FramesAhead = 1;

        /// Tests whether a wrapping title clock has reached a requested value.
        ///
        /// @param a Observed timestamp.
        /// @param b Requested timestamp.
        /// @return True at or after the target when the times differ by less than half the clock period.
        constexpr bool Passed(std::uint32_t a, std::uint32_t b) noexcept
        {
            return static_cast<std::int32_t>(a - b) >= 0;
        }

        /// Combines command handlers into a single visitor for the queued command variant.
        ///
        /// @tparam Ts Callable types supplying the individual overloads.
        template <typename... Ts>
        struct Overloads : Ts...
        {
            using Ts::operator()...;
        };
    }

    GPUThread::GPUThread(GPU& emulatedGPU, bool separateThread) :
        gpu(emulatedGPU),
        threaded(separateThread),
        batch(std::make_unique<Batch>())
    {
        if (threaded)
        {
            thread = std::thread([this]
            {
                platform::NameThisThread("NV2A Thread");
                Run();
            });
        }
    }

    GPUThread::~GPUThread()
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

    void GPUThread::Execute(std::span<const std::uint32_t> words)
    {
        if (words.empty())
        {
            return;
        }
        const std::span<const std::byte> bytes = Copy(std::as_bytes(words));
        Emplace<ExecuteCommand>(std::span(reinterpret_cast<const std::uint32_t*>(bytes.data()), words.size()));
    }

    void GPUThread::Restart()
    {
        Record(RestartCommand{});
    }

    void GPUThread::SetSurfaces(const ColorSurface& color, const ZetaSurface& zeta)
    {
        Record(SetSurfacesCommand{ color, zeta });
    }

    void GPUThread::SetBackBuffer(bjit::guest::Address address, render::Extent size)
    {
        Record(SetBackBufferCommand{ address, size });
    }

    void GPUThread::MarkPass(render::PassObserver& observer, std::span<const std::byte> data)
    {
        Record(MarkPassCommand{ &observer, Copy(data) });
    }

    void GPUThread::SetInterface(bool drawing)
    {
        Record(SetInterfaceCommand{ drawing });
    }

    void GPUThread::RepeatFrame()
    {
        Record(RepeatFrameCommand{});
    }

    void GPUThread::DrawArrays(Primitive primitive, std::uint32_t first, std::uint32_t count)
    {
        Emplace<DrawArraysCommand>(primitive, first, count);
    }

    void GPUThread::DrawElements(Primitive primitive, std::span<const std::uint16_t> elements)
    {
        const std::span<const std::byte> bytes = Copy(std::as_bytes(elements));
        Emplace<DrawElementsCommand>(primitive, std::span(reinterpret_cast<const std::uint16_t*>(bytes.data()), elements.size()));
    }

    void GPUThread::DrawInline(Primitive primitive, std::span<const std::byte> vertices)
    {
        Emplace<DrawInlineCommand>(primitive, Copy(vertices));
    }

    void GPUThread::SetGammaRamp(std::span<const std::uint8_t, GPU::GammaEntries> red, std::span<const std::uint8_t, GPU::GammaEntries> green, std::span<const std::uint8_t, GPU::GammaEntries> blue)
    {
        std::array<std::uint8_t, GPU::GammaEntries * 3> ramps;
        std::memcpy(ramps.data(), red.data(), GPU::GammaEntries);
        std::memcpy(ramps.data() + GPU::GammaEntries, green.data(), GPU::GammaEntries);
        std::memcpy(ramps.data() + 2 * GPU::GammaEntries, blue.data(), GPU::GammaEntries);
        const std::span<const std::byte> bytes = Copy(std::as_bytes(std::span(ramps)));
        Record(SetGammaRampCommand{ { reinterpret_cast<const std::uint8_t*>(bytes.data()), ramps.size() } });
    }

    void GPUThread::CreateNativeImage(std::uint32_t image, render::Extent size)
    {
        Record(CreateNativeImageCommand{ image, size });
    }

    void GPUThread::UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        Record(UpdateNativeImageCommand{ image, Copy(texels), rowPitch });
    }

    void GPUThread::DestroyNativeImage(std::uint32_t image)
    {
        Record(DestroyNativeImageCommand{ image });
    }

    void GPUThread::DrawNative(std::uint32_t image, std::span<const NativeVertex> vertices, NativeClip clip, NativeDepth depthMode)
    {
        const std::span<const std::byte> bytes = Copy(std::as_bytes(vertices));
        Record(DrawNativeCommand{ image, { reinterpret_cast<const NativeVertex*>(bytes.data()), vertices.size() }, depthMode, clip });
    }

    void GPUThread::Present(const ColorSurface& source)
    {
        Record(PresentCommand{ source });
        if (threaded)
        {
            Submit();
            std::unique_lock lock(mutex);
            progressed.wait(lock, [this]
            {
                return queuedPresents <= FramesAhead;
            });
        }
    }

    void GPUThread::Reach(bjit::guest::Address timeAddress, std::uint32_t time)
    {
        Emplace<ReachCommand>(timeAddress, time);
        // The title may wait on the time without asking the layer to finish.
        if (threaded)
        {
            Submit();
        }
    }

    void GPUThread::WaitFor(std::uint32_t time)
    {
        if (!threaded)
        {
            return;
        }
        Submit();
        std::unique_lock lock(mutex);
        progressed.wait(lock, [&]
        {
            return Passed(reached.load(std::memory_order_acquire), time) || (queue.empty() && !busy);
        });
    }

    void GPUThread::Finish()
    {
        if (!threaded)
        {
            return;
        }
        Submit();
        std::unique_lock lock(mutex);
        progressed.wait(lock, [this]
        {
            return queue.empty() && !busy;
        });
    }

    void GPUThread::Record(Command command)
    {
        if (!threaded)
        {
            Execute(command);
            return;
        }
        const bool present = std::holds_alternative<PresentCommand>(command);
        batch->Commands.push_back(std::move(command));
        Recorded(present);
    }

    template <typename Kind, typename... Arguments>
    void GPUThread::Emplace(Arguments&&... arguments)
    {
        if (!threaded)
        {
            Execute(Command(std::in_place_type<Kind>, std::forward<Arguments>(arguments)...));
            return;
        }
        batch->Commands.emplace_back(std::in_place_type<Kind>, std::forward<Arguments>(arguments)...);
        Recorded(std::is_same_v<Kind, PresentCommand>);
    }

    void GPUThread::Recorded(bool present)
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

    std::span<const std::byte> GPUThread::Copy(std::span<const std::byte> bytes)
    {
        // Unthreaded, the layer reads the bytes before the call returns.
        return threaded ? batch->Bytes.Copy(bytes) : bytes;
    }

    void GPUThread::Submit()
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
        queueChanged.notify_one();
        batch = next ? std::move(next) : std::make_unique<Batch>();
    }

    void GPUThread::Run()
    {
        std::unique_lock lock(mutex);
        while (true)
        {
            queueChanged.wait(lock, [this]
            {
                return stopping || !queue.empty();
            });
            if (queue.empty())
            {
                return;
            }
            std::unique_ptr<Batch> dequeued = std::move(queue.front());
            queue.pop_front();
            busy = true;
            const std::uint32_t presents = dequeued->Presents;
            lock.unlock();
            for (const Command& command : dequeued->Commands)
            {
                Execute(command);
            }
            dequeued->Commands.clear();
            dequeued->Bytes.Reset();
            dequeued->Presents = 0;
            lock.lock();
            queuedPresents -= presents;
            free.push_back(std::move(dequeued));
            busy = false;
            progressed.notify_all();
        }
    }

    void GPUThread::Execute(const Command& command)
    {
        std::visit(Overloads{
                       [&](const ExecuteCommand& c)
        {
            ExecuteWords(c.Words);
        },
                       [&](const RestartCommand&)
        {
            if (!incomplete.empty())
            {
                LogLine("d3d: incomplete method dropped, {} bytes", incomplete.size() * 4);
                incomplete.clear();
            }
        },
                       [&](const SetSurfacesCommand& c)
        {
            gpu.SetSurfaces(c.Color, c.Zeta);
        },
                       [&](const SetBackBufferCommand& c)
        {
            gpu.SetBackBuffer(c.Address, c.Size);
        },
                       [&](const SetInterfaceCommand& c)
        {
            gpu.SetInterface(c.Drawing);
        },
                       [&](const MarkPassCommand& c)
        {
            gpu.GetRenderer().MarkPass(*c.Observer, c.Data);
        },
                       [&](const RepeatFrameCommand&)
        {
            gpu.RepeatFrame();
        },
                       [&](const DrawArraysCommand& c)
        {
            gpu.DrawArrays(c.Mode, c.First, c.Count);
        },
                       [&](const DrawElementsCommand& c)
        {
            gpu.DrawElements(c.Mode, c.Elements);
        },
                       [&](const DrawInlineCommand& c)
        {
            gpu.DrawInline(c.Mode, c.Vertices);
        },
                       [&](const SetGammaRampCommand& c)
        {
            gpu.SetGammaRamp(c.Ramps.first<GPU::GammaEntries>(), c.Ramps.subspan<GPU::GammaEntries, GPU::GammaEntries>(), c.Ramps.subspan<2 * GPU::GammaEntries, GPU::GammaEntries>());
        },
                       [&](const PresentCommand& c)
        {
            gpu.Present(c.Source);
        },
                       [&](const CreateNativeImageCommand& c)
        {
            gpu.CreateNativeImage(c.Image, c.Size);
        },
                       [&](const UpdateNativeImageCommand& c)
        {
            gpu.UpdateNativeImage(c.Image, c.Texels, c.RowPitch);
        },
                       [&](const DestroyNativeImageCommand& c)
        {
            gpu.DestroyNativeImage(c.Image);
        },
                       [&](const DrawNativeCommand& c)
        {
            gpu.DrawNative(c.Image, c.Vertices, c.Clip, c.DepthMode);
        },
                       [&](const ReachCommand& c)
        {
            if (c.TimeAddress)
            {
                std::atomic_ref(*bjit::guest::ToPointer<std::uint32_t>(c.TimeAddress)).store(c.Time, std::memory_order_release);
                bjit::guest::WriteMarks::Note(c.TimeAddress, sizeof(std::uint32_t));
            }
            reached.store(c.Time, std::memory_order_release);
            if (threaded)
            {
                // Under the lock, so that a waiter between its check and its
                // wait sees it.
                std::scoped_lock lock(mutex);
                progressed.notify_all();
            }
        },
                   },
                   command);
    }

    void GPUThread::ExecuteWords(std::span<const std::uint32_t> words)
    {
        std::span<const std::uint32_t> pending = words;
        if (!incomplete.empty())
        {
            incomplete.insert(incomplete.end(), words.begin(), words.end());
            pending = incomplete;
        }
        const DecodeResult result = gpu.Execute(pending);
        if (result.Unsupported)
        {
            if (!reportedUnsupported)
            {
                LogLine("d3d: push buffer jump or call {:#010x} skipped", pending[result.Consumed]);
                reportedUnsupported = true;
            }
            incomplete.clear();
            return;
        }
        if (pending.data() == incomplete.data())
        {
            incomplete.erase(incomplete.begin(), incomplete.begin() + static_cast<std::ptrdiff_t>(result.Consumed));
        }
        else
        {
            incomplete.assign(pending.begin() + static_cast<std::ptrdiff_t>(result.Consumed), pending.end());
        }
    }
}
