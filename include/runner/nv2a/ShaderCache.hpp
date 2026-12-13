#pragma once

#include <runner/Export.hpp>

#include <runner/render/Renderer.hpp>
#include <runner/shader/nv2a/FragmentShaderTranslator.hpp>
#include <runner/shader/nv2a/GeneralShaders.hpp>
#include <runner/shader/nv2a/VertexShaderTranslator.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>

namespace runner::nv2a
{
    /// Retains translated shaders by the NV2A state that determines generated code.
    ///
    /// Draws translate a new key once. An optional disk file stores keys so the current translator can rebuild
    /// shaders from earlier runs before the first draw. When supported, a general shader can use per-key data
    /// while the renderer prepares specialized code.
    ///
    /// @note Serialize cache access on the GPU thread. The cache owns the returned handles and fallback data.
    class RUNNER_API ShaderCache
    {
    public:
        /// Specialized shader and optional general variant for one stage of a draw.
        struct Shaders
        {
            render::ShaderHandle Specialized;  ///< Shader translated for the exact key, empty on build failure.
            render::ShaderHandle General = {}; ///< General variant if the key supports fallback and creation succeeded.
            /// Borrowed bytes for the general shader, valid until cache destruction.
            std::span<const std::byte> GeneralData = {};
        };

        /// Prepares common fallback variants when supported and restores saved shader keys.
        ///
        /// @param hostRenderer Renderer that outlives all cached shader handles.
        /// @param keyFile Persistent key file, empty to keep only the in-memory cache.
        explicit ShaderCache(render::Renderer& hostRenderer, std::filesystem::path keyFile = {});
        /// Releases specialized and general shaders through the renderer.
        ~ShaderCache();
        /// Keeps shader handles and fallback storage under one owner.
        ShaderCache(const ShaderCache&) = delete;
        /// Prevents replacement of a live cache and its borrowed data.
        ShaderCache& operator=(const ShaderCache&) = delete;

        /// Installs the material writer lookup before translating any material-dependent fragment shader.
        ///
        /// @param lookup Resolver retained for future translations.
        void SetMaterials(shader::nv2a::MaterialLookup lookup)
        {
            materials = std::move(lookup);
        }

        /// Finds or translates the vertex program and records a new key for future runs.
        ///
        /// @param key Vertex program or fixed-function state affecting generated code.
        /// @return Cache-owned shader handles and data, with an empty specialized handle on failure.
        Shaders VertexShader(const shader::nv2a::VertexShaderKey& key);
        /// Finds or translates the fragment shader for a draw.
        ///
        /// Keys containing runtime material numbers stay in memory only and cannot use a general shader.
        ///
        /// @param key Texture and combiner state affecting generated code.
        /// @return Cache-owned handles and data, with an empty specialized handle on failure.
        Shaders FragmentShader(const shader::nv2a::FragmentShaderKey& key);

    private:
        /// Translation result retained for one vertex key, including failures.
        struct VertexEntry
        {
            render::ShaderHandle Shader; ///< Specialized vertex shader, empty if creation failed.
            /// Vertex program data interpreted by the fallback shader when supported.
            std::unique_ptr<shader::nv2a::GeneralVertexData> General = {};
        };

        /// Translation result retained for one fragment key, including failures.
        struct FragmentEntry
        {
            render::ShaderHandle Shader; ///< Specialized fragment shader, empty if creation failed.
            /// Combiner and stage data for the general shader, absent for material keys.
            std::unique_ptr<shader::nv2a::GeneralFragmentData> General = {};
        };

        /// Selects the general vertex variant for a cached translation.
        ///
        /// @param key Key selecting the shading variant.
        /// @param entry Corresponding cached vertex translation.
        /// @return Specialized shader and any matching fallback with borrowed parameter bytes.
        Shaders ShadersOf(const shader::nv2a::VertexShaderKey& key, const VertexEntry& entry);
        /// Selects the general fragment variant for a cached translation.
        ///
        /// @param key Key selecting the texture and shading variant.
        /// @param entry Corresponding cached fragment translation.
        /// @return Specialized shader and any matching fallback with borrowed parameter bytes.
        Shaders ShadersOf(const shader::nv2a::FragmentShaderKey& key, const FragmentEntry& entry);
        /// Translates a new vertex key and prepares fallback data when supported.
        ///
        /// @param key Previously unseen vertex shader key.
        /// @return Entry stored until cache destruction, retaining creation failures to avoid retries at every
        ///         draw.
        const VertexEntry& MakeVertexShader(const shader::nv2a::VertexShaderKey& key);
        /// Translates a new fragment key with the current material lookup.
        ///
        /// @param key Previously unseen fragment shader key.
        /// @return Entry stored until cache destruction, including any failed creation.
        const FragmentEntry& MakeFragmentShader(const shader::nv2a::FragmentShaderKey& key);
        /// Retrieves or prepares a general vertex shader for the renderer.
        ///
        /// @param variant Variant selecting smooth or flat shading.
        /// @return Cached handle or an empty handle on creation failure.
        render::ShaderHandle GeneralShader(const shader::nv2a::GeneralVertexVariant& variant);
        /// Retrieves or prepares a general fragment shader for the renderer.
        ///
        /// @param variant Variant specifying shading and texture dimensions.
        /// @return Cached handle or an empty handle on creation failure.
        render::ShaderHandle GeneralShader(const shader::nv2a::GeneralFragmentVariant& variant);
        /// Rebuilds shaders from the valid prefix of the key file and opens it for further entries.
        ///
        /// An incompatible header starts a fresh file. A truncated or malformed entry preserves earlier valid
        /// keys.
        void Load();
        /// Appends and flushes one shader key if the disk stream is open.
        ///
        /// @param entry Serialized record including kind and payload length.
        void Append(const std::vector<char>& entry);

        render::Renderer& renderer;             ///< Renderer responsible for creating and retiring shaders.
        shader::nv2a::MaterialLookup materials; ///< Resolves numbers of runtime materials to their shader writers.
        bool fallbacks = false;                 ///< Whether the renderer can prepare general fallback shaders.
        std::filesystem::path file;             ///< Path of the optional file of translation keys.
        std::ofstream out;                      ///< Stream for appending new records as shaders are requested.
        /// Specialized vertex shaders indexed by program and vertex state.
        std::unordered_map<shader::nv2a::VertexShaderKey, VertexEntry, shader::nv2a::VertexShaderKeyHash> vertex;
        /// Specialized fragment shaders indexed by texture and combiner state.
        std::unordered_map<shader::nv2a::FragmentShaderKey, FragmentEntry, shader::nv2a::FragmentShaderKeyHash> fragment;
        /// Last vertex lookup. Map entries survive rehashing and live until cache destruction.
        const decltype(vertex)::value_type* lastVertex = nullptr;
        /// Last fragment lookup, independent of changes to the vertex program.
        const decltype(fragment)::value_type* lastFragment = nullptr;
        /// General vertex variants indexed by the flat shading flag.
        std::array<render::ShaderHandle, 2> generalVertex{};
        /// General fragment variants keyed by the translator's VariantIndex.
        std::unordered_map<std::uint32_t, render::ShaderHandle> generalFragment;
    };
}
