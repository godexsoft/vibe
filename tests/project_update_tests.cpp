#include "analysis/project.hpp"
#include "core/types.hpp"
#include "relic/store.hpp"
#include "relic_files.hpp"
#include "render/serialization.hpp"  // IWYU pragma: keep
#include "temp_directory.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

using vibe::analysis::Project;
using vibe::testing::storeIn;
using vibe::testing::TempDirectory;

// File times only identify content that is older than the steps the file system clock advances in.

constexpr auto kBox = "namespace api { struct Box { int size() const; void clear(); }; }\n";
constexpr auto kUser = "#include \"box.hpp\"\nint count(api::Box const& box) { return box.size(); }\n";

// Every entry can be the content of any file, so files redeclare, complete, and document each other.
constexpr auto kSources = std::to_array<std::string_view>({
    "namespace api { class Box; class Lid; }\n",
    "/** @brief A box. @see api::Lid */\nnamespace api { class Box { public: int size() const; int count_{}; }; }\n",
    "namespace api { class Box { public: long size() const; }; class Lid : public Box {}; }\n",
    "#include \"f1.hpp\"\n/** @brief The size. @return Units. */\nint api::Box::size() const { return count_; }\n",
    "namespace api {\n/** @name Moves @{ */\n/** @brief Moves. */\nvoid left();\nvoid right();\n/** @} */\n}\n",
    "/** @defgroup shapes Shapes\n * @brief All shapes. */\n/** @ingroup shapes\n * @brief A dot. */\nstruct Dot {};\n",
    "template <class T> struct Holder { T value; };\nusing Dots = Holder<struct Dot>;\nenum class Way { Up, Down };\n",
    "namespace api { void left() { right(); } void right() { left(); } }\n#define TWICE(x) ((x) + (x))\n",
    "/** @file\n * @brief See #api::Box and left(). */\nnamespace { int hidden; }\nextern int shown;\n",
    "",
});

constexpr auto kPages = std::to_array<std::string_view>({
    "",
    "# First {#first}\n\nSee api::Box and @ref second.\n",
    "# Second {#second}\n\n@subpage first\n\nCalls left().\n",
    "@defgroup shapes Better shapes\n",
});

std::vector<vibe::SourceFile>
filesOf(std::vector<fs::path> const& paths)
{
    return paths
        | std::views::transform([](fs::path const& path) { return vibe::SourceFile{path}; })
        | std::ranges::to<std::vector>();
}

std::string const&
nameOfPath(fs::path const& path)
{
    return path.native();
}

std::string
jsonOf(Project const& project)
{
    return inja::json(project.context()).dump();
}

std::vector<std::string>
namesOf(std::vector<fs::path> const& paths)
{
    return paths
        | std::views::transform([](fs::path const& path) { return path.filename().string(); })
        | std::ranges::to<std::vector>();
}

class ProjectUpdateTest : public ::testing::Test {
protected:
    TempDirectory directory_{"vibe_project_update_test"};
    Project::Options options_{.markdownRoot = directory_.root(), .keepTree = [](fs::path const&) { return true; }};
    fs::path box_ = directory_.createFile("box.hpp", kBox);
    fs::path user_ = directory_.createFile("user.cpp", kUser);

    [[nodiscard]] std::shared_ptr<Project>
    load(std::vector<fs::path> const& paths) const
    {
        auto project = Project::load(filesOf(paths), options_);
        EXPECT_TRUE(project.has_value()) << project.error();

        return project.value_or(nullptr);
    }

    /**
     * @brief Loads both files and makes the scan that later updates compare with.
     */
    [[nodiscard]] std::shared_ptr<Project>
    loadLive() const
    {
        auto primed = load({box_, user_})->update({});
        EXPECT_TRUE(primed.has_value()) << primed.error();

        return primed->project;
    }
};

}  // namespace

