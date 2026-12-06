#include <brunner/nv2a/ShaderCache.hpp>

#include "Log.hpp"

#include <array>
#include <cstring>
#include <iterator>
#include <span>
#include <type_traits>

namespace brunner::nv2a
{
    namespace
    {
        using shader::nv2a::FragmentShaderKey;
        using shader::nv2a::VertexInstruction;
        using shader::nv2a::VertexShaderKey;

        // The file starts with these, so that keys of another layout are not read; a change
        // to a key's fields that keeps its size must change the version.
        constexpr std::uint32_t Magic = 0x4B534E42; // BNSK
        constexpr std::uint32_t Version = 2;
        using Header = std::array<std::uint32_t, 4>;
        constexpr Header CacheHeader{ Magic, Version, sizeof(VertexShaderKey), sizeof(FragmentShaderKey) };

        // Each key is its kind, its size and its fields.
        enum class Kind : std::uint8_t
        {
            Vertex,
            Fragment
        };

        static_assert(std::is_trivially_copyable_v<FragmentShaderKey>);
        static_assert(std::is_trivially_copyable_v<VertexInstruction>);

        class Writer
        {
        public:
            template <typename Value>
            void put(const Value& value)
            {
                static_assert(std::is_trivially_copyable_v<Value>);
                const auto* bytes = reinterpret_cast<const char*>(&value);
                m_Bytes.insert(m_Bytes.end(), bytes, bytes + sizeof(Value));
            }

            void put(std::span<const VertexInstruction> instructions)
            {
                put(static_cast<std::uint32_t>(instructions.size()));
                const auto* bytes = reinterpret_cast<const char*>(instructions.data());
                m_Bytes.insert(m_Bytes.end(), bytes, bytes + instructions.size_bytes());
            }

            // The entry: kind, size, then what was put.
            std::vector<char> entry(Kind kind) const
            {
                Writer framed;
                framed.put(kind);
                framed.put(static_cast<std::uint32_t>(m_Bytes.size()));
                framed.m_Bytes.insert(framed.m_Bytes.end(), m_Bytes.begin(), m_Bytes.end());
                return framed.m_Bytes;
            }

        private:
            std::vector<char> m_Bytes;
        };

        class Reader
        {
        public:
            explicit Reader(std::span<const char> bytes) :
                m_Bytes(bytes)
            {
            }

            template <typename Value>
            bool get(Value& value)
            {
                static_assert(std::is_trivially_copyable_v<Value>);
                if (m_Bytes.size() < sizeof(Value))
                {
                    return false;
                }
                std::memcpy(&value, m_Bytes.data(), sizeof(Value));
                m_Bytes = m_Bytes.subspan(sizeof(Value));
                return true;
            }

            bool get(std::vector<VertexInstruction>& instructions)
            {
                std::uint32_t count = 0;
                if (!get(count) || m_Bytes.size() / sizeof(VertexInstruction) < count)
                {
                    return false;
                }
                instructions.resize(count);
                std::memcpy(instructions.data(), m_Bytes.data(), count * sizeof(VertexInstruction));
                m_Bytes = m_Bytes.subspan(count * sizeof(VertexInstruction));
                return true;
            }

            bool done() const noexcept
            {
                return m_Bytes.empty();
            }

        private:
            std::span<const char> m_Bytes;
        };

        std::vector<char> entryOf(const VertexShaderKey& key)
        {
            Writer writer;
            writer.put(key.Program);
            writer.put(key.FlatShading);
            writer.put(key.Fog);
            writer.put(key.FogFrom);
            writer.put(key.TextureMatrices);
            writer.put(key.ArrayInputs);
            writer.put(key.Decode);
            writer.put(std::span<const VertexInstruction>(key.Instructions));
            return writer.entry(Kind::Vertex);
        }

        bool read(Reader& reader, VertexShaderKey& key)
        {
            return reader.get(key.Program) && reader.get(key.FlatShading) && reader.get(key.Fog) && reader.get(key.FogFrom) && reader.get(key.TextureMatrices) && reader.get(key.ArrayInputs) && reader.get(key.Decode) && reader.get(key.Instructions) && reader.done();
        }

