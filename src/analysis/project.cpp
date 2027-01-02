#include "analysis/project.hpp"

#include "analysis/detail/input_update.hpp"
#include "analysis/flow.hpp"
#include "analysis/model_index.hpp"
#include "analysis/node_key.hpp"
#include "analysis/resolver.hpp"
#include "analysis/syntax.hpp"
#include "context/declaration_comparison.hpp"
#include "context/declaration_digests.hpp"
#include "context/scope_lookup.hpp"
#include "context/type_identity.hpp"
#include "core/execution.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "parse/source_processing.hpp"
#include "parse/source_scan.hpp"
#include "relic/store.hpp"
#include "util/file_io.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::analysis {
namespace {

std::vector<SourceFile>
sourceFiles(std::vector<std::filesystem::path> const& paths)
{
    return paths
        | std::views::transform([](std::filesystem::path const& path) { return SourceFile{path}; })
        | std::ranges::to<std::vector>();
}

}  // namespace

std::string
fileKey(std::filesystem::path const& path)
{
    // Asking for the working directory takes much longer than making a key, and queries make one each time.
    if (path.is_absolute())
        return path.lexically_normal().string();

    std::error_code error;

    return fileKey(path, std::filesystem::current_path(error));
}

std::string
fileKey(std::filesystem::path const& path, std::filesystem::path const& directory)
{
    return (directory / path).lexically_normal().string();
}

Project::Project(Key /*key*/)
{
}

std::expected<std::shared_ptr<Project>, std::string>
Project::load(std::vector<SourceFile> const& files, Options const& options)
{
    // `src/a.cpp` from a file list and `/repo/src/a.cpp` from a directory scan are one file, scanned once.
    std::vector<SourceFile> unique;
    std::unordered_set<std::string> seen;
    for (auto const& file : files) {
        if (seen.insert(fileKey(file.value_of())).second)
            unique.push_back(file);
    }

    auto project = std::make_shared<Project>(Key{});
    project->options_ = options;
    auto processed = parse::processSources(unique, options);
    if (not processed.has_value())
        return std::unexpected(std::move(processed).error());

    project->context_ = std::move(processed->context);
    project->inputs_ = unique
        | std::views::transform([](SourceFile const& file) { return file.value_of(); })
        | std::ranges::to<std::vector>();

    for (auto& file : processed->files)
        project->keep(std::move(file));

    return project;
}

std::expected<ProjectUpdate, std::string>
Project::update(std::vector<std::filesystem::path> const& files)
{
    static constexpr auto kConcurrentUpdate = "the project cannot be updated while it is queried in parallel";

    if (concurrent_.load() > 0)
        return std::unexpected(kConcurrentUpdate);

    auto const isFirst = scan_ == nullptr;
    if (isFirst)
        scan_ = std::make_shared<parse::SourceScan>(options_);

    auto inputs = detail::updateInputs(inputs_, files);
    ProjectUpdate result{.removed = std::move(inputs.removed)};
    auto updated = scan_->update(sourceFiles(inputs.inputs), inputs.touched | std::ranges::to<std::vector>());
    if (!updated.has_value()) {
        scan_.reset();
        return std::unexpected(std::move(updated).error());
    }

    if (!updated->has_value())
        return result;

    auto& update = **updated;
    result.declarationsChanged = !hasSameDeclarations(context_, update.sources.context);
    result.changed = std::move(update.changed);

    // Every file is new to the first scan.
    if (isFirst)
        std::erase_if(result.changed, [&](auto const& file) { return !inputs.touched.contains(file); });

    result.project = std::make_shared<Project>(Key{});
    auto& project = *result.project;
    project.options_ = options_;
    project.scan_ = std::move(scan_);
    project.context_ = std::move(update.sources.context);
    project.inputs_ = std::move(inputs.inputs);
    project.rules_ = rules_;
    project.exitCalls_ = exitCalls_;
    project.assertCalls_ = assertCalls_;
    for (auto& file : update.sources.files)
        project.keep(std::move(file));

    // Unchanged files keep their trees, which are expensive to make and do not depend on other files.
    std::shared_lock const lock(filesMutex_);
    for (auto const& file : files_ | std::views::values) {
        if (project.scan_->hasText(file->path, file->source))
            project.keep({.path = file->path, .source = file->source, .tree = file->tree});
    }

    return result;
}

