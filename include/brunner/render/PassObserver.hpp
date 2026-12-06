#pragma once

#include <brunner/render/RenderTypes.hpp>

#include <cstdint>

namespace brunner::render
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
        // The width over the height the image is shown at, as the console's display has
        // it: 16:9 for a 640x480 image on a widescreen TV. Zero for its pixels' own.
        float Aspect = 0.f;
        // Whether it waits for the display's vertical blank to be shown.
        bool VerticalSync = true;
        // Whether Source is encoded as HDR10, in RGB10A2, to be shown as such; set once
        // observers have seen the frame, which they see as the title drew it.
        bool HDR10 = false;
        // Whether the image is shown: otherwise the display keeps the one shown before, and
        // the frame ends without it.
        bool Shown = true;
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
