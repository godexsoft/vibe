#include "relic/file_scan.hpp"

#include "core/types.hpp"
#include "relic/detail/fields.hpp"
#include "relic/detail/reader.hpp"
#include "relic/detail/writer.hpp"

#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::relic {

std::string
encodeFileScan(std::optional<Context> const& context, std::vector<std::string> const& warnings)
{
    detail::Writer writer;
    writer.write(warnings);
    writer.write(context);

    return writer.take();
}

std::optional<FileScan>
decodeFileScan(std::string_view bytes)
{
    try {
        detail::Reader reader(bytes);
        FileScan scan;
        reader.read(scan.warnings);
        reader.read(scan.context);

        return reader.isFinished() ? std::optional(std::move(scan)) : std::nullopt;
    } catch (std::exception const&) {
        return std::nullopt;
    }
}

}  // namespace vibe::relic
