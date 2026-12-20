#pragma once

#include <optional>
#include <string>
#include <vector>

namespace model {

struct Leaf {
    int value{};
    int unread{};
};

struct Secret {
    int deep{};
};

/**
 * @brief Lookup data that no serializer writes.
 * @internal
 */
struct Hidden {
    int secret{};
    Secret nested;
};

struct Unreachable {
    int ignored{};
};

struct Root {
    struct Inner {
        std::string label;
        std::string note;
        std::vector<Leaf> leaves;
    };

    std::vector<Inner> inners;
    std::optional<Leaf> best;
    int count{};

    /**
     * @brief A cache of the count.
     * @internal
     */
    int cache{};

    Hidden hidden;
    int forgotten{};
};

}  // namespace model
