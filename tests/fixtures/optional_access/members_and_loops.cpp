// clang-format off
// Fixture for check-optional-access: member optionals, member calls, loops, and lambdas.
#include <optional>

std::optional<int> parse(char const*);
struct Root { std::optional<int> getDomain() const; bool hasDomain() const; };
struct Env { Root getAccountRoot(int) const; void submit(); };

struct Step {
    std::optional<int> cache_;
    void fwdImp();
    int peek() const;
    int valid();
};

int Step::valid() {
    if (!cache_) return 0;
    int a = cache_->x;                    // expect: checked
    peek();
    int b = cache_->x;                    // expect: checked
    fwdImp();
    return cache_->x;                     // expect: unchecked
}

struct Inline {
    std::optional<int> m_;
    void mutate();
    int peek() const;
    void a() {
        if (!m_) return;
        mutate();
        sink(*m_);                        // expect: unchecked
    }
    void b() {
        if (!m_) return;
        peek();
        sink(*m_);                        // expect: checked
    }
};

void g(Env env) {
    EXPECT_TRUE(env.getAccountRoot(1).hasDomain());
    use(*env.getAccountRoot(1).getDomain());   // expect: checked
    env.submit();
    use(*env.getAccountRoot(1).getDomain());   // expect: unchecked
}

void loops() {
    std::optional<int> page{0};
    do {
        use(*page);                       // expect: unchecked
        page = parse("y");
    } while (cond());
    std::optional<int> page2{0};
    do {
        use(*page2);                      // expect: checked
        page2 = parse("y");
    } while (page2 && *page2 != 0);       // expect: checked
    std::optional<int> st;
    try { st = 5; } catch (...) { rethrow(); }
    use(*st);                             // expect: checked
    for (auto o = parse("a"); o; o = parse("b"))
        use(*o);                          // expect: checked
    std::optional<int> w = parse("w");
    while (w) {
        use(*w);                          // expect: checked
        w = parse("v");
    }
}

template <class F> void run(F f) { f(); }
void lambdas() {
    auto o = parse("o");
    run([&] { sink(*o); });               // expect: unchecked
    run([&] { auto q = parse("q"); sink(*q); });   // expect: unchecked
    if (o) run([&] { sink(*o); });        // expect: checked
}

struct Holder {
    std::optional<int> v_;
    void touch(int);
    void run();
};
void Holder::run() {
    if (!v_) return;
    touch(*v_);                           // expect: checked
    use(*v_);                             // expect: unchecked
}

void conjunction(std::optional<int> r, bool got, bool more) {
    if ((!got || more) && !r) return;
    if (!got) use(*r);                    // expect: checked
}
