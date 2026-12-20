#pragma once

#include <runner/render/DrawTypes.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace runner::render
{
    class Backend;

    /// Identity shared by all passes and callbacks for one recorded frame.
    struct FrameInfo
    {
        std::uint64_t Index = 0; ///< Zero-based frame number incremented once per present.
    };

    /// Per-frame raster sampling requested by a scene filter.
    struct SceneSample
    {
        std::uint32_t Height = 0; ///< Override of the requested pixel height, or zero to follow the display settings.
        float X = 0.f;            ///< Horizontal sample shift in scene pixels.
        float Y = 0.f;            ///< Vertical sample shift in scene pixels.
        float LevelBias = 0.f;    ///< Additional mip bias for material textures.
        bool Resolve = false;     ///< Request a separate foreground even at native resolution.

        /// Computes the raster size before any scene filter runs.
        ///
        /// @param native Original back buffer in title pixels.
        /// @param height Requested height including any sampling override, zero for original dimensions.
        /// @param output Fitted picture in display pixels, or empty when unknown.
        /// @return Square-pixel raster at the picture aspect, preserving the title aspect without a display.
        static constexpr Extent RasterSize(Extent native, std::uint32_t height, Extent output) noexcept
        {
            if (!height || !native.Width || !native.Height)
                return native;
            const auto picture = output.Width && output.Height ? output : native;
            const auto width = (std::uint64_t{ height } * picture.Width + picture.Height / 2) / picture.Height;
            return { static_cast<std::uint32_t>(width ? width : 1), height };
        }
    };

    /// Draws and clears sharing targets until they are rebound, read or presented.
    struct PassInfo
    {
        std::uint64_t Frame = 0; ///< Zero-based index of the enclosing frame.
        std::uint32_t Index = 0; ///< Zero-based pass number within the frame.
        TargetHandle Color;      ///< Colour attachment, zero if absent.
        TargetHandle Depth;      ///< Depth or depth-stencil attachment, zero if absent.
        /// Second colour attachment for material channels, zero if absent. See Renderer::SetMaterialTarget().
        TargetHandle Material;
        Extent Size;             ///< Drawable area of the pass in target pixels.
        bool BackBuffer = false; ///< Whether this pass writes the target the title presents.
        SceneSample Sample = {}; ///< Sampling of depth-tested world draws. Empty for other targets.
    };

    /// The rendered world at its own resolution immediately before foreground drawing.
    struct SceneInfo
    {
        std::uint64_t Frame = 0; ///< Frame that owns this source.
        TargetHandle Source;     ///< Resolved colour available for filtering.
        Extent Size;             ///< Scene extent in pixels before the interface is composited.
        SceneSample Sample;      ///< Sample used to draw the source.
    };

    /// Source image and display choices at the end of a frame.
    struct PresentInfo
    {
        std::uint64_t Frame = 0; ///< Index of the frame being presented.
        TargetHandle Source;     ///< Target to show, including any colour filter applied before observation.
        Extent Size;             ///< Dimensions of the source image in pixels.
        /// Display width divided by height, zero for the ratio of the source dimensions. A 640 by 480 image can
        /// display at 16:9 on a widescreen TV.
        float Aspect = 0.f;
        bool VerticalSync = true; ///< Whether to wait for vertical blank when displaying this frame.
        /// Whether Source contains RGB10A2 encoded for HDR10. The encoder sets this after observers run.
        bool HDR10 = false;
        bool Shown = true; ///< Whether to display the image or end the frame with the previous one still visible.
        /// Storage of Source. The colour filter leaves BGRA8, dithered from deeper surfaces, unless HDR10 encodes them.
        Format SourceFormat = Format::BGRA8;
        /// Per-channel lookup already applied to Source before the output matrix, empty for identity.
        TextureHandle GammaRamp{};
        /// Applied RGB rows with dither amplitude in the first row's fourth component. Borrowed for this
        /// callback only. Null when the output filter did not run.
        const std::array<float, 12>* ColourRows = nullptr;
    };

    /// Receives ordered frame and pass callbacks for work such as scene capture or upscaling.
    ///
    /// @note Runs on the backend playback thread. Each callback borrows the backend and event data for the
    ///       duration of the call. Keep the observer alive until Renderer::RemoveObserver() returns.
    class PassObserver
    {
    public:
        /// Runs after the backend opens the indicated frame, even for a frame without passes.
        virtual void FrameBegin(Backend&, const FrameInfo&)
        {
        }

        /// Receives the upcoming pass and its targets before the backend begins drawing into them.
        virtual void PassBegin(Backend&, const PassInfo&)
        {
        }

        /// Receives the completed pass after the backend ends it, so its targets can be read.
        virtual void PassEnd(Backend&, const PassInfo&)
        {
        }

        /// Receives the completed attachments and the marker bytes sent specifically to this observer.
        /// Runs after PassEnd, between passes. Markers sent with no draws in between share one pass. The data expires
        /// on return.
        virtual void MarkedPass(Backend&, const PassInfo&, std::span<const std::byte>)
        {
        }

        /// Receives the scene once before the first overlay when a frame has a separate foreground.
        /// No render pass is open. Finish any passes started here before returning.
        virtual void BeforeInterface(Backend&, const SceneInfo&)
        {
        }

        /// Offers a separate scene-to-foreground transfer to observers after BeforeInterface.
        /// @return True after filling the destination to replace the ordinary stretch for this pass.
        virtual bool ResolveScene(Backend&, const SceneInfo&, const PassInfo&)
        {
            return false;
        }

        /// Receives the frame after colour filtering and before HDR encoding and backend presentation.
        virtual void Present(Backend&, const PresentInfo&)
        {
        }

        /// Runs after the backend processes the present and before its frame counter advances.
        virtual void FrameEnd(Backend&, const FrameInfo&)
        {
        }

    protected:
        /// Leaves destruction to the owner that registered the observer.
        ~PassObserver() = default;
    };
}