void
Project::keep(parse::ProcessedFile file)
{
    auto entry = std::make_unique<File>();
    entry->path = std::move(file.path);
    entry->source = std::move(file.source);
    entry->tree = std::const_pointer_cast<ts::Tree>(std::move(file.tree));
    auto const key = fileKey(entry->path);
    auto const [kept, inserted] = files_.try_emplace(key, std::move(entry));
    if (inserted)
        byTree_.emplace(kept->second->tree.get(), kept->second.get());
}

std::expected<void, std::string>
Project::save() const
{
    static constexpr auto kNotUpdated = "the project was not updated since it was loaded";

    if (scan_ == nullptr)
        return std::unexpected(kNotUpdated);

    return scan_->save(sourceFiles(inputs_), context_);
}

Context const&
Project::context() const
{
    return context_;
}

std::vector<std::filesystem::path> const&
Project::inputs() const
{
    return inputs_;
}

std::expected<Project::File*, std::string>
Project::file(std::filesystem::path const& path)
{
    auto key = fileKey(path);
    {
        std::shared_lock const lock(filesMutex_);
        if (auto const found = files_.find(key); found != files_.end())
            return found->second.get();
    }

    auto const contents = source(path);
    if (not contents.has_value())
        return std::unexpected(contents.error());

    auto entry = std::make_unique<File>();
    entry->path = path;
    entry->source = contents->get();
    if (!entry->source.empty()) {
        auto tree = parse::parseCpp(SourceText{entry->source});
        if (not tree.has_value())
            return std::unexpected(std::move(tree).error());

        entry->tree = std::make_shared<ts::Tree>(std::move(*tree));
    } else {
        // An empty file still has a tree, so spells need no special case.
        ts::Parser parser;
        entry->tree = std::make_shared<ts::Tree>(parser.parseString("", ts::Language(tree_sitter_cpp())));
    }

    // Another thread may have parsed the same file meanwhile; its entry wins so every caller shares one tree.
    std::unique_lock const lock(filesMutex_);
    auto const [found, inserted] = files_.try_emplace(std::move(key), std::move(entry));
    if (inserted)
        byTree_.emplace(found->second->tree.get(), found->second.get());

    return found->second.get();
}

std::expected<std::reference_wrapper<std::string const>, std::string>
Project::source(std::filesystem::path const& path)
{
    auto key = fileKey(path);
    {
        std::shared_lock const lock(filesMutex_);
        if (auto const parsed = files_.find(key); parsed != files_.end())
            return std::cref(parsed->second->source);

        if (auto const read = sources_.find(key); read != sources_.end())
            return std::cref(*read->second);
    }

    auto contents = util::readFileContents(path);
    if (!contents.has_value())
        return std::unexpected(std::move(contents).error());

    // As in `file`, the first thread that read the file wins.
    std::unique_lock const lock(filesMutex_);
    auto& kept = sources_[std::move(key)];
    if (kept == nullptr)
        kept = std::make_unique<std::string const>(std::move(*contents));

    return std::cref(*kept);
}

void
Project::parse(std::vector<std::filesystem::path> const& paths)
{
    core::profile::Timer const timer("parse files (wall)");
    core::parallelFor(paths.size(), [&](std::size_t index) { std::ignore = file(paths[index]); });
}

DeclarationDigests const&
Project::declarationDigests()
{
    std::call_once(digestsOnce_, [this] {
        core::profile::Timer const timer("digest declarations (wall)");
        digests_ = std::make_unique<DeclarationDigests>(context_);
    });

    return *digests_;
}

std::optional<relic::Store> const&
Project::relics() const
{
    return options_.relics;
}

Project::File*
Project::fileOf(ts::Tree const* tree)
{
    std::shared_lock const lock(filesMutex_);
    auto const found = byTree_.find(tree);

    return found == byTree_.end() ? nullptr : found->second;
}

ModelIndex const&
Project::index()
{
    std::call_once(indexOnce_, [this] { index_ = std::make_unique<ModelIndex>(context_); });

    return *index_;
}

