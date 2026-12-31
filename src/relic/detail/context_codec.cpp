#include "relic/detail/context_codec.hpp"

#include "core/execution.hpp"
#include "core/types.hpp"
#include "relic/detail/fields.hpp"
#include "relic/detail/reader.hpp"
#include "relic/detail/writer.hpp"
#include "util/type_traits.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <expected>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace vibe::relic::detail {
namespace {

constexpr auto kNoParts = "Relic without parts";
constexpr auto kTrailingBytes = "Trailing bytes in relic context";

}  // namespace

std::vector<std::string>
encodeParts(Context const& context, std::size_t count)
{
    std::vector<std::string> parts(count);
    core::parallelFor(count, [&](std::size_t part) {
        // Every part is a complete context: a slice of each list, with the other fields only in the first part.
        Writer writer;
        auto const writeSlice = [&]<class T>(T const& field) {
            if constexpr (util::IsVector<T>::value) {
                auto const first = field.size() * part / count;
                auto const last = field.size() * (part + 1) / count;
                writer.writeItems(std::span(field).subspan(first, last - first));
            } else {
                writer.write(part == 0 ? field : T{});
            }
        };
        visitFields(context, [&](auto const&... fields) { (writeSlice(fields), ...); });
        parts[part] = writer.take();
    });

    return parts;
}

std::expected<Context, std::string>
decodeParts(std::vector<std::string> parts)
{
    if (parts.empty())
        return std::unexpected(kNoParts);

    std::vector<Context> contexts(parts.size());
    std::vector<std::string> errors(parts.size());
    core::parallelFor(parts.size(), [&](std::size_t part) {
        try {
            Reader reader(parts[part]);
            reader.read(contexts[part]);
            if (!reader.isFinished())
                errors[part] = kTrailingBytes;

            std::string().swap(parts[part]);
        } catch (std::exception const& error) {
            errors[part] = error.what();
        }
    });
    if (auto const error = std::ranges::find_if_not(errors, &std::string::empty); error != errors.end())
        return std::unexpected(std::move(*error));

    auto context = std::move(contexts.front());

    // The parts are even slices, the first one being the smallest, which gives a close upper bound for the whole list.
    auto const reserve = [&]<class T>(T& field) {
        if constexpr (util::IsVector<T>::value)
            field.reserve((field.size() + 1) * contexts.size());
    };
    visitFields(context, [&](auto&... fields) { (reserve(fields), ...); });

    auto const append = []<class T>(T& field, T& more) {
        if constexpr (util::IsVector<T>::value)
            field.append_range(more | std::views::as_rvalue);
    };
    for (auto& part : contexts | std::views::drop(1)) {
        visitFields(context, [&](auto&... fields) {
            visitFields(part, [&](auto&... more) { (append(fields, more), ...); });
        });
    }

    return context;
}

}  // namespace vibe::relic::detail
