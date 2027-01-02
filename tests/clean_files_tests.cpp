#include "analysis/clean_files.hpp"
#include "analysis/project.hpp"
#include "core/types.hpp"
#include "relic/store.hpp"
#include "relic_files.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace relic = vibe::relic;

using vibe::analysis::CheckedFiles;
using vibe::analysis::findUnchecked;
using vibe::analysis::Project;
using vibe::analysis::rememberClean;
using vibe::testing::readFile;
using vibe::testing::TempDirectory;
using vibe::testing::writeFile;

using Names = std::vector<std::string>;

class CleanFilesTest : public ::testing::Test {
protected:
    TempDirectory fixture_{"vibe_clean"};
    fs::path root_{fs::canonical(fixture_.createDir("project"))};
    fs::path cache_{fixture_.root() / "cache"};
    fs::path box_{root_ / "box.hpp"};
    fs::path user_{root_ / "user.cpp"};
    fs::path other_{root_ / "other.cpp"};

    void
    SetUp() override
    {
        writeFile(box_, "struct Box { int size(); };\n");
        writeFile(user_, "int count(Box box) { return box.size(); }\n");
        writeFile(other_, "int one() { return 1; }\n");
    }

    [[nodiscard]] std::shared_ptr<Project>
    load(std::optional<fs::path> const& root = std::nullopt) const
    {
        auto const directory = root.value_or(root_);
        Project::Options options;
        options.relics = relic::Store(directory, cache_);
        auto project = Project::load(
            {
                vibe::SourceFile{directory / "box.hpp"},
                vibe::SourceFile{directory / "other.cpp"},
                vibe::SourceFile{directory / "user.cpp"},
            },
            options
        );
        EXPECT_TRUE(project.has_value());

        return *project;
    }

    static CheckedFiles
    everyFile(Project const& project, std::string check, bool usesDeclarations = false)
    {
        return {.check = std::move(check), .files = project.inputs(), .usesDeclarations = usesDeclarations};
    }

    // The files that a check of single files and one that uses declarations have to check.
    static std::vector<Names>
    unchecked(Project& project)
    {
        auto const found = findUnchecked(project, {everyFile(project, "text"), everyFile(project, "types", true)});
        EXPECT_TRUE(found.has_value());
        auto const namesOf = [](std::vector<fs::path> const& files) {
            return files
                | std::views::transform([](fs::path const& file) { return file.filename().string(); })
                | std::ranges::to<Names>();
        };

        return found.value_or(std::vector<std::vector<fs::path>>{})
            | std::views::transform(namesOf)
            | std::ranges::to<std::vector>();
    }

    static void
    rememberAll(Project& project)
    {
        ASSERT_TRUE(rememberClean(project, {everyFile(project, "text"), everyFile(project, "types", true)})
                        .has_value());
    }
};

TEST_F(CleanFilesTest, RemembersFilesForLaterRuns)
{
    auto const all = Names{"box.hpp", "other.cpp", "user.cpp"};
    EXPECT_EQ(unchecked(*load()), (std::vector{all, all}));
    rememberAll(*load());
    EXPECT_EQ(unchecked(*load()), (std::vector<Names>{{}, {}}));

    auto const project = load();
    auto const unknown = findUnchecked(*project, {everyFile(*project, "text2"), everyFile(*project, "text", true)});
    ASSERT_TRUE(unknown.has_value());
    EXPECT_EQ(unknown->front(), project->inputs()) << "another check, or the same with other settings";
    EXPECT_EQ(unknown->back(), project->inputs()) << "the mark did not count declarations";
}

TEST_F(CleanFilesTest, ChecksChangedAndAffectedFilesAgain)
{
    rememberAll(*load());

    writeFile(other_, "int one() { return 2; }\n");
    EXPECT_EQ(unchecked(*load()), (std::vector<Names>{{"other.cpp"}, {"other.cpp"}}));

    writeFile(box_, "struct Box { long size(); };\n");
    EXPECT_EQ(unchecked(*load()), (std::vector<Names>{{"box.hpp", "other.cpp"}, {"box.hpp", "other.cpp", "user.cpp"}}));

    // Marks are not tied to the last run, so going back needs nothing.
    rememberAll(*load());
    writeFile(box_, "struct Box { int size(); };\n");
    writeFile(other_, "int one() { return 1; }\n");
    EXPECT_EQ(unchecked(*load()), (std::vector<Names>{{}, {}}));
}

TEST_F(CleanFilesTest, NoticesNewAndRenamedFiles)
{
    rememberAll(*load());

    auto const project = load();
    auto const copy = root_ / "copy.cpp";
    writeFile(copy, readFile(other_));
    auto const found = findUnchecked(*project, {{.check = "text", .files = {copy, other_, root_ / "missing.cpp"}}});
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(found->front(), (std::vector{copy, root_ / "missing.cpp"}));
}

TEST_F(CleanFilesTest, WorksForAnotherCheckout)
{
    rememberAll(*load());

    auto const checkout = fixture_.root() / "checkout";
    fs::copy(root_, checkout);
    EXPECT_EQ(unchecked(*load(fs::canonical(checkout))), (std::vector<Names>{{}, {}}));
}

TEST_F(CleanFilesTest, ChecksEverythingWithoutUsableMarks)
{
    auto const all = Names{"box.hpp", "other.cpp", "user.cpp"};
    rememberAll(*load());

    auto const marks = cache_ / "known.marks";
    auto const intact = readFile(marks);
    for (auto const& damaged : {std::string{}, intact.substr(0, intact.size() - 1), "x" + intact, intact + "x"}) {
        writeFile(marks, damaged);
        EXPECT_EQ(unchecked(*load()), (std::vector{all, all}));
    }

    auto flipped = intact;
    flipped.back() = static_cast<char>(flipped.back() ^ 1);
    writeFile(marks, flipped);
    EXPECT_EQ(unchecked(*load()), (std::vector{all, all}));

    rememberAll(*load());
    ASSERT_TRUE(relic::Store(root_, cache_).purge().has_value());
    EXPECT_FALSE(fs::exists(cache_));
}

TEST_F(CleanFilesTest, NeedsRelics)
{
    auto const project = Project::load({vibe::SourceFile{other_}}, {});
    ASSERT_TRUE(project.has_value());
    EXPECT_FALSE(findUnchecked(**project, {everyFile(**project, "text")}).has_value());
    EXPECT_FALSE(rememberClean(**project, {everyFile(**project, "text")}).has_value());
}

}  // namespace