Resolver&
Project::resolver(File& file)
{
    if (!file.resolver) {
        std::call_once(lookupOnce_, [this] {
            scopeLookup_ = std::make_unique<scope_lookup::ScopeLookup>(
                context_.scopeBindings, [this, &index = index()](std::string const& name) {
                    return index.isDeclared(name) || hasTypeRule(rules_, name);
                }
            );
            normalizer_ = std::make_unique<type_identity::TypeNormalizer>(context_);
        });

        file.resolver = std::make_unique<Resolver>(
            index(),
            rules_,
            file.source,
            file.tree->rootNode(),
            NameLookup{.bindings = scopeLookup_.get(), .normalizer = normalizer_.get(), .file = file.path}
        );
    }

    return *file.resolver;
}

Flow const&
Project::flow(File& file, ts::Node const& function)
{
    static constexpr auto kFunction = "function";
    static constexpr auto kArguments = "arguments";
    static constexpr auto kFalseLiteral = "false";
    static constexpr auto kZeroLiteral = "0";

    auto const id = NodeKey(function);
    if (auto const found = file.flows.find(id); found != file.flows.end())
        return *found->second;

    auto& resolver = this->resolver(file);
    auto const& index = this->index();
    auto isExit = [this, &resolver, &index, &file](ts::Node const& call) {
        auto const function = syntax::field(call, kFunction);
        if (not function.has_value())
            return false;

        auto name = std::string(syntax::text(syntax::unparen(*function), file.source));
        if (auto const open = name.find('<'); open != std::string::npos)
            name.erase(open);

        auto const shortName = lastComponent(name);
        if (assertCalls_.contains(shortName) || assertCalls_.contains(name)) {
            auto const arguments = syntax::field(call, kArguments);
            auto const condition = arguments ? arguments->namedChild(0) : std::nullopt;
            if (condition.has_value()) {
                auto const text = syntax::text(syntax::unparen(*condition), file.source);
                if (text == kFalseLiteral || text == kZeroLiteral)
                    return true;
            }
        }

        return exitCalls_.contains(shortName)
            || exitCalls_.contains(name)
            || index.isNoreturn(shortName)
            || resolver.isNoreturnCall(call);
    };
    auto flow = std::make_unique<Flow>(function, file.source, std::move(isExit));

    return *file.flows.emplace(id, std::move(flow)).first->second;
}

Project::Concurrent::Concurrent(Project& project)
    : project_(project)
{
    ++project_.concurrent_;
}

Project::Concurrent::~Concurrent()
{
    --project_.concurrent_;
}

void
Project::beforePolicyChange() const
{
    static constexpr auto kConcurrentChange =
        "the type rules and flow policy cannot change while the project is queried in parallel";

    if (concurrent_.load() > 0)
        throw std::logic_error(kConcurrentChange);
}

void
Project::clearFlows()
{
    std::shared_lock const lock(filesMutex_);
    for (auto& [key, file] : files_)
        file->flows.clear();
}

void
Project::resetResolvers()
{
    std::shared_lock const lock(filesMutex_);
    for (auto& [key, file] : files_)
        file->resolver.reset();
}

void
Project::addTypeRule(TypeRule rule)
{
    if (auto const found = rules_.find(rule.name); found != rules_.end() && found->second == rule)
        return;

    beforePolicyChange();
    auto name = rule.name;
    rules_.insert_or_assign(std::move(name), std::move(rule));
    clearFlows();
    resetResolvers();
    if (scopeLookup_)
        scopeLookup_->clearCache();
}

void
Project::setExitCalls(ExitCalls const& names)
{
    if (std::ranges::all_of(names.value_of(), [this](std::string const& name) { return exitCalls_.contains(name); }))
        return;

    beforePolicyChange();
    exitCalls_.insert_range(names.value_of());
    clearFlows();
}

void
Project::setAssertCalls(AssertCalls const& names)
{
    if (std::ranges::all_of(names.value_of(), [this](std::string const& name) { return assertCalls_.contains(name); }))
        return;

    beforePolicyChange();
    assertCalls_.insert_range(names.value_of());
    clearFlows();
}

void
Project::replaceFlowPolicy(ExitCalls const& exits, AssertCalls const& assertions)
{
    auto exitCalls = std::unordered_set<std::string>(std::from_range, exits.value_of());
    auto assertCalls = std::unordered_set<std::string>(std::from_range, assertions.value_of());
    if (exitCalls == exitCalls_ && assertCalls == assertCalls_)
        return;

    beforePolicyChange();
    exitCalls_ = std::move(exitCalls);
    assertCalls_ = std::move(assertCalls);
    clearFlows();
}

}  // namespace vibe::analysis
