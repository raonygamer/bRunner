#include "Check.hpp"
#include "render/null/NullRenderer.hpp"
#include <runner/nv2a/TextureCache.hpp>

namespace runner::tests
{
    namespace
    {
        /// Supplies a single replacement and records cache hits.
        struct Provider final : nv2a::TextureProvider
        {
            unsigned Calls = 0;                                                                 ///< Number of lookups.
            std::uint64_t Previous = 0;                                                         ///< ID the cache still holds.
            std::uint64_t Hash = 0;                                                             ///< Last observed source fingerprint.
            std::shared_ptr<nv2a::TextureImage> Image = std::make_shared<nv2a::TextureImage>(); ///< Supplied mip chain.

            nv2a::TextureChoice Resolve(std::uint32_t, std::uint64_t hash, std::uint64_t current) noexcept override
            {
                ++Calls;
                Previous = current;
                Hash = hash;
                return { 1, current ? nullptr : Image };
            }
        };

        /// Native texture restoration and shared IDs across successive provider lifetimes.
        const TestCase Overrides("Texture providers follow content, registration and mip lifetimes", []
        {
            bjit::guest::Machine machine;
            constexpr auto Base = nv2a::MemoryWatch::PhysicalWindow;
            constexpr auto Size = nv2a::MemoryWatch::PhysicalSize;
            if (machine.ReserveMemory(Base, Base + Size, Size) != Base || !machine.CommitMemory(Base, 4096))
            {
                RUNNER_CHECK(false);
                return;
            }
            nv2a::MemoryWatch watch;
            RUNNER_CHECK(watch.Attach(machine));
            render::Renderer renderer(std::make_unique<render::NullRenderer>(), false);
            nv2a::TextureCache cache(renderer, watch);
            constexpr nv2a::TextureStageState Stage = { .Address = Base, .Format = 0x02210620 };
            RUNNER_CHECK(!cache.FindFingerprint(Stage));
            RUNNER_CHECK(cache.Texture(Stage, 1).Size.Width == 4);
            Provider first, second;
            first.Image->Size = { 2, 2 };
            first.Image->Levels = 2;
            first.Image->Pixels.resize(5);
            RUNNER_CHECK(cache.AddProvider(first));
            RUNNER_CHECK(!cache.AddProvider(second));
            const auto replacement = cache.Texture(Stage, 2);
            RUNNER_CHECK(replacement.OverrideLevels == 2 && replacement.Size.Width == 2);
            const auto source = first.Hash;
            RUNNER_CHECK(cache.FindFingerprint(Stage) == source);
            RUNNER_CHECK(cache.Texture(Stage, 3).Texture == replacement.Texture && first.Calls == 1);
            cache.Invalidate();
            RUNNER_CHECK(cache.Texture(Stage, 4).Texture == replacement.Texture && first.Previous == 1);
            bjit::guest::Store<std::uint32_t>(Base, 123);
            RUNNER_CHECK(cache.Texture(Stage, 5).OverrideLevels == 2 && first.Previous == 0 && first.Hash != source);
            RUNNER_CHECK(cache.FindFingerprint(Stage) == first.Hash);
            cache.RemoveProvider(first);
            RUNNER_CHECK(cache.AddProvider(second));
            second.Image->Size = { 1, 1 };
            RUNNER_CHECK(cache.Texture(Stage, 6).Size.Width == 4 && second.Previous == 0);
            second.Image->Pixels.push_back(0xFFFFFFFF);
            cache.Invalidate();
            RUNNER_CHECK(cache.Texture(Stage, 7).Size.Width == 1);
            second.Image->PixelFormat = render::Format::BC7;
            second.Image->Pixels.resize(4);
            bjit::guest::Store<std::uint32_t>(Base, 44);
            RUNNER_CHECK(cache.Texture(Stage, 8).Size.Width == 4);
            cache.RemoveProvider(second);
            RUNNER_CHECK(cache.Texture(Stage, 9).Size.Width == 4);
        });
    }
}
