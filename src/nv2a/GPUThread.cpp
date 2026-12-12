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
        // A batch goes to the layer's thread at each present and each time set, or sooner
        // once it holds this much.
        constexpr std::size_t BatchCommands = 512;
        constexpr std::size_t BatchBytes = 2 << 20;
        // Frames recorded but not yet done that recording may run ahead by.
        constexpr std::uint32_t FramesAhead = 1;

        // Whether time a has passed time b, on a clock that wraps.
        constexpr bool passed(std::uint32_t a, std::uint32_t b) noexcept
        {
            return static_cast<std::int32_t>(a - b) >= 0;
        }

        template <typename... Ts>
        struct Overloads : Ts...
        {
            using Ts::operator()...;
        };
    }

    GPUThread::GPUThread(GPU& gpu, bool threaded) :
        m_GPU(gpu),
        m_Threaded(threaded),
        m_Batch(std::make_unique<Batch>())
    {
        if (m_Threaded)
        {
            m_Thread = std::thread([this]
            {
                platform::nameThisThread("NV2A Thread");
                run();
            });
        }
    }

    GPUThread::~GPUThread()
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

    void GPUThread::execute(std::span<const std::uint32_t> words)
    {
        if (words.empty())
        {
            return;
        }
        const std::span<const std::byte> bytes = copy(std::as_bytes(words));
        emplace<Execute>(std::span(reinterpret_cast<const std::uint32_t*>(bytes.data()), words.size()));
    }

    void GPUThread::restart()
    {
        record(Restart{});
    }

    void GPUThread::setSurfaces(const ColorSurface& color, const ZetaSurface& zeta)
    {
        record(SetSurfaces{ color, zeta });
    }

    void GPUThread::setBackBuffer(bjit::guest::Address address, render::Extent size)
    {
        record(SetBackBuffer{ address, size });
    }

    void GPUThread::setInterface(bool drawing)
    {
        record(SetInterface{ drawing });
    }

    void GPUThread::repeatFrame()
    {
        record(RepeatFrame{});
    }

    void GPUThread::drawArrays(Primitive primitive, std::uint32_t first, std::uint32_t count)
    {
        emplace<DrawArrays>(primitive, first, count);
    }

    void GPUThread::drawElements(Primitive primitive, std::span<const std::uint16_t> elements)
    {
        const std::span<const std::byte> bytes = copy(std::as_bytes(elements));
        emplace<DrawElements>(primitive, std::span(reinterpret_cast<const std::uint16_t*>(bytes.data()), elements.size()));
    }

    void GPUThread::drawInline(Primitive primitive, std::span<const std::byte> vertices)
    {
        emplace<DrawInline>(primitive, copy(vertices));
    }

    void GPUThread::setGammaRamp(std::span<const std::uint8_t, GPU::GammaEntries> red, std::span<const std::uint8_t, GPU::GammaEntries> green, std::span<const std::uint8_t, GPU::GammaEntries> blue)
    {
        std::array<std::uint8_t, GPU::GammaEntries * 3> ramps;
        std::memcpy(ramps.data(), red.data(), GPU::GammaEntries);
        std::memcpy(ramps.data() + GPU::GammaEntries, green.data(), GPU::GammaEntries);
        std::memcpy(ramps.data() + 2 * GPU::GammaEntries, blue.data(), GPU::GammaEntries);
        const std::span<const std::byte> bytes = copy(std::as_bytes(std::span(ramps)));
        record(SetGammaRamp{ { reinterpret_cast<const std::uint8_t*>(bytes.data()), ramps.size() } });
    }

    void GPUThread::createNativeImage(std::uint32_t image, render::Extent size)
    {
        record(CreateNativeImage{ image, size });
    }

    void GPUThread::updateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        record(UpdateNativeImage{ image, copy(texels), rowPitch });
    }

    void GPUThread::destroyNativeImage(std::uint32_t image)
    {
        record(DestroyNativeImage{ image });
    }

    void GPUThread::drawNative(std::uint32_t image, std::span<const NativeVertex> vertices, NativeClip clip)
    {
        const std::span<const std::byte> bytes = copy(std::as_bytes(vertices));
        record(DrawNative{ image, { reinterpret_cast<const NativeVertex*>(bytes.data()), vertices.size() }, clip });
    }

    void GPUThread::present(const ColorSurface& source)
    {
        record(Present{ source });
        if (m_Threaded)
        {
            submit();
            std::unique_lock lock(m_Mutex);
            m_Progressed.wait(lock, [this]
            {
                return m_QueuedPresents <= FramesAhead;
            });
        }
    }

    void GPUThread::reach(bjit::guest::Address timeAddress, std::uint32_t time)
    {
        emplace<Reach>(timeAddress, time);
        // The title may wait on the time without asking the layer to finish.
        if (m_Threaded)
        {
            submit();
        }
    }

    void GPUThread::waitFor(std::uint32_t time)
    {
        if (!m_Threaded)
        {
            return;
        }
        submit();
        std::unique_lock lock(m_Mutex);
        m_Progressed.wait(lock, [&]
        {
            return passed(m_Reached.load(std::memory_order_acquire), time) || (m_Queue.empty() && !m_Busy);
        });
    }

    void GPUThread::finish()
    {
        if (!m_Threaded)
        {
            return;
        }
        submit();
        std::unique_lock lock(m_Mutex);
        m_Progressed.wait(lock, [this]
        {
            return m_Queue.empty() && !m_Busy;
        });
    }

    void GPUThread::record(Command command)
    {
        if (!m_Threaded)
        {
            execute(command);
            return;
        }
        const bool present = std::holds_alternative<Present>(command);
        m_Batch->Commands.push_back(std::move(command));
        recorded(present);
    }

    template <typename Kind, typename... Arguments>
    void GPUThread::emplace(Arguments&&... arguments)
    {
        if (!m_Threaded)
        {
            execute(Command(std::in_place_type<Kind>, std::forward<Arguments>(arguments)...));
            return;
        }
        m_Batch->Commands.emplace_back(std::in_place_type<Kind>, std::forward<Arguments>(arguments)...);
        recorded(std::is_same_v<Kind, Present>);
    }

    void GPUThread::recorded(bool present)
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

    std::span<const std::byte> GPUThread::copy(std::span<const std::byte> bytes)
    {
        // Unthreaded, the layer reads the bytes before the call returns.
        return m_Threaded ? m_Batch->Bytes.copy(bytes) : bytes;
    }

    void GPUThread::submit()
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
        m_QueueChanged.notify_one();
        m_Batch = next ? std::move(next) : std::make_unique<Batch>();
    }

    void GPUThread::run()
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
            for (const Command& command : batch->Commands)
            {
                execute(command);
            }
            batch->Commands.clear();
            batch->Bytes.reset();
            batch->Presents = 0;
            lock.lock();
            m_QueuedPresents -= presents;
            m_Free.push_back(std::move(batch));
            m_Busy = false;
            m_Progressed.notify_all();
        }
    }

    void GPUThread::execute(const Command& command)
    {
        std::visit(Overloads{
                       [&](const Execute& c)
        {
            executeWords(c.Words);
        },
                       [&](const Restart&)
        {
            if (!m_Incomplete.empty())
            {
                logLine("d3d: incomplete method dropped, {} bytes", m_Incomplete.size() * 4);
                m_Incomplete.clear();
            }
        },
                       [&](const SetSurfaces& c)
        {
            m_GPU.setSurfaces(c.Color, c.Zeta);
        },
                       [&](const SetBackBuffer& c)
        {
            m_GPU.setBackBuffer(c.Address, c.Size);
        },
                       [&](const SetInterface& c)
        {
            m_GPU.setInterface(c.Drawing);
        },
                       [&](const RepeatFrame&)
        {
            m_GPU.repeatFrame();
        },
                       [&](const DrawArrays& c)
        {
            m_GPU.drawArrays(c.Mode, c.First, c.Count);
        },
                       [&](const DrawElements& c)
        {
            m_GPU.drawElements(c.Mode, c.Elements);
        },
                       [&](const DrawInline& c)
        {
            m_GPU.drawInline(c.Mode, c.Vertices);
        },
                       [&](const SetGammaRamp& c)
        {
            m_GPU.setGammaRamp(c.Ramps.first<GPU::GammaEntries>(), c.Ramps.subspan<GPU::GammaEntries, GPU::GammaEntries>(), c.Ramps.subspan<2 * GPU::GammaEntries, GPU::GammaEntries>());
        },
                       [&](const Present& c)
        {
            m_GPU.present(c.Source);
        },
                       [&](const CreateNativeImage& c)
        {
            m_GPU.createNativeImage(c.Image, c.Size);
        },
                       [&](const UpdateNativeImage& c)
        {
            m_GPU.updateNativeImage(c.Image, c.Texels, c.RowPitch);
        },
                       [&](const DestroyNativeImage& c)
        {
            m_GPU.destroyNativeImage(c.Image);
        },
                       [&](const DrawNative& c)
        {
            m_GPU.drawNative(c.Image, c.Vertices, c.Clip);
        },
                       [&](const Reach& c)
        {
            if (c.TimeAddress)
            {
                std::atomic_ref(*bjit::guest::ToPointer<std::uint32_t>(c.TimeAddress)).store(c.Time, std::memory_order_release);
                bjit::guest::WriteMarks::Note(c.TimeAddress, sizeof(std::uint32_t));
            }
            m_Reached.store(c.Time, std::memory_order_release);
            if (m_Threaded)
            {
                // Under the lock, so that a waiter between its check and its
                // wait sees it.
                std::scoped_lock lock(m_Mutex);
                m_Progressed.notify_all();
            }
        },
                   },
                   command);
    }

    void GPUThread::executeWords(std::span<const std::uint32_t> words)
    {
        std::span<const std::uint32_t> pending = words;
        if (!m_Incomplete.empty())
        {
            m_Incomplete.insert(m_Incomplete.end(), words.begin(), words.end());
            pending = m_Incomplete;
        }
        const DecodeResult result = m_GPU.execute(pending);
        if (result.Unsupported)
        {
            if (!m_ReportedUnsupported)
            {
                logLine("d3d: push buffer jump or call {:#010x} skipped", pending[result.Consumed]);
                m_ReportedUnsupported = true;
            }
            m_Incomplete.clear();
            return;
        }
        if (pending.data() == m_Incomplete.data())
        {
            m_Incomplete.erase(m_Incomplete.begin(), m_Incomplete.begin() + static_cast<std::ptrdiff_t>(result.Consumed));
        }
        else
        {
            m_Incomplete.assign(pending.begin() + static_cast<std::ptrdiff_t>(result.Consumed), pending.end());
        }
    }
}
