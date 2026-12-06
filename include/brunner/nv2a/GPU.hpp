#pragma once

#include <brunner/Export.hpp>

#include <brunner/nv2a/IndexBounds.hpp>
#include <brunner/nv2a/Kelvin.hpp>
#include <brunner/nv2a/MemoryWatch.hpp>
#include <brunner/nv2a/MethodDecoder.hpp>
#include <brunner/nv2a/PrimitiveAssembly.hpp>
#include <brunner/nv2a/ShaderCache.hpp>
#include <brunner/nv2a/Surface.hpp>
#include <brunner/nv2a/TargetResampling.hpp>
#include <brunner/nv2a/TextureCache.hpp>
#include <brunner/nv2a/TextureMaterial.hpp>
#include <brunner/nv2a/VertexCache.hpp>
#include <brunner/render/Renderer.hpp>
#include <brunner/shader/nv2a/ShaderInterface.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace brunner::nv2a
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
    class BRUNNER_API GPU final : public MethodSink
    {
    public:
        static constexpr std::uint32_t GammaEntries = 256;

        // cacheDirectory keeps what the layer caches between runs; empty for nothing.
        explicit GPU(render::Renderer& renderer, const std::filesystem::path& cacheDirectory = {});
        ~GPU();
        GPU(const GPU&) = delete;
        GPU& operator=(const GPU&) = delete;

        render::Renderer& renderer() noexcept
        {
            return m_Renderer;
        }

        const Kelvin& kelvin() const noexcept
        {
            return m_Kelvin;
        }

        // Starts tracking the title's writes to the memory the layer copies, once the kernel
        // has reserved it, so that copies are made again only when it changes. Without, the
        // layer checks textures by their contents and streams vertices.
        void watchWrites(bjit::Recompiler& recompiler)
        {
            m_Watch.attach(recompiler);
        }

        // Applies methods the title's Direct3D library wrote. Returns the words used; see
        // decodeMethods.
        DecodeResult execute(std::span<const std::uint32_t> words);

        void method(std::uint32_t subchannel, std::uint32_t method, std::uint32_t value) override;

        // Binds the surfaces later draws and clears render into, ending the pass when they
        // change. Either may be absent. The Direct3D replacement decides them, as it
        // decides what is rendered where; the surface methods the library pushes are its
        // view of the hardware and are not read.
        void setSurfaces(const ColorSurface& color, const ZetaSurface& zeta);

        // The surface the next present shows, which passes into it are marked as drawing,
        // and its size: the title's own display resolution, which the render height scales
        // the title's surfaces against.
        void setBackBuffer(bjit::Address address, render::Extent size) noexcept
        {
            m_BackBuffer = address;
            m_BackBufferSize = size;
        }

        // Whether the title draws its interface now, over the finished scene: what it then
        // draws into the back buffer without depth or stencil is drawn at the interface's
        // resolution, the scene beneath taken into a target of that size, and shown so.
        void setInterface(bool drawing) noexcept
        {
            m_Interface = drawing;
        }

        void clear(const ClearRequest& request);
        // Draws the Direct3D replacement records without methods, as a primitive of
        // NV097_DRAW_ARRAYS, NV097_ARRAY_ELEMENT16 or NV097_INLINE_ARRAY between
        // NV097_SET_BEGIN_END would: count vertices of the arrays from first; the arrays'
        // vertices elements name; or vertices packed as inline arrays are, each enabled
        // attribute in order. The spans are read before the call returns.
        void drawArrays(Primitive primitive, std::uint32_t first, std::uint32_t count);
        void drawElements(Primitive primitive, std::span<const std::uint16_t> elements);
        void drawInline(Primitive primitive, std::span<const std::byte> vertices);
        // The display's gamma ramp, which maps each channel of what present shows. It
        // starts as the identity.
        void setGammaRamp(std::span<const std::uint8_t, GammaEntries> red, std::span<const std::uint8_t, GammaEntries> green, std::span<const std::uint8_t, GammaEntries> blue);
        // Ends the frame, showing source through the gamma ramp.
        void present(const ColorSurface& source);

        // The height, in pixels, that the title's surfaces are rendered at for the surface
        // it presents, every other surface scaled the same; 0 renders them at their own
        // size. Taken at the next present, which makes the surfaces anew at the new scale.
        // From any thread.
        void setRenderHeight(std::uint32_t pixels) noexcept
        {
            m_RenderHeight.store(pixels, std::memory_order_relaxed);
        }

        // The size the interface is drawn at: the picture's on the display, at the display's
        // aspect; zero, or no larger than the scene's, draws it with the scene. From the
        // next time the interface begins on, from any thread.
        void setInterfaceSize(render::Extent size) noexcept
        {
            m_InterfaceSize.store(std::uint64_t{ size.Width } << 32 | size.Height, std::memory_order_relaxed);
        }

        // What decides, for each draw sampling a color target rendered above the title's
        // resolution, whether its taps average a box of the target; none samples once, as
        // the title does. From the next draw on, from any thread.
        void setTargetResampling(TargetResampling policy) noexcept
        {
            m_TargetResampling.store(policy, std::memory_order_relaxed);
        }

        // Attaches a material, from any thread: from the next draw on, draws that sample its
        // texture as 2D read through it. Returns its number, never 0 and never given again;
        // 0, attaching nothing, without a writer or texels.
        std::uint32_t attachMaterial(TextureMaterial material);
        // Detaches a material, from the next draw on, from any thread.
        void detachMaterial(std::uint32_t material);
        // What a material's writer reads as its parameters, from the next draw on, from any
        // thread. They start at zero.
        void setMaterialParameters(std::uint32_t material, MaterialParameters parameters);

    private:
        struct MaterialChange
        {
            std::uint32_t Number = 0;
            // Attaches it; otherwise sets its parameters, or detaches it without.
            std::optional<TextureMaterial> Attach;
            std::optional<MaterialParameters> Parameters;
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
            bjit::Address Address;
            std::uint32_t Width;
            std::uint32_t Height;
            std::uint32_t Format;

            friend bool operator==(const TargetKey&, const TargetKey&) = default;
        };

        struct BRUNNER_API TargetKeyHash
        {
            std::size_t operator()(const TargetKey& key) const noexcept;
        };

        struct TargetEntry
        {
            render::TargetHandle Handle;
            // Handle's size in pixels.
            render::Extent Size;
            // When the title last drew into the target, as m_WriteOrder counts: of a color
            // and a zeta target over the same memory, the one written later holds it.
            std::uint64_t Written = 0;
            // The back buffer's other target, at the interface's size while Handle is at the
            // scene's, or the other way, and its size; Interface while Handle is the
            // interface's.
            render::TargetHandle Other = {};
            render::Extent OtherSize = {};
            bool Interface = false;
            // A zeta target's stencil, where a clear left all of it one value since.
            std::optional<std::uint8_t> Stencil = {};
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

        render::TargetHandle colorTarget(const ColorSurface& surface);
        render::TargetHandle zetaTarget(const ZetaSurface& surface);
        render::TargetHandle target(const TargetKey& key, render::Format format);
        // A color target holding what the title drew into the memory at address, for a
        // texture over it: drawn as colors, or as a Z24S8 surface, whose depth is then
        // converted into colors; depth tells which.
        const TargetKey* surfaceAt(bjit::Address address, bool& depth);
        // Draws source, a color or Z24S8 target of size, into destination as the other,
        // outside any pass. False where the renderer cannot.
        bool convertSurface(render::TargetHandle source, render::TargetHandle destination, render::Extent size, bool toDepth);
        // Opens a pass into the current surfaces, first converting into the zeta target what
        // the title drew into its memory as colors.
        void beginPass();
        // The interface's own depth and stencil for the open pass's interface target, made
        // at its size; stencil, where it must first be cleared to the surface's stencil.
        // Nothing where it cannot hold the surface's stencil.
        render::TargetHandle interfaceZeta(std::optional<std::uint8_t>& stencil);
        // Whether the interface's own stencil can stand in for the zeta surface's.
        bool interfaceStencil() const;
        // Clears the zeta surface's target, leaving the interface where it stands.
        void clearZeta(const ClearRequest& request);
        // Whether area, in the surfaces' pixels, covers the whole zeta surface.
        bool coversZeta(const render::Rect& area) const noexcept;
        // Notes a clear of the zeta surface's stencil, of the whole surface or not.
        void noteStencilClear(TargetEntry& zeta, bool whole, std::uint8_t value);
        // Before a draw or clear: draws into the back buffer go to its interface's target
        // while the interface draws without depth or stencil, and to its own otherwise.
        // What it holds is taken into the other, unless whole is drawn over.
        void selectDensity(bool usesDepth, bool whole);
        // Draws source, of size, into destination, of destinationSize, stretched, outside
        // any pass. False where the renderer cannot.
        bool resample(render::TargetHandle source, render::TargetHandle destination, render::Extent destinationSize);
        // Destroys the targets and their interface's.
        void dropTargets();
        // Notes the open pass's color and depth targets as written.
        void noteWrites(bool color, bool depth);
        void clearFromMethods();

        void beginPrimitive(Primitive primitive);
        void endPrimitive();
        void addImmediateVertex();
        // Records the primitive gathered since the begin.
        void draw();
        // Takes the material changes asked for since the last draw.
        void takeMaterials();
        // Fills the call's textures and the fragment shader key's texture kinds.
        void bindTextures(render::DrawCall& call, shader::nv2a::FragmentShaderKey& key, shader::nv2a::FragmentConstants& constants);
        // Lays a box of taps out for stage, which samples a color target of source's size
        // other than the one drawn into, where the resampling policy asks for one.
        void resampleTarget(std::uint32_t stage, render::Extent source, shader::nv2a::FragmentShaderKey& key, shader::nv2a::FragmentConstants& constants) const;
        void fillState(render::DrawCall& call) const;
        // Draws source through the gamma ramp into the display target, returning it, or
        // nothing where the renderer cannot.
        render::TargetHandle applyGamma(render::TargetHandle source, render::Extent size);
        shader::nv2a::FragmentShaderKey fragmentKey() const;
        void fillFragmentConstants(shader::nv2a::FragmentConstants& constants) const;
        void fillVertexConstants(shader::nv2a::VertexConstants& constants) const;

        render::Renderer& m_Renderer;
        Kelvin m_Kelvin;
        ShaderCache m_Shaders;
        MemoryWatch m_Watch;
        TextureCache m_Textures;
        VertexCache m_Vertices;
        ColorSurface m_Color;
        ZetaSurface m_Zeta;
        bjit::Address m_BackBuffer = 0;
        render::Extent m_BackBufferSize;
        std::unordered_map<TargetKey, TargetEntry, TargetKeyHash> m_Targets;
        std::uint64_t m_WriteOrder = 0;
        bool m_ReportedSubchannel = false;

        // The primitive being gathered.
        Primitive m_Primitive = Primitive::None;
        VertexSource m_Source = VertexSource::None;
        std::vector<ArrayRange> m_Ranges;
        std::vector<std::uint32_t> m_Elements;
        IndexBounds m_ElementBounds;
        std::vector<std::uint32_t> m_InlineWords;
        // Inline vertices drawInline gives, read in place of the words.
        std::span<const std::byte> m_InlineVertices;
        std::vector<Kelvin::Vector> m_ImmediateVertices;

        // Scratch kept between draws, so that draws do not allocate.
        std::vector<std::uint32_t> m_Sequence;
        std::vector<std::uint32_t> m_Indices;
        shader::nv2a::VertexConstants m_VertexConstants{};
        shader::nv2a::FragmentConstants m_FragmentConstants{};
        std::uint64_t m_VertexConstantsVersion = 0;
        std::uint64_t m_PassGeneration = 1;
        // The gamma ramp's texels, blue, green, red and alpha as BGRA8 lays them out, and
        // what draws through it, made when a ramp other than the identity is first shown.
        std::array<std::uint8_t, GammaEntries * 4> m_GammaTexels{};
        bool m_GammaIdentity = true;
        bool m_GammaChanged = false;
        bool m_GammaFailed = false;
        render::TextureHandle m_GammaTexture;
        render::ShaderHandle m_DisplayVertexShader;
        render::ShaderHandle m_GammaFragmentShader;
        render::TargetHandle m_DisplayTarget;
        render::Extent m_DisplaySize;
        // The interface's resampling shader, made when it is first drawn at its own size.
        render::ShaderHandle m_CopyShader;
        bool m_InterfaceFailed = false;
        bool m_Interface = false;
        // The back buffers the interface's targets stand in for.
        std::uint32_t m_StandingIn = 0;
        // The interface's own depth and stencil, so that its masks are drawn at its size:
        // for the zeta surface at m_InterfaceZetaFor, whose stencil it holds while
        // m_InterfaceStencil; m_InterfaceStencilAhead once the interface changed it.
        render::TargetHandle m_InterfaceZeta;
        render::Extent m_InterfaceZetaSize;
        bjit::Address m_InterfaceZetaFor = 0;
        bool m_InterfaceStencil = false;
        bool m_InterfaceStencilAhead = false;
        bool m_ReportedStencilBehind = false;
        // Wanted, from any thread: the width above the height.
        std::atomic<std::uint64_t> m_InterfaceSize{ 0 };
        // The surface conversions' shaders, made at the first conversion.
        render::ShaderHandle m_DepthToColorShader;
        render::ShaderHandle m_ColorToDepthShader;
        bool m_ConversionFailed = false;
        // The size a surface of size is rendered at, at m_Scale.
        render::Extent scaled(render::Extent size) const noexcept;
        // An area of the open pass's surfaces, in its targets' pixels: its edges rounded as
        // sizes are, so that what covers a surface covers its target.
        render::Rect scaledArea(const render::Rect& area) const noexcept;
        // Takes the render height asked for, at a present: a new scale drops the targets,
        // which are made again at it as they are drawn into.
        void rescale();

        // Wanted, from any thread; taken by present.
        std::atomic<std::uint32_t> m_RenderHeight{ 0 };
        std::atomic<TargetResampling> m_TargetResampling{ nullptr };
        // Material changes, from any thread, taken by the next draw.
        std::mutex m_MaterialLock;
        std::vector<MaterialChange> m_MaterialChanges;
        std::atomic<bool> m_MaterialsChanged{ false };
        std::atomic<std::uint32_t> m_NextMaterial{ 1 };
        // The attached materials by their texture's address, and every writer by number,
        // which shaders made for a detached material may still name; on the GPU's thread.
        std::unordered_map<bjit::Address, ActiveMaterial> m_Materials;
        std::unordered_map<std::uint32_t, shader::nv2a::MaterialWriter> m_MaterialWriters;
        // Target pixels per surface pixel, on the GPU's thread.
        float m_Scale = 1.0f;
        // The open pass's targets and size, in the surfaces' pixels, and its targets' size.
        render::TargetHandle m_PassColor;
        render::TargetHandle m_PassDepth;
        render::Extent m_PassSize;
        render::Extent m_PassTargetSize;
        // The open pass's entries in m_Targets, which stay put as others are added.
        TargetEntry* m_PassColorEntry = nullptr;
        TargetEntry* m_PassDepthEntry = nullptr;
    };
}
