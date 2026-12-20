#include <expected>
#include <optional>

using Maybe = std::optional<int>;

struct Holder {
    std::optional<int> field;
};

std::optional<int>
makeOptional();
std::expected<int, int>
makeExpected();

void
check(
    std::optional<int> opt,
    std::expected<int, int> exp,
    Maybe alias,
    Holder holder,
    std::optional<int>* pointer,
    bool flag
)
{
    // suggest: if (opt.has_value())
    if (opt) {
    }
    // suggest: if (not exp.has_value())
    if (!exp) {
    }
    // suggest: if (not opt.has_value())
    if (not opt) {
    }
    // suggest: if (alias.has_value())
    if (alias) {
    }
    // suggest: if (holder.field.has_value())
    if (holder.field) {
    }
    // suggest: if (makeOptional().has_value())
    if (makeOptional()) {
    }
    // suggest: if (not makeExpected().has_value())
    if (!makeExpected()) {
    }
    // suggest: if (auto copy = opt; copy.has_value())
    if (auto copy = opt; copy) {
    }
    // suggest: if ((*pointer).has_value())
    if (*pointer) {
    }

    if (flag) {
    }
    if (pointer) {
    }
    if (!flag) {
    }
    if (opt.has_value()) {
    }
    if (exp.has_value()) {
    }
    if (opt && exp) {
    }
    if (!!opt) {
    }
}
