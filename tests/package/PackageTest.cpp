#include "Fixture.hpp"
#include "TemporaryDirectory.hpp"

#include <runner/package/Archive.hpp>
#include <runner/package/Input.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <future>
#include <stdexcept>
#include <string>
#include <utility>

namespace runner::tests
{
    namespace
    {
        namespace fs = std::filesystem;

        using fixture::Write;
        using fixture::Zip;

        /// Exercises unaligned reads, backward seeks and end-relative access.
        /// @param file Entry to check.
        /// @param bytes Original uncompressed contents.
        /// @return True on exact reads and rejection of out-of-range seeks.
        bool CheckStream(const package::Path& file, const std::string& bytes)
        {
            package::Input input(file, std::ios::ate);
            if (!input || input.tellg() != static_cast<std::streamoff>(bytes.size()))
                return false;
            std::array<char, 10247> sample;
            for (const auto start : { 0, 100001, 8191, 8192, 7, 125 })
            {
                input.seekg(start).read(sample.data(), sample.size());
                if (!input || bytes.compare(start, sample.size(), sample.data(), sample.size()) != 0)
                    return false;
            }
            input.seekg(-5, std::ios::end);
            std::string tail(std::istreambuf_iterator<char>(input), {});
            if (tail != bytes.substr(bytes.size() - 5))
                return false;
            input.seekg(0);
            std::string whole(bytes.size(), '\0');
            input.read(whole.data(), static_cast<std::streamsize>(whole.size()));
            if (!input || whole != bytes)
                return false;
            input.seekg(-1, std::ios::beg);
            return input.fail();
        }

        /// A mod can inspect a directory and impose a budget using only the public SDK.
        const TestCase ArchiveDirectory("Archive entries and shared read budgets are available to SDK clients", []
        {
            bkrnl::tests::TemporaryDirectory temporary;
            const auto file = temporary.GetPath() / "sample.bmod";
            Write(file, Zip({ { "mod.json", "{}" }, { "assets/sample", "abc" } }, 0));
            package::Archive::Budget budget;
            const package::Archive directory(file, budget);
            const auto* entry = directory.Find("assets/sample");
            RUNNER_CHECK(entry && !entry->Deflated && entry->Size == 3);
            RUNNER_CHECK(budget.Bytes == package::DefaultArchiveLimit - 5);
            RUNNER_CHECK(directory.GetChildren("assets").size() == 1);
        });

        /// Both compression levels at each nesting layer must support independent cursors.
        const TestCase PackageReads("Nested package ranges and seekable streams", []
        {
            bkrnl::tests::TemporaryDirectory temporary;
            const auto& root = temporary.GetPath();
            std::string bytes(147631, '\0');
            for (std::size_t i = 0; i < bytes.size(); ++i)
                bytes[i] = static_cast<char>((i * i + i / 11) % 229);
            Write(root / "loose", bytes);
            RUNNER_CHECK(CheckStream(root / "loose", bytes));
            for (int inner : { 0, 6 })
            {
                const auto mod = Zip({ { "mod.json", "{}" }, { "assets/data.bin", bytes }, { "assets/empty", "" } }, inner);
                for (int outer : { 0, 6 })
                {
                    const auto pack = root / "example.BPACK";
                    const auto image = Zip({ { "nested/one.bmod", mod } }, outer);
                    Write(pack, image);
                    const auto mods = package::Open(pack, true);
                    RUNNER_CHECK(mods.size() == 1);
                    const auto& folder = mods.at(0);
                    RUNNER_CHECK(folder.IsDirectory() && folder.IsArchived() && folder.GetSource() == pack);
                    RUNNER_CHECK(folder.GetChildren().size() == 2);
                    RUNNER_CHECK((folder / "assets").GetChildren().size() == 2);
                    RUNNER_CHECK((folder / "assets/empty").IsFile());
                    RUNNER_CHECK(!package::Input(folder / "nonexistent"));
                    auto member = folder / "assets/data.bin";
                    const auto range = member.GetRange();
                    RUNNER_CHECK(range.has_value() == (!inner && !outer));
                    if (range)
                    {
                        RUNNER_CHECK(range->Size == bytes.size() && range->File == pack);
                        RUNNER_CHECK(image.substr(range->Offset, range->Size) == bytes);
                    }
                    auto check = std::async(std::launch::async, [&]
                    {
                        return CheckStream(member, bytes);
                    });
                    RUNNER_CHECK(CheckStream(member, bytes));
                    RUNNER_CHECK(check.get());
                    const auto copy = root / "copy";
                    member.CopyTo(copy);
                    RUNNER_CHECK(CheckStream(copy, bytes));
                    bool refused = false;
                    try
                    {
                        (folder / "assets/empty").CopyTo(copy);
                    }
                    catch (const std::runtime_error&)
                    {
                        refused = true;
                    }
                    RUNNER_CHECK(refused && fs::file_size(copy) == bytes.size());
                    fs::remove(copy);
                    (folder / "assets/empty").CopyTo(copy);
                    RUNNER_CHECK(fs::file_size(copy) == 0);
                    fs::remove(copy);
                }
            }
        });

        /// A damaged member should be rejected on import without decoding it during discovery.
        const TestCase PackageValidation("Package validation rejects unsafe or damaged archives", []
        {
            bkrnl::tests::TemporaryDirectory temporary;
            const auto file = temporary.GetPath() / "sample.bmod";
            const auto rejects = [&](const std::string& bytes)
            {
                Write(file, bytes);
                try
                {
                    package::Open(file, true);
                    return false;
                }
                catch (const std::runtime_error&)
                {
                    return true;
                }
            };
            for (const char* bad : { "../x", "a/../x", "a\\..\\x", "c:/abs", "dir/nul.txt", "CON", "name." })
                RUNNER_CHECK(rejects(Zip({ { bad, "x" } }, 0)));
            RUNNER_CHECK(rejects(Zip({ { "assets/a", "x" }, { "assets", "y" } }, 0)));
            RUNNER_CHECK(rejects(Zip({ { "MOD.JSON", "x" }, { "mod.json", "y" } }, 6)));
            RUNNER_CHECK(rejects("invalid"));
            auto image = Zip({ { "mod.json", "{}" }, { "data", "stored-test" } }, 0);
            image.at(image.find("stored-test")) ^= 1;
            RUNNER_CHECK(rejects(image));
            const auto indexed = package::Open(file);
            RUNNER_CHECK(indexed.size() == 1 && (indexed.front() / "mod.json").GetSize() == 2);
            const auto target = temporary.GetPath() / "data";
            bool refused = false;
            try
            {
                (indexed.front() / "data").CopyTo(target);
            }
            catch (const std::runtime_error&)
            {
                refused = true;
            }
            RUNNER_CHECK(refused && !fs::exists(target));
        });
    }
}
