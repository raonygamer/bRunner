#include <runner/nv2a/ShaderCache.hpp>

#include "Log.hpp"

#include <array>
#include <cstring>
#include <iterator>
#include <span>
#include <type_traits>

namespace runner::nv2a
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
            void Put(const Value& value)
            {
                static_assert(std::is_trivially_copyable_v<Value>);
                const auto* raw = reinterpret_cast<const char*>(&value);
                bytes.insert(bytes.end(), raw, raw + sizeof(Value));
            }

            void Put(std::span<const VertexInstruction> instructions)
            {
                Put(static_cast<std::uint32_t>(instructions.size()));
                const auto* raw = reinterpret_cast<const char*>(instructions.data());
                bytes.insert(bytes.end(), raw, raw + instructions.size_bytes());
            }

            // The entry: kind, size, then what was put.
            std::vector<char> Entry(Kind kind) const
            {
                Writer framed;
                framed.Put(kind);
                framed.Put(static_cast<std::uint32_t>(bytes.size()));
                framed.bytes.insert(framed.bytes.end(), bytes.begin(), bytes.end());
                return framed.bytes;
            }

        private:
            std::vector<char> bytes;
        };

        class Reader
        {
        public:
            explicit Reader(std::span<const char> source) :
                bytes(source)
            {
            }

            template <typename Value>
            bool Read(Value& value)
            {
                static_assert(std::is_trivially_copyable_v<Value>);
                if (bytes.size() < sizeof(Value))
                {
                    return false;
                }
                std::memcpy(&value, bytes.data(), sizeof(Value));
                bytes = bytes.subspan(sizeof(Value));
                return true;
            }

            bool Read(std::vector<VertexInstruction>& instructions)
            {
                std::uint32_t count = 0;
                if (!Read(count) || bytes.size() / sizeof(VertexInstruction) < count)
                {
                    return false;
                }
                instructions.resize(count);
                std::memcpy(instructions.data(), bytes.data(), count * sizeof(VertexInstruction));
                bytes = bytes.subspan(count * sizeof(VertexInstruction));
                return true;
            }

            bool IsDone() const noexcept
            {
                return bytes.empty();
            }

        private:
            std::span<const char> bytes;
        };

        std::vector<char> EntryOf(const VertexShaderKey& key)
        {
            Writer writer;
            writer.Put(key.Program);
            writer.Put(key.FlatShading);
            writer.Put(key.Fog);
            writer.Put(key.FogFrom);
            writer.Put(key.TextureMatrices);
            writer.Put(key.ArrayInputs);
            writer.Put(key.Decode);
            writer.Put(std::span<const VertexInstruction>(key.Instructions));
            return writer.Entry(Kind::Vertex);
        }

        bool Read(Reader& reader, VertexShaderKey& key)
        {
            return reader.Read(key.Program) && reader.Read(key.FlatShading) && reader.Read(key.Fog) && reader.Read(key.FogFrom) && reader.Read(key.TextureMatrices) && reader.Read(key.ArrayInputs) && reader.Read(key.Decode) && reader.Read(key.Instructions) && reader.IsDone();
        }

        std::vector<char> EntryOf(const FragmentShaderKey& key)
        {
            Writer writer;
            writer.Put(key);
            return writer.Entry(Kind::Fragment);
        }

        bool Read(Reader& reader, FragmentShaderKey& key)
        {
            return reader.Read(key) && reader.IsDone();
        }
    }

    ShaderCache::ShaderCache(render::Renderer& hostRenderer, std::filesystem::path keyFile) :
        renderer(hostRenderer),
        fallbacks(hostRenderer.GetCapabilities().FallbackShaders),
        file(std::move(keyFile))
    {
        if (fallbacks)
        {
            // The variants most draws need, readied before the first draw: textures in
            // two dimensions, smooth and flat.
            for (const bool flat : { false, true })
            {
                GeneralShader(shader::nv2a::GeneralVertexVariant{ .FlatShading = flat });
                shader::nv2a::GeneralFragmentVariant variant{ .FlatShading = flat };
                variant.Dimensions.fill(shader::nv2a::TextureKind::Normalized2D);
                GeneralShader(variant);
            }
        }
        if (!file.empty())
        {
            Load();
        }
    }

    ShaderCache::~ShaderCache()
    {
        for (const auto& [key, entry] : vertex)
        {
            renderer.DestroyShader(entry.Shader);
        }
        for (const auto& [key, entry] : fragment)
        {
            renderer.DestroyShader(entry.Shader);
        }
        for (const render::ShaderHandle shader : generalVertex)
        {
            renderer.DestroyShader(shader);
        }
        for (const auto& [variant, shader] : generalFragment)
        {
            renderer.DestroyShader(shader);
        }
    }

    render::ShaderHandle ShaderCache::GeneralShader(const shader::nv2a::GeneralVertexVariant& variant)
    {
        render::ShaderHandle& shader = generalVertex[variant.FlatShading ? 1 : 0];
        if (!shader)
        {
            shader = renderer.CreateShader(render::ShaderStage::Vertex, shader::nv2a::WriteGeneralVertexShader(variant));
            if (shader)
            {
                renderer.PrepareFallback(shader);
            }
        }
        return shader;
    }

    render::ShaderHandle ShaderCache::GeneralShader(const shader::nv2a::GeneralFragmentVariant& variant)
    {
        const auto [it, inserted] = generalFragment.try_emplace(shader::nv2a::VariantIndex(variant));
        if (inserted)
        {
            it->second = renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteGeneralFragmentShader(variant));
            if (it->second)
            {
                renderer.PrepareFallback(it->second);
            }
        }
        return it->second;
    }

    ShaderCache::Shaders ShaderCache::ShadersOf(const shader::nv2a::VertexShaderKey& key, const VertexEntry& entry)
    {
        if (!entry.General)
        {
            return { .Specialized = entry.Shader };
        }
        return { entry.Shader, GeneralShader(shader::nv2a::GeneralVariant(key)), std::as_bytes(std::span(entry.General.get(), 1)) };
    }

    ShaderCache::Shaders ShaderCache::ShadersOf(const shader::nv2a::FragmentShaderKey& key, const FragmentEntry& entry)
    {
        if (!entry.General)
        {
            return { .Specialized = entry.Shader };
        }
        return { entry.Shader, GeneralShader(shader::nv2a::GeneralVariant(key)), std::as_bytes(std::span(entry.General.get(), 1)) };
    }

    ShaderCache::Shaders ShaderCache::VertexShader(const VertexShaderKey& key)
    {
        if (lastVertex && lastVertex->first == key)
        {
            return ShadersOf(key, lastVertex->second);
        }
        if (const auto it = vertex.find(key); it != vertex.end())
        {
            lastVertex = &*it;
            return ShadersOf(key, it->second);
        }
        const VertexEntry& entry = MakeVertexShader(key);
        Append(EntryOf(key));
        return ShadersOf(key, entry);
    }

    ShaderCache::Shaders ShaderCache::FragmentShader(const FragmentShaderKey& key)
    {
        if (lastFragment && lastFragment->first == key)
        {
            return ShadersOf(key, lastFragment->second);
        }
        if (const auto it = fragment.find(key); it != fragment.end())
        {
            lastFragment = &*it;
            return ShadersOf(key, it->second);
        }
        const FragmentEntry& entry = MakeFragmentShader(key);
        // Materials are attached as the title runs, by number, so their shaders are not
        // made again before it.
        if (!shader::nv2a::UsesMaterials(key))
        {
            Append(EntryOf(key));
        }
        return ShadersOf(key, entry);
    }

    const ShaderCache::VertexEntry& ShaderCache::MakeVertexShader(const VertexShaderKey& key)
    {
        // Failures are kept too, so that they are not retried at every draw.
        VertexEntry entry{ .Shader = renderer.CreateShader(render::ShaderStage::Vertex, shader::nv2a::TranslateVertexShader(key)) };
        if (!entry.Shader)
        {
            LogLine("nv2a: vertex shader build failed, {} instructions", key.Instructions.size());
        }
        if (fallbacks)
        {
            entry.General = std::make_unique<shader::nv2a::GeneralVertexData>();
            shader::nv2a::FillGeneralData(key, *entry.General);
        }
        lastVertex = &*vertex.emplace(key, std::move(entry)).first;
        return lastVertex->second;
    }

    const ShaderCache::FragmentEntry& ShaderCache::MakeFragmentShader(const FragmentShaderKey& key)
    {
        FragmentEntry entry{ .Shader = renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::TranslateFragmentShader(key, materials)) };
        if (!entry.Shader)
        {
            LogLine("nv2a: fragment shader build failed, {} combiner stages", key.CombinerControl & 0xFF);
        }
        // The general shader has no material's code.
        if (fallbacks && !shader::nv2a::UsesMaterials(key))
        {
            entry.General = std::make_unique<shader::nv2a::GeneralFragmentData>();
            shader::nv2a::FillGeneralData(key, *entry.General);
        }
        lastFragment = &*fragment.emplace(key, std::move(entry)).first;
        return lastFragment->second;
    }

    void ShaderCache::Load()
    {
        std::vector<char> data;
        {
            std::ifstream in(file, std::ios::binary);
            data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        Header header{};
        Reader reader(data);
        // The entries read whole; a file of another layout, or one cut short, keeps what
        // came before.
        std::size_t valid = 0;
        if (reader.Read(header) && header == CacheHeader)
        {
            valid = sizeof(Header);
            while (valid < data.size())
            {
                Reader entry{ std::span<const char>(data).subspan(valid) };
                Kind kind{};
                std::uint32_t size = 0;
                if (!entry.Read(kind) || !entry.Read(size) || data.size() - valid - sizeof(kind) - sizeof(size) < size)
                {
                    break;
                }
                Reader fields{ std::span<const char>(data).subspan(valid + sizeof(kind) + sizeof(size), size) };
                if (kind == Kind::Vertex)
                {
                    VertexShaderKey key;
                    if (!Read(fields, key))
                    {
                        break;
                    }
                    if (!vertex.contains(key))
                    {
                        MakeVertexShader(key);
                    }
                }
                else if (kind == Kind::Fragment)
                {
                    FragmentShaderKey key;
                    if (!Read(fields, key))
                    {
                        break;
                    }
                    if (!fragment.contains(key))
                    {
                        MakeFragmentShader(key);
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
            out.open(file, std::ios::binary | std::ios::app);
        }
        else
        {
            // Started again, with the keys read so far.
            out.open(file, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(CacheHeader.data()), sizeof(CacheHeader));
            out.write(data.data() + std::min(valid, sizeof(Header)), static_cast<std::streamsize>(valid - std::min(valid, sizeof(Header))));
            out.flush();
        }
        if (!vertex.empty() || !fragment.empty())
        {
            LogLine("nv2a: shader cache loaded, {} vertex, {} fragment", vertex.size(), fragment.size());
        }
    }

    void ShaderCache::Append(const std::vector<char>& entry)
    {
        if (!out.is_open())
        {
            return;
        }
        // Written as made, so that a run that ends abruptly keeps its keys.
        out.write(entry.data(), static_cast<std::streamsize>(entry.size()));
        out.flush();
    }
}
