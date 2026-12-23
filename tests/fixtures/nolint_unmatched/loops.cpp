#include <vector>

void
check(std::vector<int> const& values)
{
    // NOLINTBEGIN(no-raw-loops)
    for (int index = 0; index < values.size(); ++index)
        (void)values[index];
}
