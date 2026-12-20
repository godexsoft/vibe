// Use-after-move along exception paths, which `exceptionPaths` follows into catch handlers.
// checker-options: exceptionPaths=true
// A line marked `expect: moved` must be reported; every other line must not.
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
risky();

struct Peer {
    explicit Peer(std::string request);
};

void
catchAfterMovingInTry()
{
    std::string s = "a";
    try {
        sink(std::move(s));
        risky();
    } catch (...) {
        look(s);  // expect: moved
    }
}

// The constructor may throw after taking the request, and the handler still reads it.
void
handoff(std::string request)
{
    try {
        auto const peer = std::make_shared<Peer>(std::move(request));
        look(peer);
    } catch (...) {
        look(request);  // expect: moved
    }
}

void
movedOnlyInTheHandler()
{
    std::string s = "a";
    try {
        look(s);
    } catch (...) {
        sink(std::move(s));
    }
}
