#pragma once

#include <runner/Export.hpp>

#include <runner/nv2a/IndexBounds.hpp>
#include <runner/nv2a/Kelvin.hpp>
#include <runner/nv2a/MemoryWatch.hpp>
#include <runner/nv2a/MethodDecoder.hpp>
#include <runner/nv2a/NativeDraw.hpp>
#include <runner/nv2a/PrimitiveAssembly.hpp>
#include <runner/nv2a/ShaderCache.hpp>
#include <runner/nv2a/Surface.hpp>
#include <runner/nv2a/TargetResampling.hpp>
#include <runner/nv2a/TextureCache.hpp>
#include <runner/nv2a/TextureMaterial.hpp>
#include <runner/nv2a/VertexCache.hpp>
#include <runner/render/Renderer.hpp>
#include <runner/shader/nv2a/ShaderInterface.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace runner::nv2a
{
    /// Observes scene draws on the NV2A thread before playback receives their state.
    class SceneObserver : public render::PassObserver
    {
    public:
        /// @param registers Current method and vertex constant values.
        /// @param fragment Fragment shader for this draw.
        /// @param call Borrowed geometry and pipeline. Only per-draw state may be adjusted.
        virtual void SceneDraw(const Kelvin& registers, const shader::nv2a::FragmentShaderKey& fragment, render::DrawCall& call) noexcept = 0;
        /// @param data Marker supplied by this observer on the title thread.
        /// @return Completed snapshot including recording-side data, valid until the next draw or marker.
        /// @note Return an empty span for a nonempty marker to consume it without closing the render pass.
        virtual std::span<const std::byte> RecordMarker(std::span<const std::byte> data) noexcept = 0;
    };

    /// Values and region for clearing selected aspects of the bound surfaces.
    struct ClearRequest
    {
        bool Color = false;   ///< Replace the color channels with ColorValue.
        bool Depth = false;   ///< Replace depth samples with DepthValue.
        bool Stencil = false; ///< Replace the stencil byte with StencilValue.
        /// Packed A8R8G8B8 clear color.
        std::uint32_t ColorValue = 0;
        /// Normalized depth in the range zero to one.
        float DepthValue = 1.0f;
        std::uint8_t StencilValue = 0; ///< Byte written to the stencil plane.
        render::Rect Area;             ///< Rectangle to clear in the title's surface pixels.
    };

    /// Translates the Direct3D replacement's commands and the title's NV2A methods into renderer operations.
    ///
    /// Surfaces become render targets. Draws and clears sharing those targets form a pass. Each draw derives
    /// shaders, textures, pipeline state and uniforms from Kelvin state and reads vertex data from title memory
    /// during recording.
    ///
    /// @note GPUThread serializes access to this object. Only operations explicitly marked for use from any
    ///       thread may run concurrently.
    class RUNNER_API GPU final : public MethodSink
    {
    public:
        /// Entries per display channel, one per possible 8-bit value.
        static constexpr std::uint32_t GammaEntries = 256;

        /// Initializes shader and resource caches for the selected renderer.
        ///
        /// @param hostRenderer Renderer borrowed for this object's lifetime.
        /// @param cacheDirectory Directory from GetCacheDirectory for persistent shader keys, empty to disable
        ///        disk caching.
        explicit GPU(render::Renderer& hostRenderer, const std::filesystem::path& cacheDirectory = {});
        /// Ends any open pass and releases the layer's targets, textures and shaders.
        ~GPU();
        /// Prevents sharing ownership of renderer resources and cache entries.
        GPU(const GPU&) = delete;
        /// Keeps the caches and their handles tied to the original renderer.
        GPU& operator=(const GPU&) = delete;

        /// Accesses the renderer used for all passes.
        ///
        /// @return Borrowed renderer that must outlive the NV2A layer.
        render::Renderer& GetRenderer() noexcept
        {
            return renderer;
        }

        /// Inspects the current method state.
        ///
        /// @return Live view owned by this object, updated by subsequent method writes.
        const Kelvin& GetKelvin() const noexcept
        {
            return kelvin;
        }

        /// Enables reuse of cached copies by tracking writes to title memory.
        ///
        /// Call after the kernel reserves physical memory. If tracking is unavailable, textures are checked by
        /// content and vertices are streamed.
        ///
        /// @param machine Machine providing write marks, borrowed while tracking is active.
        void WatchWrites(bjit::guest::Machine& machine)
        {
            watch.Attach(machine);
        }

        /// Applies complete method packets written by the title's Direct3D library.
        ///
        /// @see DecodeMethods
        /// @param words Method stream in push buffer order. The caller retains any incomplete trailing packet.
        /// @return Consumed prefix length in words and whether an unsupported header stopped decoding.
        DecodeResult Execute(std::span<const std::uint32_t> words);

        /// Applies a decoded Kelvin write, dispatching primitive boundaries, vertex data and clears in stream
        /// order.
        ///
        /// @param subchannel Subchannel zero for the 3D class. Other subchannels are ignored.
        /// @param method Byte offset in Kelvin method space.
        /// @param value Method data word.
        void Method(std::uint32_t subchannel, std::uint32_t method, std::uint32_t value) override;

        /// Binds the destinations for later draws and clears, ending an open pass if either changes.
        ///
        /// The Direct3D replacement selects the surfaces. The library's hardware surface methods do not change
        /// these bindings.
        ///
        /// @param colorSurface Color surface, empty to detach.
        /// @param zetaSurface Depth and stencil surface, empty to detach.
        void SetSurfaces(const ColorSurface& colorSurface, const ZetaSurface& zetaSurface);

        /// Marks passes drawing into the presented surface and establishes the reference size for render scaling.
        ///
        /// @param address Title address of the back buffer pixels.
        /// @param size Title display resolution, independent of the renderer's output dimensions.
        void SetBackBuffer(bjit::guest::Address address, render::Extent size) noexcept
        {
            backBuffer = address;
            backBufferSize = size;
        }

        /// Marks the boundary between the finished scene and interface drawing.
        ///
        /// Eligible back buffer draws use the interface resolution, carrying the scene into a target of that
        /// size. Operations requiring the scene's depth or stencil remain at scene resolution.
        ///
        /// @param drawing True to begin interface drawing, false to return to the scene.
        void SetInterface(bool drawing) noexcept
        {
            interface = drawing;
        }

        /// Leaves the frame being drawn unshown at the next Present, keeping the previous frame on screen.
        void RepeatFrame() noexcept
        {
            repeatFrame = true;
        }

        /// Clears the selected parts of the active surfaces, skipping the request if no pass can be opened.
        ///
        /// @param request Title-space region, clear values and aspects to replace.
        void Clear(const ClearRequest& request);
        /// Records the equivalent of NV097_DRAW_ARRAYS inside NV097_SET_BEGIN_END. A zero count draws nothing.
        ///
        /// @param topology Primitive topology.
        /// @param first First vertex of the currently bound arrays.
        /// @param count Number of consecutive vertices.
        void DrawArrays(Primitive topology, std::uint32_t first, std::uint32_t count);
        /// Records the equivalent of NV097_ARRAY_ELEMENT16 inside NV097_SET_BEGIN_END.
        ///
        /// @param topology Primitive topology.
        /// @param elementIndices 16-bit vertex indices read before return. An empty span draws nothing.
        void DrawElements(Primitive topology, std::span<const std::uint16_t> elementIndices);
        /// Records the equivalent of NV097_INLINE_ARRAY inside NV097_SET_BEGIN_END.
        ///
        /// @param topology Primitive topology.
        /// @param inlineArray Packed vertices with enabled attributes in order, read before return. An empty span
        ///        draws nothing.
        void DrawInline(Primitive topology, std::span<const std::byte> inlineArray);
        /// Replaces the initially linear display ramp, copying the three channel tables before return.
        ///
        /// @param red Output red byte for each possible input red byte.
        /// @param green Output green byte for each possible input green byte.
        /// @param blue Output blue byte for each possible input blue byte.
        void SetGammaRamp(std::span<const std::uint8_t, GammaEntries> red, std::span<const std::uint8_t, GammaEntries> green, std::span<const std::uint8_t, GammaEntries> blue);
        /// Ends the frame and applies any pending render scale change for the following frame.
        ///
        /// A nonidentity gamma ramp is applied when possible. Failure to create the correction pass leaves the
        /// source unchanged.
        ///
        /// @param surface Color surface to display unless RepeatFrame was requested.
        void Present(const ColorSurface& surface);

        /// Allocates an image for native draws ordered with the title's commands. Logs allocation failure and
        /// leaves the image unavailable.
        ///
        /// @param image Caller-assigned number unused by any live image.
        /// @param size Requested dimensions in pixels.
        void CreateNativeImage(std::uint32_t image, render::Extent size);
        /// Uploads a whole native image, ignoring unknown numbers or spans shorter than the stated rows.
        ///
        /// @param image Live native image number.
        /// @param texels BGRA8 rows read before return, including padding up to the specified stride.
        /// @param rowPitch Byte stride between successive rows.
        void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch);
        /// Retires a native image once frames using it finish. Unknown image numbers are ignored.
        ///
        /// @param image Image number to release.
        void DestroyNativeImage(std::uint32_t image);
        /// Alpha-blends textured triangles over the current target using the title's 2D blend and interface
        /// resolution.
        ///
        /// Skips drawing without a valid image, shaders, color pass, complete triangle or nonempty clip.
        ///
        /// @param image Number of the native image to sample.
        /// @param triangles Three vertices per triangle, read before the call returns.
        /// @param clip Clipping rectangle in title surface pixels.
        /// @param depthMode Depth policy for this batch.
        void DrawNative(std::uint32_t image, std::span<const NativeVertex> triangles, NativeClip clip, NativeDepth depthMode = NativeDepth::Overlay);

        /// Scales the title's surfaces to the requested back buffer height and fitted picture aspect.
        ///
        /// @note May be called from any thread. A scale change takes effect between frames at the next
        ///       presentation and invalidates cached targets.
        /// @param pixels Desired back buffer height in pixels, zero for native surface dimensions.
        void SetRenderHeight(std::uint32_t pixels) noexcept
        {
            renderHeight.store(pixels, std::memory_order_relaxed);
        }

        /// Selects the precision of title colour targets at the next presentation.
        ///
        /// @param enabled Use 16 bits per channel where supported, otherwise use eight.
        void SetDeepColor(bool enabled) noexcept;

        /// Requests raster sample counts for display-sized surfaces. The pair changes atomically between frames.
        ///
        /// @param scene Samples used for the scene and its depth.
        /// @param overlay Samples for the interface drawn over the scene.
        void SetSamples(std::uint8_t scene, std::uint8_t overlay) noexcept
        {
            requestedSamples.store({ scene, overlay }, std::memory_order_relaxed);
        }

        /// Sets the resolution for eligible interface draws independently of scene resolution.
        ///
        /// @note May be called from any thread. The GPU checks the request when choosing a target for interface
        ///       work.
        /// @param size Displayed picture extent at display aspect. A zero dimension or a size no larger than the
        ///        scene keeps the scene resolution.
        void SetInterfaceSize(render::Extent size) noexcept
        {
            interfaceSize.store(std::uint64_t{ size.Width } << 32 | size.Height, std::memory_order_relaxed);
        }

        /// Plans one sample between frames on the GPU thread.
        /// @param frame Index of the next frame.
        /// @param native Title back buffer size.
        /// @param height Requested height in pixels, or zero for the native size.
        /// @param output Fitted output extent.
        /// @return Sampling for the next scene.
        using SceneSampling = render::SceneSample (*)(std::uint64_t frame, render::Extent native, std::uint32_t height, render::Extent output) noexcept;

        /// @param policy Optional scene policy. Drain the GPU before releasing its code.
        void SetSceneSampling(SceneSampling policy) noexcept
        {
            sceneSampling.store(policy, std::memory_order_release);
        }

        /// Whether the observer prepares draws or consumes the prepared geometry.
        enum class SceneStage
        {
            Prepare, ///< Adjust per-draw data before capture.
            Capture, ///< Read the final draw, including any replaced uniforms.
        };

        /// Attaches at SceneStage::Prepare.
        /// @param observer Observer retained until DetachScene.
        /// @return False for a duplicate observer or when all slots are occupied.
        bool AttachScene(SceneObserver& observer) noexcept;
        /// @param observer Observer retained until DetachScene.
        /// @param stage Preparation runs before capture regardless of registration order.
        /// @return False for a duplicate observer or when both slots are occupied.
        bool AttachScene(SceneObserver& observer, SceneStage stage) noexcept;
        /// @param observer Previously attached observer. Drain the GPU thread before destroying it.
        void DetachScene(SceneObserver& observer) noexcept;
        /// @param observer Recipient of the marker on playback.
        /// @param data Bytes captured on the title thread.
        void MarkPass(render::PassObserver& observer, std::span<const std::byte> data);

        /// Adjusts the sampler of a cached title texture on the GPU thread.
        /// @param sampler Description for the current draw.
        /// @param levels Number of levels bound for sampling.
        using TextureSampling = void (*)(render::SamplerDescription& sampler, std::uint32_t levels) noexcept;

        /// Installs a stateless sampling policy before title execution, or clears it after draining the GPU.
        /// @param policy Optional function that stays valid until rendering stops.
        void SetTextureSampling(TextureSampling policy) noexcept
        {
            textureSampling.store(policy, std::memory_order_relaxed);
        }

        /// Chooses how subsequent draws sample other color targets rendered above the title's resolution.
        ///
        /// @note May be called from any thread. The callback runs on the GPU thread and must remain valid while
        ///       in use.
        /// @param policy Per-draw box filter policy, null for one sample per tap.
        void SetTargetResampling(TargetResampling policy) noexcept
        {
            targetResampling.store(policy, std::memory_order_relaxed);
        }

        /// Queues a replacement for 2D reads of a title texture, taking effect when the next draw binds textures.
        ///
        /// @note May be called from any thread. Shader keys can retain the number after detachment, so keep the
        ///       writer callable for the GPU's lifetime.
        /// @param material Title texture address, writer and owned BGRA8 mip data. Later renderer allocation
        ///        failure leaves the replacement inactive.
        /// @return A fresh nonzero number for the queued material. Returns zero without a writer, for an empty
        ///         extent, for a level count outside 1 to 16 or if the texel count does not cover the mip chain
        ///         exactly.
        std::uint32_t AttachMaterial(TextureMaterial material);

        /// @return The texture cache for provider registration and invalidation.
        /// @note Only its provider operations may be called outside the GPU thread.
        TextureCache& GetTextureCache() noexcept;

        /// Queues removal of a material for the next draw that binds textures.
        ///
        /// @note May be called from any thread.
        /// @param material Number returned by AttachMaterial. An inactive number is ignored.
        void DetachMaterial(std::uint32_t material);
        /// Queues new shader parameters, initially all zero, for the next draw that binds textures.
        ///
        /// @note May be called from any thread.
        /// @param material Active material number, ignored if absent.
        /// @param parameters Four components supplied to the material writer.
        void SetMaterialParameters(std::uint32_t material, MaterialParameters parameters);

    private:
        /// Pending attachment, parameter update or removal transferred to the GPU thread.
        struct MaterialChange
        {
            std::uint32_t Number = 0; ///< Material number identifying the requested change.
            /// Owned material description for an attachment, empty for updates and removals.
            std::optional<TextureMaterial> Attach = {};
            /// New shader arguments, empty along with Attach to request removal.
            std::optional<MaterialParameters> Parameters = {};
        };

        /// Uploaded material selected by the address of the title texture.
        struct ActiveMaterial
        {
            std::uint32_t Number = 0;        ///< Stable writer number used in fragment shader keys.
            render::TextureHandle Texture;   ///< Renderer texture holding the material's BGRA8 data.
            std::uint32_t Levels = 1;        ///< Uploaded mip levels, with multiple levels enabling linear mip filtering.
            MaterialParameters Parameters{}; ///< Current parameter vector supplied to the fragment shader.
        };

        /// Identity of a renderable view of title memory at the unscaled surface dimensions.
        struct TargetKey
        {
            bjit::guest::Address Address; ///< Title address shared by views of the same pixels.
            std::uint32_t Width;          ///< Unscaled row width in pixels.
            std::uint32_t Height;         ///< Unscaled number of rows.
            std::uint32_t Format;         ///< Zero for shared color views or a tagged zeta format distinguishing depth views.

            /// Compares two surface views for target reuse.
            ///
            /// @return True when the address, dimensions and format tag all match.
            friend bool operator==(const TargetKey&, const TargetKey&) = default;
        };

        /// Hashes surface identities for the render target cache.
        struct RUNNER_API TargetKeyHash
        {
            /// Combines address, size and format tag for lookup.
            ///
            /// @param key Unscaled target identity.
            /// @return Hash independent of renderer resolution.
            std::size_t operator()(const TargetKey& key) const noexcept;
        };

        /// Cached surface view with an optional alternate target for interface drawing.
        struct TargetEntry
        {
            render::TargetHandle Handle; ///< Current renderer target, empty if creation failed.
            /// Pixel extent of the current handle.
            render::Extent Size;
            /// Last write in GPU order, used to select the newer of color and zeta views of the same memory.
            std::uint64_t Written = 0;
            /// Alternate back buffer target at scene or interface resolution, whichever Handle is not using.
            render::TargetHandle Other = {};
            render::Extent OtherSize = {}; ///< Pixel extent of the alternate target.
            bool Interface = false;        ///< True when Handle currently refers to the interface target.
        };

        /// Where a primitive's vertices come from.
        enum class VertexSource : std::uint8_t
        {
            None, ///< No source selected for the current primitive.
            /// Arrays, drawn in order from ranges or through indices.
            Arrays,
            /// Whole vertices written into the methods.
            Inline,
            /// Vertices made of the inline attribute values, one per position written.
            Immediate
        };

        /// Contiguous run of array vertices gathered from draw methods.
        struct ArrayRange
        {
            std::uint32_t First; ///< First vertex index in the run.
            std::uint32_t Count; ///< Number of vertices in the run.
        };

        /// Resolves color views of the same address and extent to a shared target.
        ///
        /// @param surface Color surface selected by Direct3D.
        /// @return Cached handle, empty for an absent surface, missing memory or failed creation.
        render::TargetHandle ColorTarget(const ColorSurface& surface);
        /// Resolves the zeta view independently of the color view at the same address.
        ///
        /// @param surface Depth and stencil surface selected by Direct3D.
        /// @return Cached handle, empty for an absent surface, missing memory or failed creation.
        render::TargetHandle ZetaTarget(const ZetaSurface& surface);

        /// Selects the pipeline depth format for native and title draws.
        /// @return The attached depth surface's format, or Unknown for a color-only pass.
        render::Format GetPassDepthFormat() const noexcept;
        /// Retrieves or creates a target at the current scale, caching failed allocations to avoid retrying every
        /// draw.
        ///
        /// @param key Address and unscaled view description.
        /// @param format Renderer pixel format for a new target.
        /// @return Active handle for the view, empty on allocation failure.
        render::TargetHandle Target(const TargetKey& key, render::Format format);
        /// Resolves a title texture address to the color target containing the rendered pixels.
        ///
        /// If the Z24S8 view was written more recently, attempts to convert its depth to A8R8G8B8. Failure
        /// preserves any existing color view.
        ///
        /// @param address Title address of the texture pixels.
        /// @param depth Set true when this lookup converted newer depth into color, false otherwise.
        /// @return Borrowed key valid until DropTargets, null if no color view is available.
        const TargetKey* SurfaceAt(bjit::guest::Address address, bool& depth);
        /// Transfers depth between the color and Z24S8 views of the same memory in a separate pass.
        ///
        /// @param original Source target to sample.
        /// @param destination Opposite view to update.
        /// @param size Unscaled extent shared by the two views.
        /// @param toDepth True to reconstruct depth from color, false to pack depth into color.
        /// @return True if the conversion was recorded, false when the required shaders are unavailable.
        bool ConvertSurface(render::TargetHandle original, render::TargetHandle destination, render::Extent size, bool toDepth);
        /// Opens a pass covering the bound targets' common area if none is active.
        ///
        /// When a color view of Z24S8 memory is newer, first converts it to depth. Leaves the renderer outside a
        /// pass if neither target exists.
        void BeginPass();
        /// Checks whether interface drawing can use depth at its own resolution.
        ///
        /// @return True if the depth surface matches the color dimensions, has memory and interface depth has not
        ///         failed.
        bool HasInterfaceDepth() const;
        /// Provides depth at the interface target's resolution, copying only when the scene depth or its source
        /// changes.
        ///
        /// @return Interface depth handle, empty if the source, allocation or copy shader is unavailable.
        render::TargetHandle InterfaceZeta();
        /// Chooses between the scene and interface targets before a draw or clear.
        ///
        /// Preserves the current picture across a switch unless the incoming operation overwrites it completely.
        ///
        /// @param usesZeta True when the operation requires the scene's depth or stencil attachment.
        /// @param whole True for a clear covering the whole color surface.
        void SelectDensity(bool usesZeta, bool whole);
        /// Stretches a color target into another target in a dedicated pass.
        ///
        /// @note Call outside a render pass.
        /// @param original Source target to sample.
        /// @param destination Target receiving the stretched picture.
        /// @param destinationSize Destination dimensions in renderer pixels.
        /// @return True if the copy was recorded, false if its shaders are unavailable.
        /// @param resolve Completed scene when switching to foreground density.
        bool Resample(render::TargetHandle original, render::TargetHandle destination, render::Extent destinationSize, render::SceneInfo resolve = {});
        /// Releases cached scene and interface targets and invalidates the open pass's cached entries.
        void DropTargets();
        /// Advances write order for the modified views so later reads can choose the newer contents.
        ///
        /// @param colorWritten Whether the color target changed.
        /// @param depth Whether the depth or stencil target changed.
        void NoteWrites(bool colorWritten, bool depth);
        /// Decodes Kelvin clear flags, format-dependent depth and inclusive rectangle edges into a clear request.
        void ClearFromMethods();

        /// Starts gathering a primitive and resets prior ranges, indices and inline data.
        ///
        /// @param topology Topology selected by the begin method or direct draw.
        void BeginPrimitive(Primitive topology);
        /// Records the primitive and releases the current vertex source.
        /// @param directIndices Borrowed 16-bit indices for an unmodified topology, if any.
        void EndPrimitive(std::span<const std::uint16_t> directIndices = {});
        /// Captures the current inline attributes on a position write when the primitive accepts immediate
        /// vertices.
        void AddImmediateVertex();
        /// Records the primitive gathered since the begin.
        /// @param directIndices Indices valid through recording, empty for assembled draws.
        void Draw(std::span<const std::uint16_t> directIndices);
        /// Applies queued changes on the GPU thread before binding textures, retaining writers referenced by
        /// shader keys.
        void TakeMaterials();
        /// Resolves sampling stages to materials, rendered surfaces or cached title textures.
        ///
        /// @note A color and depth conversion may end the current pass. Reopen it before drawing.
        /// @param call Draw receiving the sampler and image bindings.
        /// @param key Fragment key updated with texture kinds, alpha kill, box filters and material numbers.
        /// @param constants Uniform block receiving texture scale, spread and material parameters.
        void BindTextures(render::DrawCall& call, shader::nv2a::FragmentShaderKey& key, shader::nv2a::FragmentConstants& constants);
        /// Configures a box of taps when the policy requests multiple samples from another color target.
        ///
        /// @param stage Texture stage reading the source.
        /// @param sourceSize Source extent in title pixels before rendering scale.
        /// @param key Fragment key receiving the stage's box filter bit.
        /// @param constants Uniform block receiving normalized tap spacing and taps per axis.
        void ResampleTarget(std::uint32_t stage, render::Extent sourceSize, shader::nv2a::FragmentShaderKey& key, shader::nv2a::FragmentConstants& constants) const;
        /// Translates Kelvin blend, depth, stencil, rasterization and clip settings for the current pass.
        ///
        /// @param call Draw receiving pipeline and dynamic state.
        void FillState(render::DrawCall& call) const;
        /// Maps the title's surface clip to the current render target.
        ///
        /// @return Rectangle containing target pixels whose centers fall inside the clip, or the whole target
        ///         when surface dimensions are unavailable.
        /// @note D3DDevice_SetViewport sets the clip to the viewport and D3DDevice_SetScissors
        ///       to its one rectangle (0x26B892), in the surface's pixels, which the target
        ///       covers at its own size.
        render::Rect SurfaceClip() const;
        /// Renders a color target through the display ramp, uploading changed ramp texels on demand.
        ///
        /// @param original Uncorrected frame to sample.
        /// @param size Frame size in renderer pixels.
        /// @return Corrected target, empty if a required shader, texture or display target could not be created.
        render::TargetHandle ApplyGamma(render::TargetHandle original, render::Extent size);
        /// Extracts fragment code choices from Kelvin state, clearing unused combiner stages.
        ///
        /// @return Partial shader key completed by BindTextures.
        shader::nv2a::FragmentShaderKey GetFragmentKey() const;
        /// Decodes combiner factors, fog color, alpha reference and bump settings without changing texture
        /// bindings.
        ///
        /// @param constants Per-draw uniform block to complete.
        void FillFragmentConstants(shader::nv2a::FragmentConstants& constants) const;
        /// Refreshes the vertex block when the input registers or surface mapping change.
        void UpdateVertexConstants();

        render::Renderer& renderer; ///< Borrowed abstraction that owns the underlying graphics resources.
        /// Storage of every title colour surface, whatever its console format: eight bits per channel at least
        /// hold R5G6B5, 1555, B8 and G8B8, and deeper storage keeps blends from rounding at each pass.
        render::Format colorFormat;
        Kelvin kelvin;                       ///< Current NV2A 3D state, updated in method order.
        ShaderCache shaders;                 ///< Specialized and fallback shaders for the current renderer.
        MemoryWatch watch;                   ///< Tracks changes to the title pages copied into resource caches.
        TextureCache textures;               ///< Sampled images cached from title memory.
        VertexCache vertices;                ///< Cached copies of vertex streams read by draws.
        ColorSurface color;                  ///< Color surface selected for subsequent drawing and clearing.
        ZetaSurface zeta;                    ///< Depth and stencil surface selected for subsequent drawing and clearing.
        bjit::guest::Address backBuffer = 0; ///< Pixel address identifying passes that draw the displayed picture.
        render::Extent backBufferSize;       ///< Unscaled display resolution used as the reference for render height.
        /// Renderer views indexed by title address, dimensions and format tag.
        std::unordered_map<TargetKey, TargetEntry, TargetKeyHash> targets;
        std::uint64_t writeOrder = 0;    ///< Monotonic sequence distinguishing newer writes to aliased surface views.
        bool reportedSubchannel = false; ///< Whether an unsupported subchannel has already been reported.

        /// Topology being gathered, None outside a primitive.
        Primitive primitive = Primitive::None;
        VertexSource source = VertexSource::None; ///< Source selected by the first accepted vertices of this primitive.
        std::vector<ArrayRange> ranges;           ///< Consecutive array runs, combining adjacent ranges.
        std::vector<std::uint32_t> elements;      ///< Indices gathered from methods or widened for topology conversion.
        IndexBounds elementBounds;                ///< Lowest and highest array index gathered with the elements.
        std::vector<std::uint32_t> inlineWords;   ///< Packed attributes accumulated from NV097_INLINE_ARRAY.
        /// Borrowed packed bytes used in place of inlineWords only during DrawInline.
        std::span<const std::byte> inlineVertices;
        /// Complete sets of inline attribute values captured at position writes.
        std::vector<Kelvin::Vector> immediateVertices;

        /// Reusable vertex order assembled from ranges or element indices.
        std::vector<std::uint32_t> sequence;
        std::vector<std::uint32_t> indices;        ///< Reusable output of primitive topology conversion.
        std::vector<std::uint16_t> rebasedIndices; ///< Direct indices relative to the first streamed vertex.
        /// Last vertex uniform block built for the current input and surface state.
        shader::nv2a::VertexConstants vertexConstants{};
        /// Last complete fragment block used to detect changes between draws.
        shader::nv2a::FragmentConstants fragmentConstants{};
        std::uint64_t vertexGeneration = 0;         ///< Kelvin state represented by the vertex block.
        std::uint64_t vertexConstantsVersion = 0;   ///< Revision including the surface mapping.
        std::uint64_t fragmentConstantsVersion = 0; ///< Revision including bound texture parameters.
        /// Display lookup table packed as BGRA8, with opaque alpha.
        std::array<std::uint8_t, GammaEntries * 4> gammaTexels{};
        bool gammaIdentity = true;                ///< Whether presentation can skip the initially linear ramp.
        bool gammaChanged = false;                ///< Whether gammaTexels still needs uploading before the next correction.
        bool gammaFailed = false;                 ///< Disables correction after a required display resource failed to initialize.
        render::TextureHandle gammaTexture;       ///< One-row lookup image created on first use of a nonidentity ramp.
        render::ShaderHandle displayVertexShader; ///< Full-screen triangle shared by display and surface passes.
        render::ShaderHandle gammaFragmentShader; ///< Per-channel lookup shader created for the first corrected frame.
        render::TargetHandle displayTarget;       ///< Temporary surface containing the gamma-corrected picture.
        render::Extent displaySize;               ///< Renderer dimensions for which displayTarget was allocated.
        /// Color resampling shader created when the interface first needs its own resolution.
        render::ShaderHandle copyShader;
        /// Prevents further target switches after an interface allocation or resampling failure.
        bool interfaceFailed = false;
        bool interface = false; ///< Whether the title is currently drawing its interface.
        /// Number of back buffer views currently represented by their interface targets.
        std::uint32_t standingIn = 0;
        /// Depth attachment matching the size of the interface's color target.
        render::TargetHandle interfaceZeta;
        render::Extent interfaceZetaSize;          ///< Pixel extent allocated for interfaceZeta.
        bjit::guest::Address interfaceZetaFor = 0; ///< Address of the scene depth surface copied into interfaceZeta.
        /// Scene write order represented by the most recent interface depth copy.
        std::uint64_t interfaceZetaCopied = 0;
        render::ShaderHandle depthCopyShader; ///< Stretches scene depth to interface resolution.
        bool interfaceDepthFailed = false;    ///< Disables separate interface depth after an allocation or shader failure.
        /// Whether a depth-using interface draw has requested the attachment this frame.
        bool interfaceZetaWanted = false;
        /// Whether to keep the previous picture visible on the next presentation.
        bool repeatFrame = false;
        std::atomic<bool> deepColor{ true }; ///< Whether to use the deepest available title colour format.
        /// Requested interface extent with width in the high 32 bits and height in the low 32.
        std::atomic<std::uint64_t> interfaceSize{ 0 };

        /// Renderer allocation backing one numbered native drawing image.
        struct NativeImage
        {
            render::TextureHandle Texture; ///< BGRA8 texture sampled by native triangles.
            render::Extent Size;           ///< Image dimensions used to validate complete uploads.
        };

        /// Live native drawing images by caller-assigned number.
        std::unordered_map<std::uint32_t, NativeImage> nativeImages;
        /// Maps surface pixels to clip space, created at the first native draw.
        render::ShaderHandle nativeVertexShader;
        /// Modulates native image samples by vertex color, created at first use.
        render::ShaderHandle nativeFragmentShader;
        bool nativeFailed = false; ///< Disables native draws after shader creation fails.
        /// Packs depth bytes into color channels, created at the first conversion.
        render::ShaderHandle depthToColorShader;
        /// Reconstructs depth from color channels, created at the first conversion.
        render::ShaderHandle colorToDepthShader;
        bool conversionFailed = false; ///< Leaves color and depth views independent after a conversion shader fails.
        /// Computes renderer dimensions using the active scale.
        ///
        /// @param size Surface dimensions in title pixels.
        /// @return Scaled extent rounded to whole pixels, retaining at least one pixel on each scaled axis.
        render::Extent Scaled(render::Extent size) const noexcept;
        /// Maps an area of the current surfaces to the pass targets, rounding each edge on its own axis.
        ///
        /// @param area Rectangle in title surface coordinates.
        /// @return A rectangle in target pixels preserving full-surface coverage.
        render::Rect ScaledArea(const render::Rect& area) const noexcept;
        /// Applies the requested height between frames and drops targets for lazy recreation if the scale
        /// changes.
        void Rescale();

        /// Desired back buffer height from any thread, sampled at presentation.
        std::atomic<std::uint32_t> renderHeight{ 0 };

        /// Sample counts shared by each pair of colour and depth attachments.
        struct SurfaceSamples
        {
            std::uint8_t Scene = 1;     ///< Full-sized title surfaces.
            std::uint8_t Interface = 1; ///< Foreground canvas.
        };

        /// Request from the presentation owner. The values are explicit, since the defaults of a nested type
        /// are not available before the enclosing class is complete.
        std::atomic<SurfaceSamples> requestedSamples{ SurfaceSamples{ 1, 1 } };
        SurfaceSamples samples;                              ///< Validated pair in use this frame.
        std::atomic<SceneSampling> sceneSampling{ nullptr }; ///< Optional per-frame policy.
        render::SceneSample sceneSample;                     ///< Sampling chosen for the current frame.
        /// Optional sampler policy for title textures, excluding targets and native materials.
        std::atomic<TextureSampling> textureSampling{ nullptr };
        /// Optional per-draw policy for filtering reads of scaled color targets.
        std::atomic<TargetResampling> targetResampling{ nullptr };
        /// Protects pending material changes submitted by other threads.
        std::mutex materialLock;
        /// Ordered requests consumed on the GPU thread before texture binding.
        std::vector<MaterialChange> materialChanges;
        std::atomic<bool> materialsChanged{ false }; ///< Signals that the GPU thread should take the pending changes.
        /// Next material number to issue, reserving zero for ordinary texture reads.
        std::atomic<std::uint32_t> nextMaterial{ 1 };
        /// Active replacements by title texture address on the GPU thread.
        std::unordered_map<bjit::guest::Address, ActiveMaterial> materials;
        /// Writers by number retained for shader keys even after detachment.
        std::unordered_map<std::uint32_t, shader::nv2a::MaterialWriter> materialWriters;
        float scaleX = 1.0f; ///< Renderer columns per title surface column.
        float scaleY = 1.0f; ///< Renderer rows per title surface row.
        /// Color target attached to the open pass, empty for depth-only work.
        render::TargetHandle passColor;
        render::TargetHandle passDepth; ///< Depth attachment of the open pass, including any interface depth target.
        render::Extent passSize;        ///< Common drawable extent in title pixels.
        render::Extent passTargetSize;  ///< Extent of the open pass in renderer pixels.
        /// Borrowed color entry, stable across cache insertions until DropTargets.
        TargetEntry* passColorEntry = nullptr;
        TargetEntry* passDepthEntry = nullptr; ///< Borrowed scene depth entry, null for interface depth or no depth.
        /// Working key for programmable draws. The shader cache owns independent copies.
        shader::nv2a::VertexShaderKey programKey;
        /// Lowest starting address among cached target views, above the highest while empty.
        bjit::guest::Address lowestTargetAddress = std::numeric_limits<bjit::guest::Address>::max();
        /// Highest starting address among cached target views.
        bjit::guest::Address highestTargetAddress = 0;
        std::array<std::atomic<SceneObserver*>, 2> sceneObservers{}; ///< Independent recording observers, read without locks on the GPU thread.
        std::mutex sceneRegistration;                                ///< Serializes slot selection and removal outside the draw path.
    };
}
