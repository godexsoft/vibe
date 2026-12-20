// Use-after-move inside expressions: ordering in one statement, unevaluated operands, out-parameters,
// smart pointers, perfect forwarding, and lambdas.
// A line marked `expect: moved` must be reported; every other line must not.
#include <cstddef>
#include <memory>
#include <string>
#include <utility>

template <class T>
void
sink(T&& value);

template <class T>
void
look(T const& value);

void
refill(std::string& out);

void
peek(std::string const& in);

void
pair(std::string a, std::size_t b);

void
triple(std::string a, int b, std::string c);

bool
flag();

void
laterInTheSameStatement()
{
    std::string s = "a";
    sink(std::move(s)), look(s);  // expect: moved
}

void
earlierInTheSameStatement()
{
    std::string s = "a";
    look(s), sink(std::move(s));
}

void
unsequencedArguments()
{
    std::string s = "a";
    pair(std::move(s), s.size());  // expect: moved
}

void
unsequencedArgumentsInReverseSourceOrder()
{
    std::string s = "a";
    pair(s.size(), std::move(s));  // expect: moved
}

void
wholeArgumentRunsBeforeTheNext()
{
    std::string s = "a";
    pair(std::move(s), (refill(s), s.size()));
}

void
unorderedMoveAndReinitialization()
{
    std::string s = "a";
    triple(std::move(s), (refill(s), 0), s);  // expect: moved
}

void
unorderedMoveAndReinitializationReachNextStatement()
{
    std::string s = "a";
    pair(std::move(s), (refill(s), 0));
    look(s);  // expect: moved
}

void
conditionalReinitializationMayNotRun()
{
    std::string s = "a";
    sink(std::move(s)), (flag() && (refill(s), true));
    look(s);  // expect: moved
}

void
unevaluatedOperands()
{
    std::string s = "a";
    sink(std::move(s));
    auto const size = sizeof(s);
    using Same = decltype(s);
    look(size);
}

void
unevaluatedWriteDoesNotReinitialize()
{
    std::string s = "a";
    sink(std::move(s));
    auto const size = sizeof(s = "fresh");
    look(size);
    look(s);  // expect: moved
}

void
outParameterReinitializes()
{
    std::string s = "a";
    sink(std::move(s));
    refill(s);
    look(s);
}

void
constReferenceIsAUse()
{
    std::string s = "a";
    sink(std::move(s));
    peek(s);  // expect: moved
}

void
smartPointersOnlyWhenDereferenced()
{
    auto p = std::make_unique<int>(1);
    sink(std::move(p));
    if (p)
        look(p.get());
    look(*p);  // expect: moved
}

void
smartPointerReset()
{
    auto p = std::make_unique<int>(1);
    sink(std::move(p));
    p.reset(new int(2));
    look(*p);
}

template <class T>
void
forwarded(T&& value)
{
    sink(std::forward<T>(value));
    look(value);  // expect: moved
}

void
movedIntoAnInitCapture()
{
    std::string s = "a";
    auto keep = [kept = std::move(s)] { look(kept); };
    keep();
    look(s);  // expect: moved
}

void
movedInsideALambdaBody()
{
    std::string s = "a";
    auto later = [&] { sink(std::move(s)); };
    later();
    look(s);
}

void
useAfterMoveInsideALambda()
{
    auto run = [](std::string s) {
        sink(std::move(s));
        look(s);  // expect: moved
    };
    run("a");
}

void
conditionalExpression()
{
    std::string s = "a";
    sink(flag() ? std::move(s) : std::string{});
    look(s);  // expect: moved
}

namespace keys {

inline std::string const s = "key";

}

void
qualifiedNameIsNotTheLocal()
{
    std::string s = "a";
    sink(std::move(s));
    look(keys::s);
}

template <class T>
void
compileTimeOnly(T value)
{
    static_assert(sizeof(sink(std::move(value))) >= 0 || true);
    look(value);
    if constexpr (requires { sink(std::move(value)); })
        look(value);
}

void
lambdaOutParameter()
{
    std::string s = "a";
    sink(std::move(s));
    [](std::string& out) { out = "b"; }(s);
    look(s);
    auto fill = [](std::string& out) { out = "c"; };
    sink(std::move(s));
    fill(s);
    look(s);
    auto reader = [](std::string const& in) { look(in); };
    sink(std::move(s));
    reader(s);  // expect: moved
}
