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
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace runner::nv2a
{
    struct ClearRequest
    {
        bool Color = false;
        bool Depth = false;
        bool Stencil = false;
        // A8R8G8B8.
        std::uint32_t ColorValue = 0;
        // From 0 to 1.
        float DepthValue = 1.0f;
        std::uint8_t StencilValue = 0;
        render::Rect Area;
    };

    // The NV2A-style layer: what the console's GPU does with the state the Direct3D
    // replacement and the title's methods give it, rendered through the renderer
    // abstraction. Surfaces become render targets, and draws and clears into the same ones
    // form a pass. Draws are translated from the Kelvin state into shaders, textures,
    // pipeline state and uniforms, and their vertices are read from title memory as they
    // are recorded.
    //
    // Not thread-safe: GPUThread hands it its work, one call at a time.
    class RUNNER_API GPU final : public MethodSink
    {
    public:
        static constexpr std::uint32_t GammaEntries = 256;

        // GetCacheDirectory keeps what the layer caches between runs; empty for nothing.
        explicit GPU(render::Renderer& hostRenderer, const std::filesystem::path& cacheDirectory = {});
        ~GPU();
        GPU(const GPU&) = delete;
        GPU& operator=(const GPU&) = delete;

        render::Renderer& GetRenderer() noexcept
        {
            return renderer;
        }

        const Kelvin& GetKelvin() const noexcept
        {
            return kelvin;
        }

        // Starts tracking the title's writes to the memory the layer copies, once the kernel
        // has reserved it, so that copies are made again only when it changes. Without, the
        // layer checks textures by their contents and streams vertices.
        void WatchWrites(bjit::guest::Machine& machine)
        {
            watch.Attach(machine);
        }

        // Applies methods the title's Direct3D library wrote. Returns the words used; see
        // DecodeMethods.
        DecodeResult Execute(std::span<const std::uint32_t> words);

        void Method(std::uint32_t subchannel, std::uint32_t method, std::uint32_t value) override;

        // Binds the surfaces later draws and clears render into, ending the pass when they
        // change. Either may be absent. The Direct3D replacement decides them, as it
        // decides what is rendered where; the surface methods the library pushes are its
        // view of the hardware and are not read.
        void SetSurfaces(const ColorSurface& colorSurface, const ZetaSurface& zetaSurface);

        // The surface the next present shows, which passes into it are marked as drawing,
        // and its size: the title's own display resolution, which the render height scales
        // the title's surfaces against.
        void SetBackBuffer(bjit::guest::Address address, render::Extent size) noexcept
        {
            backBuffer = address;
            backBufferSize = size;
        }

        // Whether the title draws its interface now, over the finished scene: what it then
        // draws into the back buffer without depth or stencil is drawn at the interface's
        // resolution, the scene beneath taken into a target of that size, and shown so.
        void SetInterface(bool drawing) noexcept
        {
            interface = drawing;
        }

        // Leaves the frame being drawn unshown: the display keeps the one shown before.
        void RepeatFrame() noexcept
        {
            repeatFrame = true;
        }

        void Clear(const ClearRequest& request);
        // Draws the Direct3D replacement records without methods, as a primitive of
        // NV097_DRAW_ARRAYS, NV097_ARRAY_ELEMENT16 or NV097_INLINE_ARRAY between
        // NV097_SET_BEGIN_END would: count vertices of the arrays from first; the arrays'
        // vertices elementIndices name; or inlineArray packed as inline arrays are, each enabled
        // attribute in order. The spans are read before the call returns.
        void DrawArrays(Primitive topology, std::uint32_t first, std::uint32_t count);
        void DrawElements(Primitive topology, std::span<const std::uint16_t> elementIndices);
        void DrawInline(Primitive topology, std::span<const std::byte> inlineArray);
        // The display's gamma ramp, which maps each channel of what present shows. It
        // starts as the identity.
        void SetGammaRamp(std::span<const std::uint8_t, GammaEntries> red, std::span<const std::uint8_t, GammaEntries> green, std::span<const std::uint8_t, GammaEntries> blue);
        // Ends the frame, showing surface through the gamma ramp.
        void Present(const ColorSurface& surface);

        // Native drawing (NativeDraw.hpp), in order with the title's: an image of size,
        // numbered by the caller; all its texels, BGRA8, rows rowPitch bytes apart, read
        // before the call returns; its end.
        void CreateNativeImage(std::uint32_t image, render::Extent size);
        void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch);
        void DestroyNativeImage(std::uint32_t image);
        // Triangles, three vertices each, sampling image, blended by their alpha over the
        // surface the title draws into, as its 2D drawing blends, and cut to clip: at the
        // interface's resolution while it draws its interface, as its own 2D drawing is. The
        // triangles are read before the call returns.
        void DrawNative(std::uint32_t image, std::span<const NativeVertex> triangles, NativeClip clip);

        // The height, in pixels, that the title's surfaces are rendered at for the surface
        // it presents, every other surface scaled the same; 0 renders them at their own
        // size. Taken at the next present, which makes the surfaces anew at the new scale.
        // From any thread.
        void SetRenderHeight(std::uint32_t pixels) noexcept
        {
            renderHeight.store(pixels, std::memory_order_relaxed);
        }

        // The size the interface is drawn at: the picture's on the display, at the display's
        // aspect; zero, or no larger than the scene's, draws it with the scene. From the
        // next time the interface begins on, from any thread.
        void SetInterfaceSize(render::Extent size) noexcept
        {
            interfaceSize.store(std::uint64_t{ size.Width } << 32 | size.Height, std::memory_order_relaxed);
        }

        // What decides, for each draw sampling a color target rendered above the title's
        // resolution, whether its taps average a box of the target; none samples once, as
        // the title does. From the next draw on, from any thread.
        void SetTargetResampling(TargetResampling policy) noexcept
        {
            targetResampling.store(policy, std::memory_order_relaxed);
        }

        // Attaches a material, from any thread: from the next draw on, draws that sample its
        // texture as 2D read through it. Returns its number, never 0 and never given again;
        // 0, attaching nothing, without a writer or texels.
        std::uint32_t AttachMaterial(TextureMaterial material);
        // Detaches a material, from the next draw on, from any thread.
        void DetachMaterial(std::uint32_t material);
        // What a material's writer reads as its parameters, from the next draw on, from any
        // thread. They start at zero.
        void SetMaterialParameters(std::uint32_t material, MaterialParameters parameters);

    private:
        struct MaterialChange
        {
            std::uint32_t Number = 0;
            // Attaches it; otherwise sets its parameters, or detaches it without.
            std::optional<TextureMaterial> Attach = {};
            std::optional<MaterialParameters> Parameters = {};
        };

        struct ActiveMaterial
        {
            std::uint32_t Number = 0;
            render::TextureHandle Texture;
            std::uint32_t Levels = 1;
            MaterialParameters Parameters{};
        };

        struct TargetKey
        {
            bjit::guest::Address Address;
            std::uint32_t Width;
            std::uint32_t Height;
            std::uint32_t Format;

            friend bool operator==(const TargetKey&, const TargetKey&) = default;
        };

        struct RUNNER_API TargetKeyHash
        {
            std::size_t operator()(const TargetKey& key) const noexcept;
        };

        struct TargetEntry
        {
            render::TargetHandle Handle;
            // Handle's size in pixels.
            render::Extent Size;
            // When the title last drew into the target, as writeOrder counts: of a color
            // and a zeta target over the same memory, the one written later holds it.
            std::uint64_t Written = 0;
            // The back buffer's other target, at the interface's size while Handle is at the
            // scene's, or the other way, and its size; Interface while Handle is the
            // interface's.
            render::TargetHandle Other = {};
            render::Extent OtherSize = {};
            bool Interface = false;
        };

        // Where a primitive's vertices come from.
        enum class VertexSource : std::uint8_t
        {
            None,
            // Arrays, drawn in order from ranges or through indices.
            Arrays,
            // Whole vertices written into the methods.
            Inline,
            // Vertices made of the inline attribute values, one per position written.
            Immediate
        };

        struct ArrayRange
        {
            std::uint32_t First;
            std::uint32_t Count;
        };

        render::TargetHandle ColorTarget(const ColorSurface& surface);
        render::TargetHandle ZetaTarget(const ZetaSurface& surface);

        /// Selects the pipeline depth format for native and title draws.
        /// @return The attached depth surface's format, or Unknown for a color-only pass.
        render::Format GetPassDepthFormat() const noexcept;
        render::TargetHandle Target(const TargetKey& key, render::Format format);
        // A color target holding what the title drew into the memory at address, for a
        // texture over it: drawn as colors, or as a Z24S8 surface, whose depth is then
        // converted into colors; depth tells which.
        const TargetKey* SurfaceAt(bjit::guest::Address address, bool& depth);
        // Draws original, a color or Z24S8 target of size, into destination as the other,
        // outside any pass. False where the renderer cannot.
        bool ConvertSurface(render::TargetHandle original, render::TargetHandle destination, render::Extent size, bool toDepth);
        // Opens a pass into the current surfaces, first converting into the zeta target what
        // the title drew into its memory as colors.
        void BeginPass();
        // Whether the interface can draw with depth at its own size.
        bool HasInterfaceDepth() const;
        // The interface's own depth for the open pass's interface target, at its size,
        // holding the zeta surface's depth as the scene last wrote it, copied where the
        // scene wrote it since; nothing where it cannot.
        render::TargetHandle InterfaceZeta();
        // Before a draw or clear: draws into the back buffer go to its interface's target
        // while the interface draws without what usesZeta says it needs of the zeta surface,
        // and to its own otherwise. What it holds is taken into the other, unless whole is
        // drawn over.
        void SelectDensity(bool usesZeta, bool whole);
        // Draws original, of size, into destination, of destinationSize, stretched, outside
        // any pass. False where the renderer cannot.
        bool Resample(render::TargetHandle original, render::TargetHandle destination, render::Extent destinationSize);
        // Destroys the targets and their interface's.
        void DropTargets();
        // Notes the open pass's color and depth targets as written.
        void NoteWrites(bool colorWritten, bool depth);
        void ClearFromMethods();

        void BeginPrimitive(Primitive topology);
        /// Records the primitive and releases the current vertex source.
        /// @param directIndices Borrowed 16-bit indices for an unmodified topology, if any.
        void EndPrimitive(std::span<const std::uint16_t> directIndices = {});
        void AddImmediateVertex();
        /// Records the primitive gathered since the begin.
        /// @param directIndices Indices valid through recording, empty for assembled draws.
        void Draw(std::span<const std::uint16_t> directIndices);
        // Takes the material changes asked for since the last draw.
        void TakeMaterials();
        // Fills the call's textures and the fragment shader key's texture kinds.
        void BindTextures(render::DrawCall& call, shader::nv2a::FragmentShaderKey& key, shader::nv2a::FragmentConstants& constants);
        // Lays a box of taps out for stage, which samples a color target of sourceSize
        // other than the one drawn into, where the resampling policy asks for one.
        void ResampleTarget(std::uint32_t stage, render::Extent sourceSize, shader::nv2a::FragmentShaderKey& key, shader::nv2a::FragmentConstants& constants) const;
        void FillState(render::DrawCall& call) const;
        /// Where on the pass's target the title lets draws reach: its surface clip.
        ///
        /// @note D3DDevice_SetViewport sets the clip to the viewport and D3DDevice_SetScissors
        ///       to its one rectangle (0x26B892), in the surface's pixels, which the target
        ///       covers at its own size: a target pixel is drawn where its centre lies within.
        render::Rect SurfaceClip() const;
        // Draws original through the gamma ramp into the display target, returning it, or
        // nothing where the renderer cannot.
        render::TargetHandle ApplyGamma(render::TargetHandle original, render::Extent size);
        shader::nv2a::FragmentShaderKey GetFragmentKey() const;
        void FillFragmentConstants(shader::nv2a::FragmentConstants& constants) const;
        /// Refreshes the vertex block when the input registers or surface mapping change.
        void UpdateVertexConstants();

        render::Renderer& renderer;
        Kelvin kelvin;
        ShaderCache shaders;
        MemoryWatch watch;
        TextureCache textures;
        VertexCache vertices;
        ColorSurface color;
        ZetaSurface zeta;
        bjit::guest::Address backBuffer = 0;
        render::Extent backBufferSize;
        std::unordered_map<TargetKey, TargetEntry, TargetKeyHash> targets;
        std::uint64_t writeOrder = 0;
        bool reportedSubchannel = false;

        // The primitive being gathered.
        Primitive primitive = Primitive::None;
        VertexSource source = VertexSource::None;
        std::vector<ArrayRange> ranges;
        std::vector<std::uint32_t> elements;
        IndexBounds elementBounds;
        std::vector<std::uint32_t> inlineWords;
        // Inline vertices DrawInline gives, read in place of the words.
        std::span<const std::byte> inlineVertices;
        std::vector<Kelvin::Vector> immediateVertices;

        // Scratch kept between draws, so that draws do not allocate.
        std::vector<std::uint32_t> sequence;
        std::vector<std::uint32_t> indices;
        std::vector<std::uint16_t> rebasedIndices; ///< Direct indices relative to the first streamed vertex.
        shader::nv2a::VertexConstants vertexConstants{};
        shader::nv2a::FragmentConstants fragmentConstants{};
        std::uint64_t vertexGeneration = 0;         ///< Kelvin state represented by the vertex block.
        std::uint64_t vertexConstantsVersion = 0;   ///< Revision including the surface mapping.
        std::uint64_t fragmentConstantsVersion = 0; ///< Revision including bound texture parameters.
        // The gamma ramp's texels, blue, green, red and alpha as BGRA8 lays them out, and
        // what draws through it, made when a ramp other than the identity is first shown.
        std::array<std::uint8_t, GammaEntries * 4> gammaTexels{};
        bool gammaIdentity = true;
        bool gammaChanged = false;
        bool gammaFailed = false;
        render::TextureHandle gammaTexture;
        render::ShaderHandle displayVertexShader;
        render::ShaderHandle gammaFragmentShader;
        render::TargetHandle displayTarget;
        render::Extent displaySize;
        // The interface's resampling shader, made when it is first drawn at its own size.
        render::ShaderHandle copyShader;
        bool interfaceFailed = false;
        bool interface = false;
        // The back buffers the interface's targets stand in for.
        std::uint32_t standingIn = 0;
        // The interface's own depth, so that what it masks with depth is drawn at its size:
        // for the zeta surface at interfaceZetaFor, holding its depth as the scene had
        // written it at interfaceZetaCopied, as writeOrder counts.
        render::TargetHandle interfaceZeta;
        render::Extent interfaceZetaSize;
        bjit::guest::Address interfaceZetaFor = 0;
        std::uint64_t interfaceZetaCopied = 0;
        render::ShaderHandle depthCopyShader;
        bool interfaceDepthFailed = false;
        // Whether the interface drew with depth this frame, so that its passes take it.
        bool interfaceZetaWanted = false;
        // Whether the frame being drawn is left unshown.
        bool repeatFrame = false;
        // Wanted, from any thread: the width above the height.
        std::atomic<std::uint64_t> interfaceSize{ 0 };

        // Native drawing's images by number, and its shaders, made at its first draw.
        struct NativeImage
        {
            render::TextureHandle Texture;
            render::Extent Size;
        };

        std::unordered_map<std::uint32_t, NativeImage> nativeImages;
        render::ShaderHandle nativeVertexShader;
        render::ShaderHandle nativeFragmentShader;
        bool nativeFailed = false;
        // The surface conversions' shaders, made at the first conversion.
        render::ShaderHandle depthToColorShader;
        render::ShaderHandle colorToDepthShader;
        bool conversionFailed = false;
        // The size a surface of size is rendered at, at scale.
        render::Extent Scaled(render::Extent size) const noexcept;
        // An area of the open pass's surfaces, in its targets' pixels: its edges rounded as
        // sizes are, so that what covers a surface covers its target.
        render::Rect ScaledArea(const render::Rect& area) const noexcept;
        // Takes the render height asked for, at a present: a new scale drops the targets,
        // which are made again at it as they are drawn into.
        void Rescale();

        // Wanted, from any thread; taken by present.
        std::atomic<std::uint32_t> renderHeight{ 0 };
        std::atomic<TargetResampling> targetResampling{ nullptr };
        // Material changes, from any thread, taken by the next draw.
        std::mutex materialLock;
        std::vector<MaterialChange> materialChanges;
        std::atomic<bool> materialsChanged{ false };
        std::atomic<std::uint32_t> nextMaterial{ 1 };
        // The attached materials by their texture's address, and every writer by number,
        // which shaders made for a detached material may still name; on the GPU's thread.
        std::unordered_map<bjit::guest::Address, ActiveMaterial> materials;
        std::unordered_map<std::uint32_t, shader::nv2a::MaterialWriter> materialWriters;
        // Target pixels per surface pixel, on the GPU's thread.
        float scale = 1.0f;
        // The open pass's targets and size, in the surfaces' pixels, and its targets' size.
        render::TargetHandle passColor;
        render::TargetHandle passDepth;
        render::Extent passSize;
        render::Extent passTargetSize;
        // The open pass's entries in targets, which stay put as others are added.
        TargetEntry* passColorEntry = nullptr;
        TargetEntry* passDepthEntry = nullptr;
    };
}