TEST_F(ProjectUpdateTest, AnswersLikeANewProjectAfterAnyChange)
{
    static constexpr auto kSeeds = 6u;
    static constexpr auto kSteps = 40uz;
    static constexpr auto kFiles = 9uz;
    static constexpr auto kPageEvery = 4uz;
    static constexpr auto kEditsPerStep = 3uz;

    auto const nameOf = [](std::size_t index) {
        static constexpr auto kExtensions = std::to_array<std::string_view>({"md", "hpp", "cpp", "hpp"});

        return std::format("f{}.{}", index, kExtensions[index % kPageEvery]);
    };
    for (auto const seed : std::views::iota(0u, kSeeds)) {
        SCOPED_TRACE(std::format("seed {}", seed));
        std::mt19937 random(seed);
        auto const below = [&](std::size_t limit) {
            return std::uniform_int_distribution<std::size_t>(0, limit - 1)(random);
        };
        options_.distributeGroupDocs = seed % 2 == 0;
        options_.resolveDocumentation = seed % 3 != 0;

        for (auto const index : std::views::iota(0uz, kFiles))
            fs::remove(directory_.root() / nameOf(index));

        // Half of the runs start with a list that is not sorted.
        auto present = seed % 2 == 0 ? std::vector{box_} : std::vector{user_, box_};
        auto project = load(present);
        for (auto const step : std::views::iota(0uz, kSteps)) {
            SCOPED_TRACE(std::format("step {}", step));
            std::vector<fs::path> touched;
            for ([[maybe_unused]] auto const edit : std::views::iota(0uz, 1 + below(kEditsPerStep))) {
                auto const index = below(kFiles);
                auto const path = directory_.root() / nameOf(index);
                touched.push_back(path);
                if (below(4) == 0) {
                    fs::remove(path);
                    continue;
                }

                auto const source =
                    index % kPageEvery == 0 ? kPages[below(kPages.size())] : kSources[below(kSources.size())];
                directory_.createFile(nameOf(index), std::string(source));
            }

            // New files follow the known ones in the order they were named, unless the files are sorted.
            auto const isSorted = std::ranges::is_sorted(project->inputs(), {}, nameOfPath);
            std::erase_if(present, [](fs::path const& path) { return !fs::exists(path); });
            std::ranges::copy_if(touched, std::back_inserter(present), [&](fs::path const& path) {
                return fs::exists(path) && !std::ranges::contains(present, path);
            });

            if (isSorted)
                std::ranges::sort(present, {}, nameOfPath);

            auto update = project->update(touched);
            ASSERT_TRUE(update.has_value()) << update.error();
            if (update->project != nullptr)
                project = update->project;

            ASSERT_EQ(project->inputs(), present);
            ASSERT_EQ(jsonOf(*project), jsonOf(*load(present)));
        }
    }
}

TEST_F(ProjectUpdateTest, ReportsOnlyRealChanges)
{
    auto const project = loadLive();
    auto const same = project->update({box_, user_});
    ASSERT_TRUE(same.has_value());
    EXPECT_EQ(same->project, nullptr);
    EXPECT_TRUE(same->changed.empty());
    EXPECT_TRUE(same->removed.empty());
    EXPECT_FALSE(same->declarationsChanged);

    // An unknown path that does not exist is no change either.
    auto const unknown = project->update({directory_.root() / "missing.hpp"});
    ASSERT_TRUE(unknown.has_value());
    EXPECT_EQ(unknown->project, nullptr);
    EXPECT_TRUE(unknown->removed.empty());

    directory_.createFile("box.hpp", std::string(kBox) + "struct Lid {};\n");
    auto const lid = directory_.createFile("lid.hpp", "struct Other {};\n");
    fs::remove(user_);
    auto const update = project->update({user_, box_, lid});
    ASSERT_TRUE(update.has_value()) << update.error();
    EXPECT_EQ(namesOf(update->changed), (std::vector<std::string>{"box.hpp", "lid.hpp"}));
    EXPECT_EQ(namesOf(update->removed), std::vector<std::string>{"user.cpp"});
    EXPECT_TRUE(update->declarationsChanged);
    ASSERT_NE(update->project, nullptr);
    EXPECT_EQ(update->project->inputs(), (std::vector<fs::path>{box_, lid}));
}

TEST_F(ProjectUpdateTest, NamesFilesAsTheProjectDoes)
{
    auto const project = loadLive();
    directory_.createFile("box.hpp", "struct Lid {};\n");
    auto const spelled = directory_.root() / "." / "nowhere" / ".." / "box.hpp";
    auto const update = project->update({spelled, box_});
    ASSERT_TRUE(update.has_value());
    EXPECT_EQ(update->changed, std::vector<fs::path>{box_});
    EXPECT_EQ(update->project->inputs(), (std::vector<fs::path>{box_, user_}));
}

TEST_F(ProjectUpdateTest, FirstUpdateReportsTheNamedFiles)
{
    // The project may come from a relic, which cannot tell what one file declared before.
    auto const project = load({box_, user_});
    directory_.createFile("user.cpp", std::string(kUser) + "// Done.\n");
    auto const update = project->update({user_});
    ASSERT_TRUE(update.has_value());
    EXPECT_EQ(update->changed, std::vector<fs::path>{user_});
    EXPECT_FALSE(update->declarationsChanged);
}

