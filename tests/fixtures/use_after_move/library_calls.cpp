// Patterns from real code: standard-library calls that give a variable a value through a reference, which
// are not in the scanned project, and moves and uses in branches that never both run.
// A line marked `expect: moved` must be reported; every other line must not.
#include <format>
#include <istream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

template <class T>
void
sink(T&& value);

template <class T>
void
look(T const& value);

bool
flag();

std::vector<std::string>
splitWords(std::istream& words)
{
    std::vector<std::string> out;
    for (std::string word; words >> word;)
        out.push_back(std::move(word));
    return out;
}

void
readLinesAgain(std::istream& in)
{
    std::string line;
    while (std::getline(in, line))
        sink(std::move(line));
}

void
swappedBack(std::string& other)
{
    std::string s = "a";
    sink(std::move(s));
    std::swap(s, other);
    look(s);
}

std::string
eitherBranch(std::string type, std::string qualifier)
{
    return type.empty() ? std::move(qualifier) : std::format("{} {}", type, qualifier);
}

std::string
bothBranchesAfterTheTest(std::string s)
{
    auto moved = flag() ? std::move(s) : std::string{};
    return flag() ? s : moved;  // expect: moved
}

void
afterTheConditional(std::string s)
{
    sink(flag() ? std::move(s) : std::string{}), look(s);  // expect: moved
}
