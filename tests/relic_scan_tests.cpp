#include "core/types.hpp"
#include "core/warnings.hpp"
#include "on_scope_exit.hpp"
#include "parse/source_processing.hpp"
#include "relic/store.hpp"
#include "relic_files.hpp"
#include "rich_context.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace relic = vibe::relic;

using vibe::parse::processSources;
using vibe::parse::SourceProcessingOptions;
using vibe::testing::contextNamed;
using vibe::testing::jsonOf;
using vibe::testing::kRichSource;
using vibe::testing::readFile;
using vibe::testing::relicFiles;
using vibe::testing::storeIn;
using vibe::testing::TempDirectory;
using vibe::testing::writeFile;

std::vector<vibe::SourceFile>
filesOf(std::vector<fs::path> const& paths)
{
    return paths
        | std::views::transform([](fs::path const& path) { return vibe::SourceFile{path}; })
        | std::ranges::to<std::vector>();
}

// A project whose relics live beside it.
class RelicScanTest : public ::testing::Test {
protected:
    TempDirectory fixture_{"vibe_relic"};
    fs::path project_{fixture_.createDir("project")};
    fs::path cache_{fixture_.root() / "cache"};
    fs::path header_{fixture_.createFile("project/a.hpp", kRichSource)};
    fs::path source_{fixture_.createFile("project/a.cpp", "/** Free. */ int own();\n/** */ int bad();\n")};
    fs::path page_{fixture_.createFile("project/guide.md", "# Guide\n\nSee [a](a.cpp).\n")};
    std::vector<vibe::SourceFile> files_{filesOf({header_, source_, page_})};
    SourceProcessingOptions options_{.markdownRoot = project_, .relics = storeIn(cache_)};

    // Replaces the content of every relic, so that an answer shows whether it came from one.
    void
    markRelics() const
    {
        for (auto const& summary : storeIn(cache_).list()) {
            ASSERT_TRUE(summary.key.has_value());
            ASSERT_TRUE(storeIn(cache_).save(*summary.key, contextNamed("::marker"), {}).has_value());
        }
    }

    static bool
    isFromRelic(vibe::Context const& context)
    {
        return context.functions.size() == 1 && context.functions.front().name == "::marker";
    }

    static vibe::Context
    scan(std::vector<vibe::SourceFile> const& files, SourceProcessingOptions const& options)
    {
        auto processed = processSources(files, options);
        EXPECT_TRUE(processed.has_value()) << processed.error();

        return processed.has_value() ? std::move(processed->context) : vibe::Context{};
    }

    [[nodiscard]] vibe::Context
    scan() const
    {
        return scan(files_, options_);
    }

    [[nodiscard]] vibe::Context
    scanWithoutRelics() const
    {
        auto options = options_;
        options.relics.reset();

        return scan(files_, options);
    }
};

TEST_F(RelicScanTest, RepeatsTheWholeResultOfAScan)
{
    auto const expected = jsonOf(scanWithoutRelics());
    EXPECT_FALSE(fs::exists(cache_));

    EXPECT_EQ(jsonOf(scan()), expected);
    ASSERT_EQ(relicFiles(cache_).size(), 1);
    EXPECT_EQ(jsonOf(scan()), expected);

    markRelics();
    EXPECT_TRUE(isFromRelic(scan()));
}

TEST_F(RelicScanTest, RescansAnEditThatKeepsSizeAndModificationTime)
{
    std::ignore = scan();
    markRelics();
    auto const time = fs::last_write_time(source_);
    auto text = readFile(source_);
    text.replace(text.find("own"), 3, "new");

    writeFile(source_, text);
    fs::last_write_time(source_, time);
    auto const edited = scan();
    EXPECT_FALSE(isFromRelic(edited));
    EXPECT_EQ(jsonOf(edited), jsonOf(scanWithoutRelics()));

    // Another file takes the place of the scanned one.
    std::ignore = scan();
    markRelics();
    ASSERT_TRUE(isFromRelic(scan()));
    text.replace(text.find("new"), 3, "two");
    auto const replacement = fixture_.createFile("replacement", text);
    fs::last_write_time(replacement, time);
    fs::rename(replacement, source_);
    auto const replaced = scan();
    EXPECT_FALSE(isFromRelic(replaced));
    EXPECT_EQ(jsonOf(replaced), jsonOf(scanWithoutRelics()));
}

