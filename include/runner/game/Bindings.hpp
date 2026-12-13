#pragma once

#include <bjit/guest/HostCall.hpp>

/// Release identification and bindings specific to the title.
namespace runner::game
{
    /// State preserved at calls to the runner's XDK replacements.
    ///
    /// @note BLACK's callers do not keep XMM values across these calls or consume the returned flags. The
    ///       bindings neither read them nor need host control words. Link-time optimized calls elsewhere in the
    ///       title can have different requirements.
    inline constexpr bjit::guest::BindingTraits LibraryTraits{ .KeepXMM = false, .UseHostControl = false, .KeepFlags = false };
}