        std::vector<char> entryOf(const FragmentShaderKey& key)
        {
            Writer writer;
            writer.put(key);
            return writer.entry(Kind::Fragment);
        }

        bool read(Reader& reader, FragmentShaderKey& key)
        {
            return reader.get(key) && reader.done();
        }
    }

    ShaderCache::ShaderCache(render::Renderer& renderer, std::filesystem::path file) :
        m_Renderer(renderer),
        m_Fallbacks(renderer.capabilities().FallbackShaders),
        m_File(std::move(file))
    {
        if (m_Fallbacks)
        {
            // The variants most draws need, readied before the first draw: textures in
            // two dimensions, smooth and flat.
            for (const bool flat : { false, true })
            {
                generalShader(shader::nv2a::GeneralVertexVariant{ .FlatShading = flat });
                shader::nv2a::GeneralFragmentVariant variant{ .FlatShading = flat };
                variant.Dimensions.fill(shader::nv2a::TextureKind::Normalized2D);
                generalShader(variant);
            }
        }
        if (!m_File.empty())
        {
            load();
        }
    }

    ShaderCache::~ShaderCache()
    {
        for (const auto& [key, entry] : m_Vertex)
        {
            m_Renderer.destroyShader(entry.Shader);
        }
        for (const auto& [key, entry] : m_Fragment)
        {
            m_Renderer.destroyShader(entry.Shader);
        }
        for (const render::ShaderHandle shader : m_GeneralVertex)
        {
            m_Renderer.destroyShader(shader);
        }
        for (const auto& [variant, shader] : m_GeneralFragment)
        {
            m_Renderer.destroyShader(shader);
        }
    }

    render::ShaderHandle ShaderCache::generalShader(const shader::nv2a::GeneralVertexVariant& variant)
    {
        render::ShaderHandle& shader = m_GeneralVertex[variant.FlatShading ? 1 : 0];
        if (!shader)
        {
            shader = m_Renderer.createShader(render::ShaderStage::Vertex, shader::nv2a::writeGeneralVertexShader(variant));
            if (shader)
            {
                m_Renderer.prepareFallback(shader);
            }
        }
        return shader;
    }

    render::ShaderHandle ShaderCache::generalShader(const shader::nv2a::GeneralFragmentVariant& variant)
    {
        const auto [it, inserted] = m_GeneralFragment.try_emplace(shader::nv2a::variantIndex(variant));
        if (inserted)
        {
            it->second = m_Renderer.createShader(render::ShaderStage::Fragment, shader::nv2a::writeGeneralFragmentShader(variant));
            if (it->second)
            {
                m_Renderer.prepareFallback(it->second);
            }
        }
        return it->second;
    }

    ShaderCache::Shaders ShaderCache::shadersOf(const VertexShaderKey& key, const VertexEntry& entry)
    {
        if (!entry.General)
        {
            return { .Specialized = entry.Shader };
        }
        return { entry.Shader, generalShader(shader::nv2a::generalVariant(key)), std::as_bytes(std::span(entry.General.get(), 1)) };
    }

    ShaderCache::Shaders ShaderCache::shadersOf(const FragmentShaderKey& key, const FragmentEntry& entry)
    {
        if (!entry.General)
        {
            return { .Specialized = entry.Shader };
        }
        return { entry.Shader, generalShader(shader::nv2a::generalVariant(key)), std::as_bytes(std::span(entry.General.get(), 1)) };
    }

    ShaderCache::Shaders ShaderCache::vertexShader(const VertexShaderKey& key)
    {
        if (const auto it = m_Vertex.find(key); it != m_Vertex.end())
        {
            return shadersOf(key, it->second);
        }
        const VertexEntry& entry = makeVertexShader(key);
        append(entryOf(key));
        return shadersOf(key, entry);
    }

    ShaderCache::Shaders ShaderCache::fragmentShader(const FragmentShaderKey& key)
    {
        if (const auto it = m_Fragment.find(key); it != m_Fragment.end())
        {
            return shadersOf(key, it->second);
        }
        const FragmentEntry& entry = makeFragmentShader(key);
        // Materials are attached as the title runs, by number, so their shaders are not
        // made again before it.
        if (!shader::nv2a::usesMaterials(key))
        {
            append(entryOf(key));
        }
        return shadersOf(key, entry);
    }

