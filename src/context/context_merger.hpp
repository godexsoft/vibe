#pragma once

#include "core/types.hpp"

#include <strong_type/boolean.hpp>
#include <strong_type/type.hpp>

#include <expected>
#include <span>
#include <string>
#include <vector>

namespace vibe {

/**
 * @brief Whether merging copies the first documented callable's documentation to undocumented members of its group.
 */
using DistributeGroupDocs = strong::type<bool, struct distribute_group_docs_t, strong::boolean>;

/**
 * @brief Whether merging resolves documentation references; skip it when only declarations are needed.
 */
using ResolveDocs = strong::type<bool, struct resolve_docs_t, strong::boolean>;

/**
 * @brief Class responsible for merging multiple Context objects into a single unified Context
 *
 * This class handles the process of combining multiple context objects, properly
 * merging entities with the same name/signature while preserving documentation
 * and other important attributes.
 * @ingroup vibe_context
 */
class ContextMerger {
public:
    /**
     * @brief Moves out-of-class member function definitions whose owner is a scanned record to the member functions.
     *
     * @param context The context to update
     */
    static void
    resolveMemberFunctions(Context& context);

    /**
     * @brief Resolves base classes to scanned records, through type aliases, and fills derived records and
     * abstractness.
     *
     * @param context The context to update; it can be resolved again after merging
     */
    static void
    resolveRecordRelationships(Context& context);

    /**
     * @brief Merge a vector of Context objects into a single Context
     *
     * The result does not depend on the order of @p contexts: they are merged in `sourcePath` order, so the
     * entity order, the order of each entity's locations, and every first-come choice are the same for any
     * scan order. Contexts without a path keep their relative order.
     *
     * @param contexts Vector of Context objects to merge
     * @param distributeGroupDocs Copy the first documented callable's documentation to undocumented group members
     * @param resolveDocs Resolve documentation references; skip it when only declarations are needed
     * @return The merged context or an error describing the failure
     */
    static std::expected<Context, std::string>
    merge(
        std::vector<Context> contexts,
        DistributeGroupDocs distributeGroupDocs = DistributeGroupDocs{false},
        ResolveDocs resolveDocs = ResolveDocs{true}
    );

    /**
     * @brief Merges contexts that are in `sourcePath` order already, without taking them over.
     *
     * @param contexts The contexts, those without a path first
     * @param distributeGroupDocs Copy the first documented callable's documentation to undocumented group members
     * @param resolveDocs Resolve documentation references; skip it when only declarations are needed
     * @return The merged context or an error describing the failure
     */
    static std::expected<Context, std::string>
    mergeSorted(std::span<Context const> contexts, DistributeGroupDocs distributeGroupDocs, ResolveDocs resolveDocs);
};

}  // namespace vibe
