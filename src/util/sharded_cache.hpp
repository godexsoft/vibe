#pragma once

#include "util/string_hash.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <functional>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace vibe::util {

/**
 * @brief A string-keyed cache that many threads read and fill at once.
 *
 * Entries are spread over shards with a mutex each, so threads wait only when they reach the same shard together.
 * One `std::shared_mutex` around a map does not scale the same way: even its readers update shared state.
 * Entries never move or change, so references to them stay valid until `clear`.
 *
 * @tparam Value The cached value type
 */
template <typename Value>
class ShardedCache {
public:
    /**
     * @brief Looks up an entry.
     *
     * @param key The key
     * @return The cached value, or null when there is none
     */
    [[nodiscard]] Value const*
    find(std::string_view key) const
    {
        auto const& shard = shards_[shardOf(key)];
        std::scoped_lock const lock(shard.mutex);
        auto const found = shard.entries.find(key);

        return found == shard.entries.end() ? nullptr : &found->second;
    }

    /**
     * @brief Adds an entry unless another thread added one for the key first.
     *
     * @param key The key
     * @param value The value to cache
     * @return The value cached under the key
     */
    Value const&
    insert(std::string key, Value value)
    {
        auto& shard = shards_[shardOf(key)];
        std::scoped_lock const lock(shard.mutex);

        return shard.entries.try_emplace(std::move(key), std::move(value)).first->second;
    }

    /**
     * @brief Drops every entry; no other thread may use the cache or its entries meanwhile.
     */
    void
    clear()
    {
        for (auto& shard : shards_) {
            std::scoped_lock const lock(shard.mutex);
            shard.entries.clear();
        }
    }

private:
    /**
     * @brief The number of shards, a power of two well above the thread count of common machines.
     */
    static constexpr auto kShardCount = 64uz;

    /**
     * @brief The size of a cache line on the supported platforms; shards on separate lines do not slow each other.
     */
    static constexpr auto kCacheLineSize = 128uz;

    struct alignas(kCacheLineSize) Shard {
        mutable std::mutex mutex;
        std::unordered_map<std::string, Value, StringHash, std::equal_to<>> entries;
    };

    [[nodiscard]] static std::size_t
    shardOf(std::string_view key)
    {
        // The maps pick buckets from the low bits, so the shard comes from the high ones.
        static constexpr auto kShift = std::numeric_limits<std::size_t>::digits - std::bit_width(kShardCount - 1);

        return StringHash{}(key) >> kShift;
    }

    std::array<Shard, kShardCount> shards_;
};

}  // namespace vibe::util
