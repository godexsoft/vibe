#include "lua/fixit.hpp"

#include "analysis/project.hpp"
#include "render/finding_report.hpp"
#include "render/fixit.hpp"
#include "util/file_io.hpp"
#include "util/output.hpp"

#include <sol/error.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <iterator>
#include <map>
#include <ranges>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace vibe::lua {
namespace {

constexpr auto kTitle = "title";
constexpr auto kEdits = "edits";
constexpr auto kFile = "file";
constexpr auto kStartByte = "startByte";
constexpr auto kEndByte = "endByte";
constexpr auto kText = "text";
constexpr auto kExpected = "expected";
constexpr auto kPreview = "preview";
constexpr auto kApply = "apply";
constexpr auto kNewline = "\\n";
constexpr auto kCarriageReturn = "\\r";
constexpr auto kEditPreview = R"({}:{}: "{}" -> "{}")";
constexpr auto kBadRange = "fix-it endByte precedes startByte";
constexpr auto kOutOfBounds = "fix-it range exceeds source file";
constexpr auto kEmptyFix = "a fix-it needs at least one edit";
constexpr auto kBadMode = "fix must be preview or apply";
constexpr auto kConflict = "conflicting fix-its in {} at byte {}";
constexpr auto kStaleSource = "source changed since fixes were registered: {}";
constexpr auto kStaleRange = "fix-it range no longer matches project source: {} at byte {}";
constexpr auto kSymlinkTarget = "fix-it target is a symlink: {}";
constexpr auto kUnknownFix = "unknown fix-it ID: {}";

std::string
snippet(std::string const& text)
{
    std::string result;
    for (char const c : text) {
        if (c == '\n') {
            result += kNewline;
        } else if (c == '\r') {
            result += kCarriageReturn;
        } else {
            result += c;
        }
    }

    return result;
}

}  // namespace

void
FixitSession::add(sol::table const& spec)
{
    render::Fixit fix{.title = spec.get_or(kTitle, std::string{})};
    auto const edits = spec.get<sol::table>(kEdits);
    for (auto const& [key, value] : edits) {
        auto const entry = value.as<sol::table>();
        render::FixitEdit edit{
            .file = analysis::fileKey(entry.get<std::string>(kFile)),
            .start = entry.get<std::size_t>(kStartByte),
            .end = entry.get<std::size_t>(kEndByte),
            .text = entry.get<std::string>(kText),
        };
        if (auto expected = entry.get<sol::optional<std::string>>(kExpected))
            edit.expected = *expected;

        if (edit.end < edit.start)
            throw sol::error(kBadRange);

        if (!originals_.contains(edit.file)) {
            auto const source = util::readFileContents(edit.file);
            if (not source.has_value())
                throw sol::error(source.error());

            originals_.emplace(edit.file, *source);
        }

        if (edit.end > originals_.at(edit.file).size())
            throw sol::error(kOutOfBounds);

        if (edit.expected.has_value()
            && originals_.at(edit.file).substr(edit.start, edit.end - edit.start) != *edit.expected)
            throw sol::error(std::format(kStaleRange, edit.file.string(), edit.start));

        fix.edits.push_back(std::move(edit));
    }

    if (fix.edits.empty())
        throw sol::error(kEmptyFix);

    fixes_.push_back(std::move(fix));
}

std::vector<render::Fixit> const&
FixitSession::fixes() const
{
    return fixes_;
}

std::expected<void, std::string>
FixitSession::applySelected(std::vector<std::size_t> const& ids) const
{
    FixitSession selected;
    selected.originals_ = originals_;
    for (auto const id : ids) {
        if (id == 0 || id > fixes_.size())
            return std::unexpected(std::format(kUnknownFix, id));

        selected.fixes_.push_back(fixes_[id - 1]);
    }

    return selected.finish(kApply);
}

void
FixitSession::clear()
{
    fixes_.clear();
    originals_.clear();
}

std::expected<void, std::string>
FixitSession::finish(std::string const& mode, render::ReportFormat format) const
{
    if (mode.empty())
        return {};

    if (mode != kPreview && mode != kApply)
        return std::unexpected(kBadMode);

    output::finish();

    std::map<std::filesystem::path, std::vector<render::FixitEdit>> byFile;
    for (auto const& fix : fixes_) {
        for (auto const& edit : fix.edits)
            byFile[edit.file].push_back(edit);
    }

    std::map<std::filesystem::path, std::string> changed;
    for (auto& [file, edits] : byFile) {
        std::ranges::sort(edits, {}, [](render::FixitEdit const& edit) { return std::pair{edit.start, edit.end}; });
        edits.erase(
            std::ranges::unique(
                edits,

                [](auto const& a, auto const& b) { return a.start == b.start && a.end == b.end && a.text == b.text; }
            ).begin(),
            edits.end()
        );
        auto const conflict = std::ranges::adjacent_find(edits, [](auto const& previous, auto const& current) {
            return current.start < previous.end || current.start == previous.start;
        });
        if (conflict != edits.end())
            return std::unexpected(std::format(kConflict, file.string(), std::next(conflict)->start));

        auto current = util::readFileContents(file);
        if (not current.has_value() || *current != originals_.at(file))
            return std::unexpected(std::format(kStaleSource, file.string()));

        std::error_code pathError;
        if (std::filesystem::is_symlink(file, pathError))
            return std::unexpected(std::format(kSymlinkTarget, file.string()));

        if (pathError)
            return std::unexpected(pathError.message());

        auto output = *current;
        for (auto const& edit : std::views::reverse(edits)) {
            if (format == render::ReportFormat::Text) {
                vibe::output::print(
                    std::format(
                        kEditPreview,
                        file.string(),
                        edit.start,
                        snippet(current->substr(edit.start, edit.end - edit.start)),
                        snippet(edit.text)
                    )
                );
            }

            output.replace(edit.start, edit.end - edit.start, edit.text);
        }

        changed.emplace(file, std::move(output));
    }

    if (mode == kApply) {
        for (auto const& [file, content] : changed) {
            auto result = util::writeFileContents(util::OutputFile{file}, util::FileContents{content});
            if (not result.has_value())
                return std::unexpected(result.error());
        }
    }

    return {};
}

}  // namespace vibe::lua
