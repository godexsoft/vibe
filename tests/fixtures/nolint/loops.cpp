#include <optional>
#include <vector>

void
check(std::vector<int> const& values)
{
    // NOLINTNEXTLINE(no-raw-loops) accepted here
    for (int index = 0; index < values.size(); ++index)
        (void)values[index];
}

void
access(std::optional<int> value)
{
    // NOLINTNEXTLINE(optional-access) checked by the caller
    (void)*value;
}
