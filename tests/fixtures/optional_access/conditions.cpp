// clang-format off
// Fixture for check-optional-access. Each `// expect:` lists the status of every optional access on its
// line, in column order; a line without one must contain no optional access. `xfail` marks a known miss.
#include <optional>

std::optional<int> parse(char const*);
struct Rec { std::optional<int> object; int plain; std::optional<int> getDomain() const; bool hasDomain() const; };

void f(Rec obj, std::optional<int> p) {
    auto a = parse("1");
    use(*a);                              // expect: unchecked
    PROJECT_EXPECT(a);
    use(*a);                              // expect: checked
    if (p) use(*p);                       // expect: checked
    use(p.value());                       // expect: unchecked
    if (!PROJECT_EXPECT(obj.object)) return;
    use(*obj.object);                     // expect: checked
    obj = Rec{};
    use(*obj.object);                     // expect: unchecked
    use(*parse("2"));                     // expect: unchecked
    PROJECT_EXPECT(obj.hasDomain());
    use(*obj.getDomain());                // expect: checked
    auto b = a ? *a : 0;                  // expect: checked
    if (auto c = parse("3"); c && *c > 1) {}  // expect: checked
    if (!p) { log(); return; }
    use(*p);                              // expect: checked
    p.reset();
    use(*p);                              // expect: unchecked
    {
        PROJECT_ASSERT(a.has_value(), "x");
        use(a->foo);                      // expect: checked
    }
    auto l = [&] { use(*a); };            // expect: checked
    int plain = *obj.plain;
    EXPECT_NE(p, std::nullopt);
    use(*p);                              // expect: checked
}

void g(std::optional<int> d, std::optional<int> e) {
    bool const ok = d.has_value();
    if (ok) use(*d);                      // expect: checked
    EXPECT_FALSE(e);
    use(*e);                              // expect: unchecked
    auto r = parse("x");
    ASSERT_TRUE(r.has_value()) << "msg";
    use(*r);                              // expect: checked
    if (r == std::nullopt) return;
    use(*r);                              // expect: checked
}

int h() {
    Throw<std::runtime_error>("no");
    return *parse("z");                   // expect: checked
}

void messages(std::optional<int> m) {
    PROJECT_EXPECTS(m, std::to_string(*m)); // expect: unchecked
    PROJECT_EXPECTS(!m, std::to_string(*m));// expect: checked
}

void notOptional(int* raw, std::vector<int>::iterator it, Rec* rec) {
    use(*raw);
    use(*it);
    use(rec->plain);
}

void nested(std::optional<std::optional<int>> o) {
    if (!o) return;
    if (o->has_value()) use(**o);         // expect: checked checked checked
    use(**o);                             // expect: unchecked checked
}

struct Cfg { std::optional<std::pair<int, int>> range; };
void references(Cfg const& c) {
    if (auto const& r = c.range) use(r->first);   // expect: checked
}

void compound(std::optional<int> a, bool x) {
    PROJECT_EXPECT(a);
    if (!(a && x)) use(*a);               // expect: checked
    if (!a) use(*a);                      // expect: unchecked
}

// A braced default argument needs the grammar patch in flake.nix; without it the function is unparsed.
void bracedDefault(std::optional<int> p, Rec r = {}, std::optional<int> q = {}) {
    use(*q);                              // expect: unchecked
    if (p) use(*p);                       // expect: checked
}
