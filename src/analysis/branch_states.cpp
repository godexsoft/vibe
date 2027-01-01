#include "analysis/branch_states.hpp"

#include "analysis/compilation_database.hpp"
#include "analysis/detail/branch_expression.hpp"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::analysis {
namespace {

constexpr auto kDefineFlag = "-D";
constexpr auto kUndefineFlag = "-U";
constexpr auto kEnabledMacroValue = "1";
constexpr auto kActiveName = "active";
constexpr auto kInactiveName = "inactive";
constexpr auto kUnknownName = "unknown";
constexpr auto kOpenSourceError = "Cannot open source file: ";
constexpr auto kIncludeDirective = "include";
constexpr auto kLineComment = "//";
constexpr auto kBlockComment = "/*";
constexpr auto kIfDirective = "if";
constexpr auto kIfdefDirective = "ifdef";
constexpr auto kIfndefDirective = "ifndef";
constexpr auto kElifDirective = "elif";
constexpr auto kElseDirective = "else";
constexpr auto kEndifDirective = "endif";
constexpr auto kDefineDirective = "define";
constexpr auto kUndefDirective = "undef";

using State = BranchState;
using Defines = detail::MacroDefinitions;
using detail::both;
using detail::BranchExpression;
using detail::either;
using detail::negate;
using detail::takeIdentifier;
using detail::trim;

Defines
commandDefines(CompileCommand const& command)
{
    Defines result;
    auto const& args = command.arguments;
    for (std::size_t i = 0; i < args.size(); ++i) {
        std::string_view arg = args[i];
        bool define = false;
        if (arg == kDefineFlag || arg == kUndefineFlag) {
            define = arg == kDefineFlag;
            if (++i == args.size())
                break;

            arg = args[i];
        } else if (arg.starts_with(kDefineFlag) || arg.starts_with(kUndefineFlag)) {
            define = arg[1] == 'D';
            arg.remove_prefix(2);
        } else {
            continue;
        }

        auto const equal = arg.find('=');
        auto const name = arg.substr(0, equal);
        if (name.empty())
            continue;

        result[std::string(name)] = define
            ? std::optional<std::string>(
                  equal == std::string_view::npos ? kEnabledMacroValue : std::string(arg.substr(equal + 1))
              )
            : std::nullopt;
    }

    return result;
}

}  // namespace

std::string_view
branchStateName(BranchState state)
{
    switch (state) {
        case State::Active:
            return kActiveName;
        case State::Inactive:
            return kInactiveName;
        case State::Unknown:
            return kUnknownName;
    }

    return kUnknownName;
}

std::vector<BranchState>
branchStates(std::filesystem::path const& file, CompileCommand const& command)
{
    std::ifstream stream(file);
    if (!stream)
        throw std::runtime_error(kOpenSourceError + file.string());

    auto defines = commandDefines(command);
    std::vector<detail::BranchFrame> frames;
    std::vector<State> states;
    State current = State::Active;
    for (std::string line; std::getline(stream, line);) {
        auto input = trim(line);
        if (!input.starts_with('#')) {
            states.push_back(current);
            continue;
        }

        input.remove_prefix(1);
        auto const directive = takeIdentifier(input);
        states.push_back(current);

        // Header definitions are not available in this source-only view. Do not keep
        // treating earlier definitions as certain after a potentially active include.
        if (directive == kIncludeDirective && current != State::Inactive) {
            defines.clear();
            continue;
        }

        if (auto const comment = input.find(kLineComment); comment != std::string_view::npos)
            input = input.substr(0, comment);

        if (auto const comment = input.find(kBlockComment); comment != std::string_view::npos)
            input = input.substr(0, comment);

        if (directive == kIfDirective || directive == kIfdefDirective || directive == kIfndefDirective) {
            State condition = State::Unknown;
            if (directive == kIfDirective) {
                condition = BranchExpression(input, defines).evaluate();
            } else {
                auto const name = takeIdentifier(input);
                auto const found = defines.find(std::string(name));
                if (found != defines.end())
                    condition = found->second ? State::Active : State::Inactive;

                if (directive == kIfndefDirective)
                    condition = negate(condition);
            }

            frames.push_back({.parent = current, .taken = condition});
            current = both(current, condition);
        } else if (directive == kElifDirective && !frames.empty() && !frames.back().elseSeen) {
            auto& frame = frames.back();
            auto const condition = BranchExpression(input, defines).evaluate();
            current = both(frame.parent, both(negate(frame.taken), condition));
            frame.taken = either(frame.taken, condition);
        } else if (directive == kElseDirective && !frames.empty() && !frames.back().elseSeen) {
            auto& frame = frames.back();
            current = both(frame.parent, negate(frame.taken));
            frame.elseSeen = true;
        } else if (directive == kEndifDirective && !frames.empty()) {
            current = frames.back().parent;
            frames.pop_back();
        } else if ((directive == kDefineDirective || directive == kUndefDirective) && current == State::Active) {
            auto const name = takeIdentifier(input);
            if (!name.empty()) {
                defines[std::string(name)] =
                    directive == kUndefDirective ? std::nullopt : std::optional<std::string>(std::string(trim(input)));
            }
        } else if ((directive == kDefineDirective || directive == kUndefDirective) && current == State::Unknown) {
            auto const name = takeIdentifier(input);
            if (!name.empty())
                defines.erase(std::string(name));
        }
    }

    return states;
}

}  // namespace vibe::analysis