TEST_F(RelicScanTest, AnswersOnlyTheRequestItWasSavedFor)
{
    std::ignore = scan();
    markRelics();

    auto options = options_;
    options.distributeGroupDocs = true;
    EXPECT_FALSE(isFromRelic(scan(files_, options)));
    options = options_;
    options.resolveDocumentation = false;
    EXPECT_FALSE(isFromRelic(scan(files_, options)));
    options = options_;
    options.markdownRoot = fixture_.root();
    EXPECT_FALSE(isFromRelic(scan(files_, options)));

    EXPECT_FALSE(isFromRelic(scan(filesOf({header_, source_}), options_)));
    EXPECT_FALSE(isFromRelic(scan(filesOf({source_, header_, page_}), options_)));
    EXPECT_FALSE(isFromRelic(scan(filesOf({header_, project_ / "." / "a.cpp", page_}), options_)));
    {
        auto const previous = fs::current_path();
        vibe::testing::OnScopeExit const restore{[previous] { fs::current_path(previous); }};
        fs::current_path(project_);
        EXPECT_FALSE(isFromRelic(scan()));
    }

    EXPECT_TRUE(isFromRelic(scan()));
}

TEST_F(RelicScanTest, KeepsLocationsAsTheScanSpellsThem)
{
    for (auto const& path : {source_, project_ / "." / "a.cpp"}) {
        for ([[maybe_unused]] auto const repetition : std::views::iota(0, 2)) {
            auto const context = scan(filesOf({path}), options_);
            ASSERT_FALSE(context.functions.empty());
            EXPECT_EQ(context.functions.front().locations.front().file.native(), path.native());
        }
    }
}

TEST_F(RelicScanTest, RepeatsWarningsInFileOrder)
{
    auto const empty = fixture_.createFile("project/empty.cpp");
    auto const files = filesOf({source_, empty, header_});
    std::ignore = scan(files, options_);
    auto const key = storeIn(cache_).list().front().key;
    ASSERT_TRUE(key.has_value());
    auto const saved = storeIn(cache_).load(*key);
    ASSERT_TRUE(saved.has_value());
    ASSERT_GE(saved->warnings.size(), 2);
    EXPECT_TRUE(saved->warnings[0].contains("a.cpp:2:1")) << saved->warnings[0];
    EXPECT_TRUE(saved->warnings[1].contains("empty.cpp")) << saved->warnings[1];

    // Scanning warns on pool threads, so what this thread records was repeated from the relic.
    std::vector<std::string> repeated;
    {
        vibe::core::WarningRecorder const recorder(repeated);
        std::ignore = scan(files, options_);
    }
    EXPECT_EQ(repeated, saved->warnings);
}

TEST_F(RelicScanTest, KeepsTreesOfTheChosenFiles)
{
    options_.keepTree = [&](fs::path const& path) { return path != header_; };
    auto const first = processSources(files_, options_);
    ASSERT_TRUE(first.has_value()) << first.error();
    markRelics();

    auto const second = processSources(files_, options_);
    ASSERT_TRUE(second.has_value()) << second.error();
    EXPECT_TRUE(isFromRelic(second->context));
    ASSERT_EQ(first->files.size(), 1);
    ASSERT_EQ(second->files.size(), 1);
    EXPECT_EQ(second->files.front().path, source_);
    EXPECT_EQ(second->files.front().source, first->files.front().source);
    EXPECT_EQ(second->files.front().tree->rootNode().string(), first->files.front().tree->rootNode().string());
}

TEST_F(RelicScanTest, NeverPairsASavedContextWithTreesOfNewerText)
{
    std::ignore = scan();
    markRelics();
    auto const text = readFile(source_);
    options_.keepTree = [&](fs::path const& path) {
        // The relic was already chosen when the scan asks for trees.
        if (path == source_)
            writeFile(source_, "int edited_meanwhile();\n");

        return path == source_;
    };

    auto const processed = processSources(files_, options_);
    ASSERT_TRUE(processed.has_value()) << processed.error();
    EXPECT_TRUE(isFromRelic(processed->context));
    ASSERT_EQ(processed->files.size(), 1);
    EXPECT_EQ(processed->files.front().source, text);

    options_.keepTree = nullptr;
    EXPECT_FALSE(isFromRelic(scan()));
}