TEST_F(ProjectUpdateTest, FirstUpdateNoticesDeclarationsThatChangedSinceLoading)
{
    auto const project = load({box_, user_});
    directory_.createFile("box.hpp", "struct Lid {};\n");
    auto const update = project->update({});
    ASSERT_TRUE(update.has_value());
    EXPECT_TRUE(update->changed.empty());
    EXPECT_TRUE(update->declarationsChanged);
    EXPECT_EQ(jsonOf(*update->project), jsonOf(*load({box_, user_})));
}

TEST_F(ProjectUpdateTest, TellsWhetherDeclarationsChanged)
{
    struct Case {
        std::string_view name;
        std::string_view before;
        std::string_view after;
        bool isChange;
    };
    static constexpr auto kCases = std::to_array<Case>({
        {.name = "comment", .before = "int one();\n", .after = "// Hi.\n\nint one();\n", .isChange = false},
        {.name = "documentation",
         .before = "int one();\n",
         .after = "/** @brief One. */\nint one();\n",
         .isChange = true},
        {.name = "documented body",
         .before = "/** @brief One. */\nint one() { return 1; }\n",
         .after = "\n/** @brief One. */\nint one() { return 2; }\n",
         .isChange = false},
        {.name = "body",
         .before = "int two();\nint one() { return 1; }\n",
         .after = "int two();\nint one()\n{\n    return two();\n}\n",
         .isChange = false},
        {.name = "return type", .before = "int one();\n", .after = "long one();\n", .isChange = true},
        {.name = "parameter", .before = "int one(int a);\n", .after = "int one(long a);\n", .isChange = true},
        {.name = "new member", .before = "struct Lid {};\n", .after = "struct Lid { int size; };\n", .isChange = true},
        {.name = "removed member",
         .before = "struct Lid { int a; int b; };\n",
         .after = "struct Lid { int a; };\n",
         .isChange = true},
        {.name = "base", .before = "struct Lid {};\n", .after = "struct Lid : Dot {};\n", .isChange = true},
        {.name = "alias", .before = "using Way = int;\n", .after = "using Way = long;\n", .isChange = true},
        {.name = "enumerator",
         .before = "enum class Way { Up };\n",
         .after = "enum class Way { Up, Down };\n",
         .isChange = true},
        {.name = "nothing left", .before = "int one();\n", .after = "", .isChange = true},
    });

    for (auto const& [name, before, after, isChange] : kCases) {
        SCOPED_TRACE(name);
        directory_.createFile("box.hpp", std::string(before));
        auto const project = loadLive();
        directory_.createFile("box.hpp", std::string(after));
        auto const update = project->update({box_});
        ASSERT_TRUE(update.has_value()) << update.error();
        EXPECT_EQ(update->changed, std::vector<fs::path>{box_});
        EXPECT_EQ(update->declarationsChanged, isChange);
    }
}

TEST_F(ProjectUpdateTest, NoticesDocumentationThatShowsAnotherFile)
{
    static constexpr auto kSnippet = "int demo()\n{{\n    {}\n    return {};\n    {}\n}}\n";
    static constexpr auto kMarker = "//! [part]";

    directory_.createFile("box.hpp", "/**\n * @brief Runs.\n *\n * @snippet user.cpp part\n */\nvoid run();\n");
    directory_.createFile("user.cpp", std::format(kSnippet, kMarker, 1, kMarker));
    auto const project = loadLive();
    directory_.createFile("user.cpp", std::format(kSnippet, kMarker, 2, kMarker));
    auto const edited = project->update({user_});
    ASSERT_TRUE(edited.has_value()) << edited.error();
    EXPECT_TRUE(edited->declarationsChanged) << "the shown code changed";

    directory_.createFile("user.cpp", std::format(kSnippet, "", 2, ""));
    auto const unmarked = edited->project->update({user_});
    ASSERT_TRUE(unmarked.has_value()) << unmarked.error();
    EXPECT_TRUE(unmarked->declarationsChanged) << "the shown code is gone";
}

TEST_F(ProjectUpdateTest, KeepsTreesOfUnchangedFilesOnly)
{
    auto const project = loadLive();
    auto const oldBox = (*project->file(box_))->tree;
    auto const oldUser = (*project->file(user_))->tree;
    directory_.createFile("box.hpp", "struct Lid {};\n");
    auto const update = project->update({box_});
    ASSERT_TRUE(update.has_value());

    auto const updated = update->project;
    EXPECT_EQ((*updated->file(user_))->tree, oldUser);
    EXPECT_NE((*updated->file(box_))->tree, oldBox);
    EXPECT_EQ((*updated->file(box_))->source, "struct Lid {};\n");
    EXPECT_EQ(updated->fileOf(oldUser.get()), *updated->file(user_));
    EXPECT_EQ(updated->fileOf(oldBox.get()), nullptr);

    // The old project still answers about the old text.
    EXPECT_EQ((*project->file(box_))->source, kBox);
    EXPECT_EQ(project->fileOf(oldBox.get()), *project->file(box_));
}

