#pragma once

#include <brunner/Export.hpp>

namespace brunner
{
    // Runs bRunner as its command line asks, and returns the process's exit status: the
    // executable's entry, which bRunner's library holds with the rest of it.
    BRUNNER_API int run(int argc, char** argv);
}
