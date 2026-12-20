// Use-after-move across paths: straight lines, branches, early exits, loops, and resets.
// A line marked `expect: moved` must be reported; every other line must not.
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

void
straightLine()
{
    std::string s = "a";
    sink(std::move(s));
    look(s);  // expect: moved
}

void
movedTwice()
{
    std::string s = "a";
    sink(std::move(s));
    sink(std::move(s));  // expect: moved
}

void
assignedBeforeUse()
{
    std::string s = "a";
    sink(std::move(s));
    s = "b";
    look(s);
}

void
clearedOrAssignedBeforeUse()
{
    std::vector<int> v{1, 2};
    sink(std::move(v));
    v.clear();
    look(v);
    std::string s = "a";
    sink(std::move(s));
    s.assign("b");
    look(s);
}

void
movedOnOneBranch()
{
    std::string s = "a";
    if (flag())
        sink(std::move(s));
    look(s);  // expect: moved
}

void
resetOnTheMovingBranch()
{
    std::string s = "a";
    if (flag()) {
        sink(std::move(s));
        s = "b";
    }
    look(s);
}

void
resetOnOnlyOneOfTwoPaths()
{
    std::string s = "a";
    sink(std::move(s));
    if (flag())
        s = "b";
    look(s);  // expect: moved
}

void
returnsAfterMoving()
{
    std::string s = "a";
    if (flag()) {
        sink(std::move(s));
        return;
    }
    look(s);
}

void
movedInALoop()
{
    std::string s = "a";
    while (flag()) {
        look(s);  // expect: moved
        sink(std::move(s));
    }
}

void
declaredInsideTheLoop()
{
    while (flag()) {
        std::string s = "a";
        look(s);
        sink(std::move(s));
    }
}

void
rangeForVariable(std::vector<std::string>& items)
{
    for (auto& item : items) {
        look(item);
        sink(std::move(item));
    }
}

void
breaksAfterMoving()
{
    std::string s = "a";
    for (;;) {
        sink(std::move(s));
        break;
    }
    look(s);  // expect: moved
}

void
shadowedName()
{
    std::string s = "a";
    sink(std::move(s));
    {
        std::string s = "b";
        look(s);
    }
}

void
parameterMoved(std::string s)
{
    sink(std::move(s));
    look(s);  // expect: moved
}
