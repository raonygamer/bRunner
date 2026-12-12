#pragma once

#include <bjit/guest/HostCall.hpp>

namespace runner::game
{
    // What calls of the runner's bindings of BLACK's libraries keep of the guest's state:
    // none of XMM0 to XMM7, the host's control words and EFLAGS, which saves a third of a
    // call. BLACK's own calls into them neither keep XMM registers across the call nor read
    // flags after it, though its link-time code generation lets other calls do both; and
    // none of the bindings reads them, nor needs the host's control words.
    inline constexpr bjit::guest::BindingTraits LibraryTraits{ .KeepXMM = false, .UseHostControl = false, .KeepFlags = false };
}
