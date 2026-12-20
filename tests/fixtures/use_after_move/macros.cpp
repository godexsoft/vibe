// Macros: arguments a macro only stringifies or turns into a qualified name name no variable, and failing
// assertions such as `ASSERT(false, ...)` end the path.
// A line marked `expect: moved` must be reported; every other line must not.
#include <cstdlib>
#include <string>
#include <utility>

namespace keys {

inline char const* const meta = "meta";

}

#define KEY(x) keys::x
#define NAME(x) #x
#define LOOK(x) look(x)
#define ASSERT(condition, message, ...) ((condition) ? (void)0 : std::abort())

template <class T>
void
sink(T&& value);

template <class T>
void
look(T const& value);

bool
flag();

void
qualifiedByAMacro()
{
    std::string meta = "a";
    sink(std::move(meta));
    look(KEY(meta));
}

void
stringifiedByAMacro()
{
    std::string meta = "a";
    sink(std::move(meta));
    look(NAME(meta));
}

void
expandedByAMacro()
{
    std::string meta = "a";
    sink(std::move(meta));
    LOOK(meta);  // expect: moved
}

// Every branch returns in a valid instantiation, so the failing assertion only names the arguments for
// its message on a path its author declares impossible.
template <class T>
int
failingAssertionMessage(std::string name)
{
    sink(std::move(name));
    if constexpr (sizeof(T) == 1)
        return 1;
    else if constexpr (sizeof(T) > 1)
        return 2;
    ASSERT(false, "unexpected type {}", name);
    return 0;
}

void
unreachableAfterAFailingAssertion(std::string name)
{
    sink(std::move(name));
    ASSERT(false, "never continues");
    look(name);
}

void
passingAssertionContinues(std::string name)
{
    sink(std::move(name));
    ASSERT(flag(), "may continue");
    look(name);  // expect: moved
}