    const ShaderCache::VertexEntry& ShaderCache::makeVertexShader(const VertexShaderKey& key)
    {
        // Failures are kept too, so that they are not retried at every draw.
        VertexEntry entry{ .Shader = m_Renderer.createShader(render::ShaderStage::Vertex, shader::nv2a::translateVertexShader(key)) };
        if (!entry.Shader)
        {
            logLine("nv2a: vertex shader build failed, {} instructions", key.Instructions.size());
        }
        if (m_Fallbacks)
        {
            entry.General = std::make_unique<shader::nv2a::GeneralVertexData>();
            shader::nv2a::fillGeneralData(key, *entry.General);
        }
        return m_Vertex.emplace(key, std::move(entry)).first->second;
    }

    const ShaderCache::FragmentEntry& ShaderCache::makeFragmentShader(const FragmentShaderKey& key)
    {
        FragmentEntry entry{ .Shader = m_Renderer.createShader(render::ShaderStage::Fragment, shader::nv2a::translateFragmentShader(key, m_Materials)) };
        if (!entry.Shader)
        {
            logLine("nv2a: fragment shader build failed, {} combiner stages", key.CombinerControl & 0xFF);
        }
        // The general shader has no material's code.
        if (m_Fallbacks && !shader::nv2a::usesMaterials(key))
        {
            entry.General = std::make_unique<shader::nv2a::GeneralFragmentData>();
            shader::nv2a::fillGeneralData(key, *entry.General);
        }
        return m_Fragment.emplace(key, std::move(entry)).first->second;
    }

    void ShaderCache::load()
    {
        std::vector<char> data;
        {
            std::ifstream in(m_File, std::ios::binary);
            data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        Header header{};
        Reader reader(data);
        // The entries read whole; a file of another layout, or one cut short, keeps what
        // came before.
        std::size_t valid = 0;
        if (reader.get(header) && header == CacheHeader)
        {
            valid = sizeof(Header);
            while (valid < data.size())
            {
                Reader entry{ std::span<const char>(data).subspan(valid) };
                Kind kind{};
                std::uint32_t size = 0;
                if (!entry.get(kind) || !entry.get(size) || data.size() - valid - sizeof(kind) - sizeof(size) < size)
                {
                    break;
                }
                Reader fields{ std::span<const char>(data).subspan(valid + sizeof(kind) + sizeof(size), size) };
                if (kind == Kind::Vertex)
                {
                    VertexShaderKey key;
                    if (!read(fields, key))
                    {
                        break;
                    }
                    if (!m_Vertex.contains(key))
                    {
                        makeVertexShader(key);
                    }
                }
                else if (kind == Kind::Fragment)
                {
                    FragmentShaderKey key;
                    if (!read(fields, key))
                    {
                        break;
                    }
                    if (!m_Fragment.contains(key))
                    {
                        makeFragmentShader(key);
                    }
                }
                else
                {
                    break;
                }
                valid += sizeof(kind) + sizeof(size) + size;
            }
        }
        if (valid == data.size() && valid != 0)
        {
            m_Out.open(m_File, std::ios::binary | std::ios::app);
        }
        else
        {
            // Started again, with the keys read so far.
            m_Out.open(m_File, std::ios::binary | std::ios::trunc);
            m_Out.write(reinterpret_cast<const char*>(CacheHeader.data()), sizeof(CacheHeader));
            m_Out.write(data.data() + std::min(valid, sizeof(Header)), static_cast<std::streamsize>(valid - std::min(valid, sizeof(Header))));
            m_Out.flush();
        }
        if (!m_Vertex.empty() || !m_Fragment.empty())
        {
            logLine("nv2a: shader cache loaded, {} vertex, {} fragment", m_Vertex.size(), m_Fragment.size());
        }
    }

    void ShaderCache::append(const std::vector<char>& entry)
    {
        if (!m_Out.is_open())
        {
            return;
        }
        // Written as made, so that a run that ends abruptly keeps its keys.
        m_Out.write(entry.data(), static_cast<std::streamsize>(entry.size()));
        m_Out.flush();
    }
}
