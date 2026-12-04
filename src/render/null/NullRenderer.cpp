#include "render/null/NullRenderer.hpp"

namespace blackout::render
{
    NullRenderer::NullRenderer()
    {
        m_Capabilities.Backend = BackendKind::Null;
        m_Capabilities.DeviceName = "none";
        m_Capabilities.MaxTargetSize = 16384;
    }
}
