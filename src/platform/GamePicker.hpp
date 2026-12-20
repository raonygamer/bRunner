#pragma once

#include <filesystem>

namespace runner::platform
{
    /// Resolve a missing default game using the last selection or the desktop chooser.
    /// @param game Default path, replaced with a validated image on selection.
    /// @return False when selection was cancelled or unavailable.
    bool PickGame(std::filesystem::path& game);
}
