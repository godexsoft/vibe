// clang-format off
// Fixture for check-optional-access: accesses that name-based type guesses missed and `project:typeOf` finds:
// field chains, pair and tuple elements, a local lambda's return type, and a member template through a call.
#include <optional>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

struct ParsedUrl { std::optional<unsigned short> port; };
struct Listener { int port; };
struct Resource { ParsedUrl pUrl; };

void chains(std::shared_ptr<Resource> resource) {
    use(*resource->pUrl.port);            // expect: unchecked
}

void pairs(std::pair<int, std::optional<int>> p, std::tuple<int, std::optional<int>> t) {
    use(*p.second);                       // expect: unchecked
    use(*std::get<1>(t));                 // expect: unchecked
    use(*std::get<0>(t));
}

void lambdaReturn() {
    auto make = [] { return std::optional<int>{}; };
    use(*make());                         // expect: unchecked
    auto plain = [] { return 1; };
    use(*plain());
}

class Section {
public:
    template <class T> std::optional<T> get(std::string const& name) const;
};
struct Holder { template <class T> T get(int) const; };
struct Config { Section const& section(std::string const& name) const; };

void sections(Config const& cfg) {
    use(*cfg.section("x").get<int>("y"));     // expect: unchecked
}
