-- Exercise magic literal findings and the deliberately narrow exemptions.
local checker = dofile(".spells/lib/magic_literals.lua")
local function findings(source) return checker.check(source, vibe.cpp.parse(source):value():rootNode()) end

local source = [[
#include "header.hpp"
constexpr auto kGreeting = "hello";
constexpr int kLimit = 42;
void f() {
    auto empty = "";
    for (int index = 0; index < kLimit; ++index) use(index);
    auto label = "active";
    auto threshold = 42;
    use("active", 7);
}
]]
local found = findings(source)
assert(#found == 4, "expected four findings, got " .. #found)
assert(found[1].rule == "magic-string" and found[1].line == 7)
assert(found[2].rule == "magic-number" and found[2].line == 8)
assert(found[3].rule == "magic-string" and found[3].line == 9)
assert(found[4].rule == "magic-number" and found[4].line == 9)

local direct = findings("void f() { return_value(0); auto text = \"x\" \"y\"; }")
assert(#direct == 1 and direct[1].rule == "magic-string")
local nested = findings("enum Status { ready = 3 }; void f() { for (int i = make(0); i < 5; ++i) {} }")
assert(#nested == 1 and nested[1].rule == "magic-number")
local initialized = findings([[
struct S { int field = 0; S() : field(0) {} };
void f() {
    uint32_t errorOffset = 0;
    int brace{0};
    int paren(0);
    int array[] = {0};
    int nested = make(0);
    errorOffset = 0;
}
]])
assert(#initialized == 0, "zero should be allowed in every context")
local ones = findings("void f() { use(1, 1u, 1uz, 1.0, 1.0f); use(-1, 10, 1.5); }")
assert(#ones == 2, "expected only nondefault values, got " .. #ones)
assert(ones[1].rule == "magic-number" and ones[2].rule == "magic-number")
local clangDefaults = findings([[
struct Flags { unsigned bits : 7; };
void f() {
    use(-4, 2u, 3ULL, 4uz, 0x4, 0b100, 04);
    use(0.0, 1.0f, 100.0, 100.0f);
    use(-5, 5, 100, 1.5, 101.0);
}
]])
assert(#clangDefaults == 5, "expected five nondefault numeric values, got " .. #clangDefaults)
local comparisons = findings([[
bool isInteractive() {
    return isatty(STDIN_FILENO) != 0 && isatty(STDOUT_FILENO) != 0;
}
bool isReady(int value) { return value == 0 || value > 0; }
]])
assert(#comparisons == 0, "zero comparisons should not be magic")
local suffixedZero = findings([[
void f(unsigned value) {
    unsigned a = 0u, b = 0U;
    auto c = 0ULL;
    auto d = 0ull;
    auto e = 0uz;
    if (value != 0u || value == 0ULL) use(value);
    use(0u, 0x0UL, 0b0, 0.0f);
}
]])
assert(#suffixedZero == 0, "suffixed zero should be allowed in every context")
local formatStrings = findings("void f(int value) { auto text = std::format(\"{}\", value); use(\"{}x\"); }")
assert(#formatStrings == 1 and formatStrings[1].rule == "magic-string")
local namedAndFormatted = findings([[
static constexpr std::string_view extensions[] = {".h", ".hpp"};
void f(int value) {
    auto text = std::format("value = {}", value);
    std::format_to(out, "more = {}", value);
    auto const result = find("lookup-key");
}
]])
assert(#namedAndFormatted == 1, "only the lookup key should be reported")
local formatFamily = findings([[
void f(int value) {
    auto text = std::format("value = {}", value);
    std::format_to(out, "more = {}", value);
    std::format_to_n(out, 1, "limited = {}", value);
    auto size = std::formatted_size("size = {}", value);
    auto result = std::format("{}", "payload");
    auto other = fmt::format("not std {}", value);
    auto nested = std::format(make("pattern"), value);
}
]])
assert(#formatFamily == 3, "only non-format arguments and other APIs should be reported")
assert(formatFamily[1].line == 6 and formatFamily[2].line == 7 and formatFamily[3].line == 8)
local dataAndArity = findings([[
void setup() {
    add({.name = "std::optional", .methods = {{"value", "$1&"}}});
    env.add_callback("linkedType", 8, callback);
}
]])
assert(#dataAndArity == 5, "aggregate keys, values, and callback arity should be reported")
local presentation = findings("void f() { throw sol::error(\"Invalid input\"); help(\"Choose a path\"); }")
assert(#presentation == 2, "presentation text should be reported")
local nestedConstant = findings("void f() { auto const kResult = find(\"lookup-key\"); }")
assert(#nestedConstant == 1, "a call inside a constant initializer still has a literal argument")
local castConstant = findings("constexpr auto kNone = static_cast<unsigned>(-1);")
assert(#castConstant == 0, "a cast does not make a named initializer magic")
local conversions = findings([[
static constexpr auto kGlobal = std::string_view("global");
void f() {
    static constexpr auto kList = std::string_view("-  ");
    static auto const kName = std::string("name");
    static constexpr auto kDelay = std::chrono::seconds(30);
    static auto const kWidget = Widget("widget");
    static constexpr auto kMask = std::uint32_t(0xff);
    auto const kFound = find(std::string_view("lookup"));
    auto const kMacro = WRAP("macro");
    auto const kMade = std::make_unique<Widget>("made");
}
]])
assert(#conversions == 3, "a type conversion keeps a constant named, got " .. #conversions)
assert(conversions[1].line == 8 and conversions[2].line == 9 and conversions[3].line == 10)
local linkage = findings("extern \"C\" { void foreign_call(); }")
assert(#linkage == 0, "linkage language requires a literal token")
local linkageBody = findings("extern \"C\" { void foreign_call() { consume(\"payload\"); } }")
assert(#linkageBody == 1, "linkage bodies still contain magic strings")
local attribute = findings("void f() __attribute__((no_sanitize(\"address\", \"leak\")));")
assert(#attribute == 0, "attribute arguments require literal tokens")
local memberConstant = findings("struct Pool { static constexpr auto kCapacity = 32; };")
assert(#memberConstant == 0, "a direct class constant initializer is named")
local assertions = findings([[
TEST(Parser, ReadsNames) {
    EXPECT_EQ(parse("alpha").size(), 5);
    ASSERT_TRUE(ready()) << "parser was not ready after " << 7 << " tries";
    FAIL() << "unreachable";
    load("input.txt");
}
]])
assert(#assertions == 1 and assertions[1].line == 5, "only the literal outside assertions should remain")
local shifted = findings("void f() { stream << \"text\"; EXPECT_EQ(value << 3, 24); }")
assert(#shifted == 1 and shifted[1].rule == "magic-string", "a plain stream is not an assertion message")
local documents = findings([==[
void f() {
    load(R"CPP(
        int value = 42;
    )CPP");
    match(R"(identifier)");
}
]==])
assert(#documents == 1 and documents[1].line == 5, "only the single-line raw string should remain")
return true
