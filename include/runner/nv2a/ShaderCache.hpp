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
    class RUNNER_API ShaderCache
    {
    public:
        // A specialized shader, and where the renderer has them, its general stand-in and
        // the stand-in's data.
        struct Shaders
        {
            render::ShaderHandle Specialized;
            render::ShaderHandle General = {};
            std::span<const std::byte> GeneralData = {};
        };

        // keyFile keeps the keys; empty for none.
        explicit ShaderCache(render::Renderer& hostRenderer, std::filesystem::path keyFile = {});
        ~ShaderCache();
        ShaderCache(const ShaderCache&) = delete;
        ShaderCache& operator=(const ShaderCache&) = delete;

        // Where fragment shaders' texture materials' writers are found, from the first
        // shader made on.
        void SetMaterials(shader::nv2a::MaterialLookup lookup)
        {
            materials = std::move(lookup);
        }

        Shaders VertexShader(const shader::nv2a::VertexShaderKey& key);
        Shaders FragmentShader(const shader::nv2a::FragmentShaderKey& key);

    private:
        struct VertexEntry
        {
            render::ShaderHandle Shader;
            std::unique_ptr<shader::nv2a::GeneralVertexData> General = {};
        };

        struct FragmentEntry
        {
            render::ShaderHandle Shader;
            std::unique_ptr<shader::nv2a::GeneralFragmentData> General = {};
        };

        Shaders ShadersOf(const shader::nv2a::VertexShaderKey& key, const VertexEntry& entry);
        Shaders ShadersOf(const shader::nv2a::FragmentShaderKey& key, const FragmentEntry& entry);
        const VertexEntry& MakeVertexShader(const shader::nv2a::VertexShaderKey& key);
        const FragmentEntry& MakeFragmentShader(const shader::nv2a::FragmentShaderKey& key);
        // The general shaders of a variant, made and readied on first use.
        render::ShaderHandle GeneralShader(const shader::nv2a::GeneralVertexVariant& variant);
        render::ShaderHandle GeneralShader(const shader::nv2a::GeneralFragmentVariant& variant);
        // Makes the shaders of the keys in the file, and opens it for the keys to come.
        void Load();
        void Append(const std::vector<char>& entry);

        render::Renderer& renderer;
        shader::nv2a::MaterialLookup materials;
        bool fallbacks = false;
        std::filesystem::path file;
        std::ofstream out;
        std::unordered_map<shader::nv2a::VertexShaderKey, VertexEntry, shader::nv2a::VertexShaderKeyHash> vertex;
        std::unordered_map<shader::nv2a::FragmentShaderKey, FragmentEntry, shader::nv2a::FragmentShaderKeyHash> fragment;
        /// Last vertex lookup. Map entries survive rehashing and live until cache destruction.
        const decltype(vertex)::value_type* lastVertex = nullptr;
        /// Last fragment lookup, independent of changes to the vertex program.
        const decltype(fragment)::value_type* lastFragment = nullptr;
        // General shaders by variant: flat shading for vertex shaders, VariantIndex for
        // fragment shaders.
        std::array<render::ShaderHandle, 2> generalVertex{};
        std::unordered_map<std::uint32_t, render::ShaderHandle> generalFragment;
    };
}
