#include <string>
#include <vector>

void
inspect(std::vector<int> const& values)
{
    for (int index = 0; index < values.size(); ++index)
        (void)values[index];
    for (int index = 0; index < values.size(); ++index) {  // NOLINT(no-raw-loops)
        (void)values[index];
    }
    // NOLINTNEXTLINE(no-raw-loops)
    for (int index = 0; index < values.size(); ++index)
        (void)values[index];
    for (int value : values)
        (void)value;
}

void
trim(std::string& value)
{
    while (!value.empty() && value.back() == ' ')
        value.pop_back();
}

void
oneBased(std::vector<int> const& values)
{
    for (auto index = 1uz; index <= values.size(); ++index)
        (void)values[index - 1];
}

void
counted(int count)
{
    for (int index = 1; index <= count; ++index)
        (void)index;
}

void
bounded(std::vector<int> const& values, int first, int last)
{
    for (int index = 0; index < last; ++index)
        (void)values[index];
    for (int index = first; index < last; ++index)
        (void)values[index];
}

void
skipTo(std::vector<int> const& values, int next, int last, int& offset)
{
    for (; next < last; ++next)
        offset += values[next];
}

void
repeated(int limit, bool (*step)())
{
    for (int attempt = 0; attempt < limit; ++attempt) {
        if (step())
            return;
    }
}

void
cursor(int const* position, int const* end)
{
    for (; position != end; ++position)
        (void)*position;
}
