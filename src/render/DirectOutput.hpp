#pragma once

#include <runner/render/Renderer.hpp>

namespace runner::render
{
    /// Handles reserved before recording starts. Only the playback thread changes their contents.
    struct Renderer::DirectOutput
    {
        ShaderHandle Vertex;                      ///< Native vertex stage.
        ShaderHandle Fragment;                    ///< Native image and tint stage.
        TargetHandle Target;                      ///< Independent output, kept away from the title's attachments.
        TextureHandle Texture;                    ///< Current immutable atlas.
        Extent Size;                              ///< Current target dimensions, zero before allocation.
        Extent TextureSize;                       ///< Last allocation, retained across changes of producer.
        std::shared_ptr<const DirectImage> Image; ///< Last uploaded atlas.
        float Aspect = 0.f;                       ///< Display aspect of the completed colour pass, before HDR encoding.
        bool Visible = false;                     ///< Substitute this picture at subsequent title presentations.
    };
}
