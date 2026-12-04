#pragma once

#include "render/Renderer.hpp"
#include "shader/nv2a/FragmentShaderTranslator.hpp"
#include "shader/nv2a/VertexShaderTranslator.hpp"

#include <filesystem>
#include <fstream>
#include <unordered_map>

namespace blackout::nv2a
{
    // The renderer's shaders for the NV2A state draws used, translated when a draw first
    // needs one and kept, keyed on what changes their code.
    //
    // The keys are kept on disk too, and the shaders of those an earlier run used are
    // made when the cache is: before the title draws, so that the renderer can make what
    // it needs for them ahead of the draws. The keys, not the translations, are kept, so
    // that a newer translator's code replaces an older one's.
    class ShaderCache
    {
    public:
        // file keeps the keys; empty for none.
        explicit ShaderCache(render::Renderer& renderer, std::filesystem::path file = {});
        ~ShaderCache();
        ShaderCache(const ShaderCache&) = delete;
        ShaderCache& operator=(const ShaderCache&) = delete;

        render::ShaderHandle vertexShader(const shader::nv2a::VertexShaderKey& key);
        render::ShaderHandle fragmentShader(const shader::nv2a::FragmentShaderKey& key);

    private:
        render::ShaderHandle makeVertexShader(const shader::nv2a::VertexShaderKey& key);
        render::ShaderHandle makeFragmentShader(const shader::nv2a::FragmentShaderKey& key);
        // Makes the shaders of the keys in the file, and opens it for the keys to come.
        void load();
        void append(const std::vector<char>& entry);

        render::Renderer& m_Renderer;
        std::filesystem::path m_File;
        std::ofstream m_Out;
        std::unordered_map<shader::nv2a::VertexShaderKey, render::ShaderHandle, shader::nv2a::VertexShaderKeyHash> m_Vertex;
        std::unordered_map<shader::nv2a::FragmentShaderKey, render::ShaderHandle, shader::nv2a::FragmentShaderKeyHash> m_Fragment;
    };
}
