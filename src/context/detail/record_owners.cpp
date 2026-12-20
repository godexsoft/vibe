#include "context/detail/record_owners.hpp"

#include "context/type_identity.hpp"
#include "core/types.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::detail {

RecordOwners::RecordOwners(RecordNames const& records, type_identity::TypeNormalizer const& types)
    : records_(records)
    , types_(types)
{
    for (auto const name : records) {
        auto const [entry, inserted] = byKey_.try_emplace(types.recordKey(name), name);
        if (!inserted && entry->second != name)
            entry->second = {};
    }
}

std::optional<std::string>
RecordOwners::recordOf(Function const& function) const
{
    return recordOf(function.qualifiedOwner, function.ownerTemplateParams);
}

std::optional<std::string>
RecordOwners::recordOf(std::string_view owner, std::vector<TemplateParameter> const& ownerTemplateParams) const
{
    if (records_.contains(owner))
        return std::string(owner);

    if (!owner.contains('<'))
        return std::nullopt;

    auto const found = byKey_.find(types_.ownerKey(owner, ownerTemplateParams));
    if (found == byKey_.end() || found->second.empty())
        return std::nullopt;

    return std::string(found->second);
}

}  // namespace vibe::detail
