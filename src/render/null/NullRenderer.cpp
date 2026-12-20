#include "render/null/NullRenderer.hpp"

namespace runner::render
{
    NullRenderer::NullRenderer(Format titleColor)
    {
        capabilities.TitleColor = titleColor;
        capabilities.Backend = BackendKind::Null;
        capabilities.DeviceName = "none";
        capabilities.MaxTargetSize = 16384;
    }
}