TEST_F(RelicScanTest, SavesTheTextThatWasScannedWhenAFileChangesMeanwhile)
{
    auto const text = readFile(source_);
    auto const expected = jsonOf(scanWithoutRelics());
    options_.keepTree = [&](fs::path const& path) {
        if (path == source_)
            writeFile(source_, "int edited_meanwhile();\n");

        return false;
    };
    EXPECT_EQ(jsonOf(scan()), expected);
    ASSERT_EQ(relicFiles(cache_).size(), 1);
    markRelics();

    options_.keepTree = nullptr;
    auto const edited = scan();
    EXPECT_FALSE(isFromRelic(edited));
    EXPECT_TRUE(std::ranges::contains(edited.functions, "::edited_meanwhile", &vibe::Function::name));

    writeFile(source_, text);
    EXPECT_EQ(jsonOf(scan()), expected);
}

TEST_F(RelicScanTest, RecognizesFilesOfANewCheckout)
{
    std::ignore = scan();
    markRelics();
    for (auto const& path : {header_, source_, page_}) {
        auto const text = readFile(path);
        fs::remove(path);
        writeFile(path, text);
        fs::last_write_time(path, fs::last_write_time(path) + std::chrono::hours(1));
    }

    EXPECT_TRUE(isFromRelic(scan()));
}

TEST_F(RelicScanTest, SavesNothingForFilesOutsideTheProject)
{
    options_.relics = relic::Store(fs::canonical(project_), cache_);
    std::ignore = scan();
    EXPECT_EQ(relicFiles(cache_).size(), 1);
    ASSERT_TRUE(storeIn(cache_).purge().has_value());

    auto const outside = fixture_.createFile("outside.cpp", "int outside();\n");
    fs::create_symlink(outside, project_ / "link.cpp");
    for (auto const& path : {outside, project_ / "link.cpp"}) {
        std::ignore = scan(filesOf({source_, path}), options_);
        EXPECT_TRUE(relicFiles(cache_).empty()) << path;
    }
}

TEST_F(RelicScanTest, ReportsFailuresAsAScanWithoutRelicsDoes)
{
    std::ignore = scan();
    auto const missing = filesOf({source_, project_ / "missing.cpp"});
    EXPECT_FALSE(processSources(missing, options_).has_value());

    fs::remove(source_);
    EXPECT_FALSE(processSources(files_, options_).has_value());
    EXPECT_EQ(relicFiles(cache_).size(), 1);
}

TEST_F(RelicScanTest, RescansWhenTheRelicIsDamaged)
{
    auto const expected = jsonOf(scan());
    ASSERT_EQ(relicFiles(cache_).size(), 1);
    auto const path = relicFiles(cache_).front();
    auto const intact = readFile(path);
    auto const key = storeIn(cache_).list().front().key;
    ASSERT_TRUE(key.has_value());

    auto const isUsable = [&](std::string_view content) {
        writeFile(path, content);
        return storeIn(cache_).load(*key).has_value();
    };
    ASSERT_TRUE(isUsable(intact));

    // The prefix completely, then samples; every byte belongs to a checksum.
    for (auto at = 0uz; at < intact.size(); at += at < 64 ? 1 : 211) {
        auto damaged = intact;
        damaged[at] = static_cast<char>(damaged[at] ^ 0x10);
        EXPECT_FALSE(isUsable(damaged)) << "byte " << at;
    }

    for (auto size = 0uz; size < intact.size(); size += size < 64 ? 1 : 997)
        EXPECT_FALSE(isUsable(std::string_view(intact).substr(0, size))) << "size " << size;

    EXPECT_FALSE(isUsable(intact + "x"));
    EXPECT_FALSE(storeIn(cache_).list().front().key.has_value());
    EXPECT_EQ(jsonOf(scan()), expected);
    EXPECT_EQ(readFile(path).size(), intact.size());

    fs::remove(path);
    fs::create_directories(path / "directory");
    EXPECT_EQ(jsonOf(scan()), expected);
}

TEST_F(RelicScanTest, ScansWithoutACacheThatCannotBeWritten)
{
    if (::geteuid() == 0)
        GTEST_SKIP() << "root ignores permissions";

    fs::create_directory(cache_);
    fs::permissions(cache_, fs::perms::owner_read | fs::perms::owner_exec);
    EXPECT_EQ(jsonOf(scan()), jsonOf(scanWithoutRelics()));
    fs::permissions(cache_, fs::perms::owner_all);
    EXPECT_TRUE(fs::is_empty(cache_));

    writeFile(fixture_.root() / "file", "in the way");
    options_.relics = storeIn(fixture_.root() / "file");
    EXPECT_EQ(jsonOf(scan()), jsonOf(scanWithoutRelics()));
}

}  // namespace
