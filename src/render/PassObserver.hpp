#pragma once

#include "render/RenderTypes.hpp"

#include <cstdint>

namespace blackout::render
{
    class Backend;

    struct FrameInfo
    {
        // Counts frames from zero, one per present.
        std::uint64_t Index = 0;
    };

    // A pass: the draws and clears into one set of targets, between the title binding them
    // and binding others, presenting, or reading them.
    struct PassInfo
    {
        std::uint64_t Frame = 0;
        // Counts the frame's passes from zero.
        std::uint32_t Index = 0;
        TargetHandle Color;
        TargetHandle Depth;
        Extent Size;
        // Whether the pass draws into the target the title presents from.
        bool BackBuffer = false;
    };

    struct PresentInfo
    {
        std::uint64_t Frame = 0;
        TargetHandle Source;
        Extent Size;
    };

    // Sees the borders of frames and passes as the backend records them, for work that
    // belongs between them, such as upscaling before present or capturing a scene pass.
    // Called on the render thread, in order: passBegin before the pass's first command,
    // passEnd after its last, and present before the frame's image is shown.
    class PassObserver
    {
    public:
        virtual void frameBegin(Backend&, const FrameInfo&)
        {
        }

        virtual void passBegin(Backend&, const PassInfo&)
        {
        }

        virtual void passEnd(Backend&, const PassInfo&)
        {
        }

        virtual void present(Backend&, const PresentInfo&)
        {
        }

        virtual void frameEnd(Backend&, const FrameInfo&)
        {
        }

    protected:
        ~PassObserver() = default;
    };
}
