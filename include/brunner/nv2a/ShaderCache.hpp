#pragma once

#include <brunner/Export.hpp>

#include <brunner/render/Renderer.hpp>
#include <brunner/shader/nv2a/FragmentShaderTranslator.hpp>
#include <brunner/shader/nv2a/GeneralShaders.hpp>
#include <brunner/shader/nv2a/VertexShaderTranslator.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>

namespace brunner::nv2a
{
    // The renderer's shaders for the NV2A state draws used, translated when a draw first
    // needs one and kept, keyed on what changes their code.
    //
    // The keys are kept on disk too, and the shaders of those an earlier run used are
    // made when the cache is: before the title draws, so that the renderer can make what
    // it needs for them ahead of the draws. The keys, not the translations, are kept, so
    // that a newer translator's code replaces an older one's.
    //
    // Where the renderer has fallback shaders, each shader comes with the general shader
    // that stands in for it and the data that general shader reads in place of its code.
    class BRUNNER_API ShaderCache
    {
    public:
        // A specialized shader, and where the renderer has them, its general stand-in and
        // the stand-in's data.
        struct Shaders
        {
            render::ShaderHandle Specialized;
            render::ShaderHandle General;
            std::span<const std::byte> GeneralData;
        };

        // file keeps the keys; empty for none.
        explicit ShaderCache(render::Renderer& renderer, std::filesystem::path file = {});
        ~ShaderCache();
        ShaderCache(const ShaderCache&) = delete;
        ShaderCache& operator=(const ShaderCache&) = delete;

        // Where fragment shaders' texture materials' writers are found, from the first
        // shader made on.
        void setMaterials(shader::nv2a::MaterialLookup materials)
        {
            m_Materials = std::move(materials);
        }

        Shaders vertexShader(const shader::nv2a::VertexShaderKey& key);
        Shaders fragmentShader(const shader::nv2a::FragmentShaderKey& key);

    private:
        struct VertexEntry
        {
            render::ShaderHandle Shader;
            std::unique_ptr<shader::nv2a::GeneralVertexData> General;
        };

        struct FragmentEntry
        {
            render::ShaderHandle Shader;
            std::unique_ptr<shader::nv2a::GeneralFragmentData> General;
        };

        Shaders shadersOf(const shader::nv2a::VertexShaderKey& key, const VertexEntry& entry);
        Shaders shadersOf(const shader::nv2a::FragmentShaderKey& key, const FragmentEntry& entry);
        const VertexEntry& makeVertexShader(const shader::nv2a::VertexShaderKey& key);
        const FragmentEntry& makeFragmentShader(const shader::nv2a::FragmentShaderKey& key);
        // The general shaders of a variant, made and readied on first use.
        render::ShaderHandle generalShader(const shader::nv2a::GeneralVertexVariant& variant);
        render::ShaderHandle generalShader(const shader::nv2a::GeneralFragmentVariant& variant);
        // Makes the shaders of the keys in the file, and opens it for the keys to come.
        void load();
        void append(const std::vector<char>& entry);

        render::Renderer& m_Renderer;
        shader::nv2a::MaterialLookup m_Materials;
        bool m_Fallbacks = false;
        std::filesystem::path m_File;
        std::ofstream m_Out;
        std::unordered_map<shader::nv2a::VertexShaderKey, VertexEntry, shader::nv2a::VertexShaderKeyHash> m_Vertex;
        std::unordered_map<shader::nv2a::FragmentShaderKey, FragmentEntry, shader::nv2a::FragmentShaderKeyHash> m_Fragment;
        // General shaders by variant: flat shading for vertex shaders, variantIndex for
        // fragment shaders.
        std::array<render::ShaderHandle, 2> m_GeneralVertex{};
        std::unordered_map<std::uint32_t, render::ShaderHandle> m_GeneralFragment;
    };
}
