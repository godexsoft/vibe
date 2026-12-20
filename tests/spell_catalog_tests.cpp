#include "app/spell_catalog.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace vibe::testing {
namespace {

namespace fs = std::filesystem;

class SpellCatalogTest : public ::testing::Test {
protected:
    fs::path root_ = fs::temp_directory_path() / "vibe_spell_catalog_test";
    fs::path project_ = root_ / "project";
    fs::path home_ = root_ / "home";

    void
    SetUp() override
    {
        fs::remove_all(root_);
        fs::create_directories(project_);
        fs::create_directories(home_);
    }

    void
    TearDown() override
    {
        fs::remove_all(root_);
    }

    static fs::path
    write(fs::path const& path, std::string const& text = "-- A spell.\nreturn true\n")
    {
        fs::create_directories(path.parent_path());
        std::ofstream(path) << text;

        return path;
    }

    [[nodiscard]] spells::UserDirectories
    user() const
    {
        return {.home = home_, .configHome = std::nullopt};
    }
};

TEST_F(SpellCatalogTest, SearchesTheRootBeforeTheUserDirectories)
{
    auto const directories = spells::searchDirectories(project_, user());
    EXPECT_EQ(
        directories,
        (std::vector<fs::path>{
            project_ / "spells",
            project_ / ".spells",
            home_ / ".config" / "vibe" / "spells",
            home_ / ".vibe" / "spells",
        })
    );
}

TEST_F(SpellCatalogTest, UsesTheConfigurationHomeAndSkipsUnknownDirectories)
{
    auto const config = root_ / "config";
    EXPECT_EQ(
        spells::searchDirectories(project_, {.home = home_, .configHome = config}),
        (std::vector<fs::path>{
            project_ / "spells",
            project_ / ".spells",
            config / "vibe" / "spells",
            home_ / ".vibe" / "spells",
        })
    );
    EXPECT_EQ(
        spells::searchDirectories(project_, {}), (std::vector<fs::path>{project_ / "spells", project_ / ".spells"})
    );
}

TEST_F(SpellCatalogTest, KeepsTheCurrentDirectoryRelativeAndSearchesADirectoryOnce)
{
    auto const relative = spells::searchDirectories(".", {});
    EXPECT_EQ(relative, (std::vector<fs::path>{"spells", ".spells"}));

    fs::create_directories(home_ / ".vibe" / "spells");
    auto const directories = spells::searchDirectories(home_ / ".vibe", user());
    EXPECT_EQ(std::ranges::count(directories, home_ / ".vibe" / "spells"), 1);
}

TEST_F(SpellCatalogTest, FindsTheNearestSpellOfAName)
{
    auto const directories = spells::searchDirectories(project_, user());
    auto const global = write(home_ / ".vibe" / "spells" / "report.lua");
    EXPECT_EQ(spells::find("report", directories), global);

    auto const configured = write(home_ / ".config" / "vibe" / "spells" / "report.lua");
    EXPECT_EQ(spells::find("report", directories), configured);

    auto const hidden = write(project_ / ".spells" / "report.lua");
    EXPECT_EQ(spells::find("report", directories), hidden);

    auto const local = write(project_ / "spells" / "report.lua");
    EXPECT_EQ(spells::find("report", directories), local);

    EXPECT_FALSE(spells::find("missing", directories).has_value());
}

TEST_F(SpellCatalogTest, ListsEachNameOnceWithTheFilesItHides)
{
    auto const directories = spells::searchDirectories(project_, user());
    auto const local = write(project_ / "spells" / "report.lua");
    auto const global = write(home_ / ".vibe" / "spells" / "report.lua");
    auto const audit = write(home_ / ".config" / "vibe" / "spells" / "audit.lua");
    write(project_ / "spells" / "lib" / "helpers.lua");
    write(project_ / "spells" / "notes.txt");
    write(project_ / "spells" / "bad name.lua");

    auto const entries = spells::list(directories);
    ASSERT_EQ(entries.size(), 2);
    EXPECT_EQ(entries[0].name, "audit");
    EXPECT_EQ(entries[0].path, audit);
    EXPECT_TRUE(entries[0].shadowed.empty());
    EXPECT_EQ(entries[1].name, "report");
    EXPECT_EQ(entries[1].path, local);
    EXPECT_EQ(entries[1].shadowed, std::vector<fs::path>{global});
}

TEST_F(SpellCatalogTest, SummarizesASpellByItsFirstCommentLine)
{
    EXPECT_EQ(spells::summary(write(project_ / "a.lua", "-- Lists the things.  \n-- More.\n")), "Lists the things.");
    EXPECT_EQ(spells::summary(write(project_ / "b.lua", "--- Dashes and spaces\n")), "Dashes and spaces");
    EXPECT_EQ(spells::summary(write(project_ / "c.lua", "return true\n-- Late comment\n")), "");
    EXPECT_EQ(spells::summary(write(project_ / "d.lua", "--\n")), "");
    EXPECT_EQ(spells::summary(project_ / "missing.lua"), "");
}

TEST_F(SpellCatalogTest, AcceptsOnlyPlainSpellNames)
{
    EXPECT_TRUE(spells::isValidName("xml-doc"));
    EXPECT_TRUE(spells::isValidName("lint_doc2"));
    EXPECT_FALSE(spells::isValidName(""));
    EXPECT_FALSE(spells::isValidName("../escape"));
    EXPECT_FALSE(spells::isValidName("a b"));
}

TEST_F(SpellCatalogTest, DisplaysPathsUnderTheHomeDirectoryFromTilde)
{
    spells::UserDirectories const user{.home = home_};
    std::vector<fs::path> const directories{"spells", home_ / ".vibe" / "spells"};

    EXPECT_EQ(spells::displayPath(home_ / "a.lua", user), (fs::path("~") / "a.lua").string());
    EXPECT_EQ(spells::displayPath(project_ / "a.lua", user), (project_ / "a.lua").string());
    EXPECT_EQ(spells::displayDirectories(directories, user), "spells/, ~/.vibe/spells/");
    EXPECT_EQ(spells::displayPath(home_ / "a.lua", {}), (home_ / "a.lua").string());
}

}  // namespace
}  // namespace vibe::testing
