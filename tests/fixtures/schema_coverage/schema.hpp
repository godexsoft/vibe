#pragma once

#include "model.hpp"

namespace model {

inline int
expose(Leaf const& leaf)
{
    return leaf.value;
}

inline int
expose(Root const& root)
{
    auto total = root.count;
    auto const length = [](auto const& item) { return static_cast<int>(item.note.size()); };
    for (auto const& inner : root.inners) {
        total += static_cast<int>(inner.label.size()) + length(inner);
        for (auto const& leaf : inner.leaves)
            total += expose(leaf);
    }

    if (root.best)
        total += expose(*root.best);

    auto const& hidden = root.hidden;
    return total + static_cast<int>(sizeof(hidden));
}

}  // namespace model
