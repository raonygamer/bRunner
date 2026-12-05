#include "render/null/NullRenderer.hpp"

namespace brunner::render
{
    NullRenderer::NullRenderer()
    {
        m_Capabilities.Backend = BackendKind::Null;
        m_Capabilities.DeviceName = "none";
        m_Capabilities.MaxTargetSize = 16384;
    }
}
