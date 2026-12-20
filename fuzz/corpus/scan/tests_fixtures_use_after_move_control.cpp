// Use-after-move through other control flow, constructors, and things that are not moved-from locals.
// A line marked `expect: moved` must be reported; every other line must not.
#include <memory>
#include <optional>
#include <string>
#include <utility>

template <class T>
void
sink(T&& value);

template <class T>
void
look(T const& value);

template <class T>
bool
accept(T&& value);

bool
flag();

void
risky();

std::string global;

struct Holder {
    std::string member;
    std::string kept;

    explicit Holder(std::string s)
        : kept(std::move(s))
    {
        look(s);  // expect: moved
    }

    void
    membersAreNotTracked()
    {
        sink(std::move(member));
        look(member);
        sink(std::move(this->kept));
        look(kept);
    }
};

void
globalsAreNotTracked()
{
    sink(std::move(global));
    look(global);
}

void
oppositeBranch()
{
    std::string s = "a";
    if (flag())
        sink(std::move(s));
    else
        look(s);
}

void
movedInACondition()
{
    std::string s = "a";
    if (accept(std::move(s)))
        look(s);  // expect: moved
}

void
switchFallsThrough(int kind)
{
    std::string s = "a";
    switch (kind) {
        case 1:
            sink(std::move(s));
            [[fallthrough]];
        case 2:
            look(s);  // expect: moved
            break;
        default:
            break;
    }
}

void
switchCaseBreaks(int kind)
{
    std::string s = "a";
    switch (kind) {
        case 1:
            sink(std::move(s));
            break;
        default:
            look(s);
            break;
    }
}

// Like clang-tidy, exceptions are not followed into handlers by default; see exceptions.cpp.
void
catchAfterMovingInTry()
{
    std::string s = "a";
    try {
        sink(std::move(s));
        risky();
    } catch (...) {
        look(s);
    }
}

void
doWhileLoop()
{
    std::string s = "a";
    do {
        look(s);  // expect: moved
        sink(std::move(s));
    } while (flag());
}

void
continueSkipsTheRest()
{
    std::string s = "a";
    for (int i = 0; i < 3; ++i) {
        if (flag()) {
            // A later iteration that takes this branch again moves the moved-from value.
            sink(std::move(s));  // expect: moved
            continue;
        }
        look(s);  // expect: moved
    }
}

void
compoundAssignmentIsAUse()
{
    std::string s = "a";
    sink(std::move(s));
    s += "b";  // expect: moved
}

void
assignedFromAnEmptyBrace()
{
    std::string s = "a";
    sink(std::move(s));
    s = {};
    look(s);
}

void
optionalIsNotASmartPointer()
{
    std::optional<int> o = 1;
    sink(std::move(o));
    look(o.has_value());  // expect: moved
}

void
sharedPointerArrow()
{
    auto p = std::make_shared<std::string>("a");
    sink(std::move(p));
    look(p->size());  // expect: moved
}

void
returnsTheMovedValue(std::string s)
{
    if (flag())
        return sink(std::move(s));
    look(s);
}
