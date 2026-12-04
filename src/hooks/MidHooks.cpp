#include "hooks/MidHooks.hpp"

#include "Log.hpp"

#include <libhat/scanner.hpp>
#include <libhat/signature.hpp>

#include <cstddef>

namespace blackout::hooks
{
    MidHooks::MidHooks(bjit::Recompiler& recompiler) :
        m_Recompiler(recompiler)
    {
    }

    MidHooks::~MidHooks()
    {
        std::scoped_lock lock(m_Mutex);
        m_Hooks.clear();
    }

    std::optional<bjit::Address> MidHooks::find(std::string_view section, std::string_view signature, std::int32_t offset) const
    {
        const auto parsed = hat::parse_signature(signature);
        if (!parsed.has_value())
        {
            logLine("hooks: the signature {} does not parse", signature);
            return std::nullopt;
        }
        const bjit::XBEImage* image = m_Recompiler.image();
        if (!image)
        {
            return std::nullopt;
        }
        for (std::size_t index = 0; index < image->sections().size(); index++)
        {
            const bjit::XBESection& candidate = image->sections()[index];
            if (candidate.Name != section || !m_Recompiler.isSectionLoaded(index))
            {
                continue;
            }
            const auto* begin = bjit::toPointer<const std::byte>(candidate.VirtualAddress);
            const auto* end = begin + candidate.VirtualSize;
            const auto first = hat::find_pattern(begin, end, parsed.value());
            if (!first.has_result())
            {
                break;
            }
            if (hat::find_pattern(first.get() + 1, end, parsed.value()).has_result())
            {
                logLine("hooks: the signature {} matches more than once in {}", signature, section);
                return std::nullopt;
            }
            return static_cast<bjit::Address>(bjit::toAddress(first.get()) + offset);
        }
        logLine("hooks: the signature {} does not match in {}", signature, section);
        return std::nullopt;
    }

    void MidHooks::hook(bjit::Address address, safetyhook::MidHookFn function)
    {
        m_Recompiler.watchInstruction(address, [this, function](bjit::Address watched, void* patchPoint)
        {
            auto created = safetyhook::MidHook::create(patchPoint, function);
            if (!created)
            {
                logLine("hooks: cannot hook the translation of {:#010x} (safetyhook error {})", watched, static_cast<int>(created.error().type));
                return;
            }
            std::scoped_lock lock(m_Mutex);
            m_Hooks.push_back(std::move(*created));
        });
    }
}