TEST_F(ProjectUpdateTest, RereadsTreesThatWereParsedOnRequest)
{
    options_.keepTree = nullptr;
    auto const project = loadLive();
    ASSERT_TRUE(project->file(box_).has_value());
    directory_.createFile("box.hpp", "struct Lid {};\n");
    auto const update = project->update({box_});
    ASSERT_TRUE(update.has_value());
    EXPECT_EQ((*update->project->file(box_))->source, "struct Lid {};\n");
}

TEST_F(ProjectUpdateTest, KeepsTheProjectWhenAnUpdateFails)
{
    auto const project = loadLive();
    auto const before = jsonOf(*project);
    fs::remove(box_);
    fs::remove(user_);
    EXPECT_FALSE(project->update({box_, user_}).has_value());
    EXPECT_EQ(jsonOf(*project), before);
    EXPECT_EQ(project->inputs(), (std::vector<fs::path>{box_, user_}));

    directory_.createFile("box.hpp", "struct Lid {};\n");
    directory_.createFile("user.cpp", kUser);
    auto const update = project->update({box_, user_});
    ASSERT_TRUE(update.has_value()) << update.error();
    ASSERT_NE(update->project, nullptr);
    EXPECT_EQ(jsonOf(*update->project), jsonOf(*load({box_, user_})));
}

TEST_F(ProjectUpdateTest, FailsWhileTheProjectIsQueriedInParallel)
{
    auto const project = loadLive();
    {
        Project::Concurrent const concurrent(*project);
        EXPECT_FALSE(project->update({box_}).has_value());
    }

    EXPECT_TRUE(project->update({box_}).has_value());
}

TEST_F(ProjectUpdateTest, SavesTheCurrentProjectForTheNextStart)
{
    auto const relics = directory_.root() / "relics";
    options_.relics = storeIn(relics);
    auto const loaded = load({box_, user_});
    EXPECT_FALSE(loaded->save().has_value()) << "no update made this project";
    auto const live = loadLive();
    directory_.createFile("box.hpp", "");
    auto const lid = directory_.createFile("lid.hpp", "/** @brief A lid. @see */\nstruct Lid {};\n");
    auto const update = live->update({box_, lid});
    ASSERT_TRUE(update.has_value() && update->project != nullptr);
    EXPECT_FALSE(live->save().has_value()) << "this project is not the current one";
    auto const earlier = options_.relics->list();
    ASSERT_EQ(earlier.size(), 1);
    EXPECT_TRUE(update->project->save().has_value());

    // The key a new scan of the same files makes finds the relic, which holds what the scan would find.
    auto const summaries = options_.relics->list();
    ASSERT_EQ(summaries.size(), 2);
    auto const restored = load({box_, lid, user_});
    EXPECT_EQ(options_.relics->list().size(), 2) << "the scan was not repeated under another key";
    EXPECT_EQ(jsonOf(*restored), jsonOf(*update->project));

    // Both relics may have the same file time, so their order does not tell which one is new.
    auto const isNew = [&](auto const& summary) { return summary.key != earlier.front().key; };
    auto const added = std::ranges::find_if(summaries, isNew);
    ASSERT_TRUE(added != summaries.end() && added->key.has_value());
    auto const saved = options_.relics->load(*added->key);
    ASSERT_TRUE(saved.has_value());
    EXPECT_EQ(saved->warnings.size(), 1) << "the empty file gives a warning";

    // Saving again leaves the relic alone, and an unnoticed edit does not find the old result.
    auto const written = [&] { return fs::last_write_time(*fs::directory_iterator(relics)); };
    auto const before = written();
    EXPECT_TRUE(update->project->save().has_value());
    EXPECT_EQ(written(), before);
    directory_.createFile("user.cpp", "int changed();\n");
    EXPECT_TRUE(update->project->save().has_value());
    EXPECT_EQ(written(), before);
    auto const edited = load({box_, lid, user_});
    EXPECT_TRUE(std::ranges::contains(edited->context().functions, "::changed", &vibe::Function::name));
}

TEST_F(ProjectUpdateTest, ReportsAFileThatCannotBeRead)
{
    if (geteuid() == 0)
        GTEST_SKIP() << "root ignores permissions";

    auto const project = loadLive();
    fs::permissions(box_, fs::perms::none);
    auto const failed = project->update({box_});
    fs::permissions(box_, fs::perms::owner_all);
    ASSERT_FALSE(failed.has_value());
    EXPECT_NE(failed.error().find("box.hpp"), std::string::npos);
    EXPECT_TRUE(project->update({box_}).has_value());
}
