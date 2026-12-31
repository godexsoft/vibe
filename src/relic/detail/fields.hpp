#pragma once

#include "core/fields.hpp"  // IWYU pragma: export
#include "relic/detail/relic_header.hpp"
#include "relic/scan_key.hpp"
#include "util/file_state.hpp"

#include <concepts>
#include <type_traits>

// The structs that a relic holds besides the model, whose fields core::visitFields knows.

namespace vibe::relic::detail {

using core::visitFields;

/**
 * @brief Whether a type is a struct or its const version.
 *
 * @tparam T The type to test
 * @tparam Struct The struct
 */
template <class T, class Struct>
concept Is = std::same_as<std::remove_const_t<T>, Struct>;

void
visitFields(Is<util::FileState> auto& value, auto const& visit)
{
    auto& [size, modifiedNanoseconds, changedNanoseconds, inode] = value;
    visit(size, modifiedNanoseconds, changedNanoseconds, inode);
}

void
visitFields(Is<ScanRequest> auto& value, auto const& visit)
{
    auto& [workingDirectory, markdownRoot, distributeGroupDocs, resolveDocumentation, files] = value;
    visit(workingDirectory, markdownRoot, distributeGroupDocs, resolveDocumentation, files);
}

void
visitFields(Is<ScanState> auto& value, auto const& visit)
{
    auto& [build, files] = value;
    visit(build, files);
}

void
visitFields(Is<ScanKey> auto& value, auto const& visit)
{
    auto& [request, state] = value;
    visit(request, state);
}

void
visitFields(Is<RelicPart> auto& value, auto const& visit)
{
    auto& [size, checksum] = value;
    visit(size, checksum);
}

void
visitFields(Is<RelicHeader> auto& value, auto const& visit)
{
    auto& [key, warnings, parts] = value;
    visit(key, warnings, parts);
}

}  // namespace vibe::relic::detail
