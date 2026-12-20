#pragma once

#include "context/type_identity.hpp"
#include "core/types.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vibe::detail {

using RecordNames = std::unordered_set<std::string_view>;

/**
 * @brief Finds the scanned record that owns an out-of-class definition, including class templates.
 */
class RecordOwners {
public:
    RecordOwners(RecordNames const& records, type_identity::TypeNormalizer const& types);

    [[nodiscard]] std::optional<std::string>
    recordOf(Function const& function) const;

    [[nodiscard]] std::optional<std::string>
    recordOf(std::string_view owner, std::vector<TemplateParameter> const& ownerTemplateParams) const;

private:
    RecordNames const& records_;
    type_identity::TypeNormalizer const& types_;
    std::unordered_map<std::string, std::string_view> byKey_;
};

}  // namespace vibe::detail
