-- Exercise the code layout spell with both compliant and violating source.
local layout = dofile(".spells/lib/code_layout.lua")

-- Run the layout rules on a C++ snippet.
local function findings(source)
    local parsed = vibe.cpp.parse(source)
    assert(parsed:has_value(), parsed:has_error() and parsed:error() or "parse failed")
    return layout.check(source, parsed:value():rootNode())
end

local good = [[
class Example {
    /** A documented field. */
    int value;

    int next; ///< Inline documentation needs no following gap.
    int last;
};
int calculate(int value) {
    value += 1;

    if (value > 0) {
        value += 2;
    }

    return value;
}
int compact(int value) { if (value > 0) return value; return 0; }
int packed(int value) { if (value > 0) value++; if (value > 1) value++; return value; }
bool same(int left, int right)
{
    return left == right;
}
int two_lines(int value)
{
    value += 1;
    return value;
}
int one_line_guard(int value)
{
    if (value < 0) return 0;
    auto result = value + 1;

    return result;
}
]]
assert(#findings(good) == 0)
local bad = [[
class Example {
    /** A documented field. */
    int value;
    int next;
    // Ordinary member documentation.
    int documented;
    int more;
};
int calculate(int value) {
    value += 1;
    if (value > 0) {
        value += 2;
    }
    value += 3;
    return value;
}
]]
local found = findings(bad)
assert(#found == 4, "expected four layout findings, got " .. #found)
local counts = {}
for _, issue in ipairs(found) do
    counts[issue.rule] = (counts[issue.rule] or 0) + 1
end
assert(counts["member-spacing"] == 2)
assert(counts["if-spacing"] == 1)
assert(counts["return-spacing"] == 1)

local comments = findings([[
void run(int value)
{
    // The first line of a body.
    value += 1;
    // Directly below code.
    value += 2;

    // Separated,
    // on two lines.
    value += 3;  // Beside code.
    // Continues the comment above.
    if (value > 0) {
        value = 0;
        /* A block. */
        value += 4;
    }
}
]])
assert(#comments == 2, "comment-spacing findings: " .. #comments)
assert(comments[1].rule == "comment-spacing" and comments[1].line == 5 and comments[2].line == 14)

local consecutive = [[
void check(int value) {
    if (value > 0)
        something();
    if (value > 1)
        do_other(value);
    if (value > 2)
        meh();
}
]]
local adjacent = findings(consecutive)
assert(#adjacent == 2, "expected two if-spacing findings, got " .. #adjacent)
assert(adjacent[1].rule == "if-spacing" and adjacent[2].rule == "if-spacing")
local offsets = {}
layout.check(
    consecutive,
    vibe.cpp.parse(consecutive):value():rootNode(),
    function(byte) offsets[#offsets + 1] = byte end
)
assert(#offsets == 2 and consecutive:sub(offsets[1] + 1, offsets[1] + 7) == "    if ")
local withComment = [[
void check() {
    if (ready) {
        work();
    }
    // Keep this with the call.
    next();
}
]]
local commentOffsets = {}
layout.check(
    withComment,
    vibe.cpp.parse(withComment):value():rootNode(),
    function(byte) commentOffsets[#commentOffsets + 1] = byte end
)
assert(#commentOffsets == 1, "one gap needs one blank line")
assert(withComment:sub(commentOffsets[1] + 1):find("^    // Keep"), "do not split a comment from its statement")
local guard = [[
void check(Node root) {
    if (root.isNull())
        return;
    auto cursor = TreeCursor(root);
    if (not cursor.gotoFirstChild())
        return;
    use(cursor);
}
]]
local guardFindings = findings(guard)
assert(#guardFindings == 2, "expected two guard spacing findings, got " .. #guardFindings)
assert(guardFindings[1].rule == "if-spacing" and guardFindings[1].line == 4)
assert(guardFindings[2].rule == "if-spacing" and guardFindings[2].line == 7)
local finalReturn = [[
int guarded(int value) {
    value += 1;
    if (value < 0)
        value = 0;
    return value;
}
]]
local returnFindings = findings(finalReturn)
assert(#returnFindings == 1 and returnFindings[1].rule == "return-spacing")
local lambdaReturn = [[
void run() {
    auto const longer = [](int value) {
        value += 1;
        value *= 2;
        return value;
    };
    auto const shorter = [](int value) {
        value += 1;
        return value;
    };
}
]]
local lambdaFindings = findings(lambdaReturn)
assert(#lambdaFindings == 1 and lambdaFindings[1].rule == "return-spacing" and lambdaFindings[1].line == 5)
local loops = [[
void process() {
    for (auto const& entry : entries) {
        use(entry);
    }
    for (int index = 0; index < 2; ++index)
        use(index);
    while (ready())
        work();
    finish();
}
]]
local loopFindings = findings(loops)
assert(#loopFindings == 3, "expected three loop spacing findings, got " .. #loopFindings)
assert(loopFindings[1].rule == "loop-spacing" and loopFindings[1].line == 5)
assert(loopFindings[2].rule == "loop-spacing" and loopFindings[2].line == 7)
assert(loopFindings[3].rule == "loop-spacing" and loopFindings[3].line == 9)
local loopReturn = [[
int count() {
    int result = 0;
    while (ready()) {
        ++result;
    }
    return result;
}
]]
local loopReturnFindings = findings(loopReturn)
assert(#loopReturnFindings == 1 and loopReturnFindings[1].rule == "return-spacing")
local aliases = [[
/** First top-level alias. */
using First = int;
/** Second top-level alias. */
using Second = int;

namespace example {
/** First namespace alias. */
using Third = int;
/** Second namespace alias. */
using Fourth = int;

/** A separated alias. */
using Fifth = int;

using Sixth = int; ///< Inline documentation needs no following gap.
using Seventh = int;
}
]]
local aliasFindings = findings(aliases)
assert(#aliasFindings == 2, "expected two alias spacing findings, got " .. #aliasFindings)
assert(aliasFindings[1].rule == "member-spacing" and aliasFindings[2].rule == "member-spacing")
assert(
    aliasFindings[1].line == 2 and aliasFindings[2].line == 8,
    string.format("unexpected alias lines: %d, %d", aliasFindings[1].line, aliasFindings[2].line)
)

local constructorsGood = [[
struct Good : Base {
    Good(int value)
        : first(value)
        , second{3}
        , Base(value)
    {}

    Good(double value) try
        : first(make(
              value,
              1))
        , second{3}
    {} catch (...) {}

    int first;
    int second;
};
void ordinary_function() { use(1, 2); }
]]
assert(#findings(constructorsGood) == 0)

local constructorsBad = [[
struct Bad {
    Bad() : first(1), second{3} {}

    Bad(int value)
        : first(value), second{3}
    {}

    Bad(double value)
        :
          first(value)
        ,second{3}
    {}

    Bad(char value)
        : first(value)
          , second{3}
    {}

    Bad(bool value)
    : first(value)
    {}

    int first;
    int second;
};
]]
local constructorFindings = findings(constructorsBad)
local constructorCounts = {}
for _, issue in ipairs(constructorFindings) do
    constructorCounts[issue.rule] = (constructorCounts[issue.rule] or 0) + 1
end
assert(constructorCounts["constructor-colon"] == 3, "expected three misplaced colons")
assert(constructorCounts["constructor-comma"] == 4, "expected four misplaced commas")
assert(#constructorFindings == 7, "expected seven constructor layout findings, got " .. #constructorFindings)

local accessGood = [[
class ExplicitSections {
    int hidden;
public:
    int visible;
private:
    int hidden_again;
protected:
    int inherited;
};
struct PublicByDefault {
private:
    int hidden;
};
]]
assert(#findings(accessGood) == 0)

local accessBad = [[
class Redundant {
    int first;
private:
    int second;
private:
    int third;
public:
    class Nested {
    private:
        int value;
    };
private:
    int later;
};
]]
local accessFindings = findings(accessBad)
assert(#accessFindings == 3, "expected three redundant private sections, got " .. #accessFindings)
assert(accessFindings[1].rule == "implicit-private" and accessFindings[1].line == 3)
assert(accessFindings[2].rule == "implicit-private" and accessFindings[2].line == 5)
assert(accessFindings[3].rule == "implicit-private" and accessFindings[3].line == 9)

local accessComment = [[
class DocumentedSection {
    // Keep this section note attached to the label.
private:
    int hidden;
};
]]
local accessEdits = {}
local accessRoot = vibe.cpp.parse(accessComment):value():rootNode()
local accessCommentFindings = layout.check(
    accessComment,
    accessRoot,
    nil,
    function(first, last) accessEdits[#accessEdits + 1] = { first, last } end
)
assert(#accessCommentFindings == 1 and accessCommentFindings[1].rule == "implicit-private")
assert(#accessEdits == 0, "a section comment needs manual review")

local boolNames = dofile(".spells/lib/bool_names.lua")

-- Names flagged by the bool naming rule, sorted and space-separated.
local function boolNameFindings(source, extraPrefixes)
    local context = vibe.context.extract(source)
    assert(context:has_value(), context:has_error() and context:error() or "extract failed")
    local names = {}
    for _, finding in ipairs(boolNames.check(context:value(), extraPrefixes)) do
        assert(finding.rule == "bool-name")
        names[#names + 1] = finding.message:match("^(%S+)")
    end
    table.sort(names)
    return table.concat(names, " ")
end

local boolCases = [=[
bool ready();
bool isReady();
bool is_ready();
bool contains(int);
[[nodiscard]] bool attribute();
constexpr bool constant() { return true; }
auto trailing() -> bool;
bool island();
bool hash();
bool cancel();
bool tryLock();
int count();
template <typename T>
bool templated(T);
class Widget {
public:
    bool valid() const;
    virtual bool update() = 0;
    bool hasValue() const noexcept;
    bool operator==(Widget const&) const;
    explicit operator bool() const;
};
]=]
local expected = "attribute cancel constant hash island ready templated trailing tryLock update valid"
local got = boolNameFindings(boolCases)
assert(got == expected, "bool-name findings: " .. got)
got = boolNameFindings(boolCases, { "try" })
assert(got == expected:gsub(" tryLock", ""), "bool-name findings with try: " .. got)

local stringFormat = dofile(".spells/lib/string_format.lua")

-- Lines flagged by the string-format rule, space-separated.
local function concatenationLines(source)
    local path = "build/string-format-project-case.cpp"
    local written = vibe.files.write(path, source)
    assert(not written:has_error(), written:has_error() and written:error() or "write failed")
    local project = vibe.project({ path }, { documentation = false, trees = { path } }):value()
    local lines = {}
    for _, finding in ipairs(stringFormat.check(source, project:tree(path):rootNode(), project)) do
        assert(finding.rule == "string-format")
        lines[#lines + 1] = finding.line
    end
    return table.concat(lines, " ")
end

local concatenationCases = [[
std::string flagged(std::string const& name, int count, std::filesystem::path const& path)
{
    auto a = "Spell '" + name + "' not found";
    auto b = std::string(name) + ":" + std::to_string(count);
    auto c = (count ? "" : ", ") + name + "/";
    auto d = path.string() + kSeparator + suffix;
    auto e = [](std::string text, std::string more) { return text + more + text; };
    std::string local = name;
    return local + prefix + suffix;
}
int allowed(std::string const& name, int a, int b, int c)
{
    auto pair = name + ".html";
    auto sum = a + b + c;
    auto unknown = left + middle + right;
    auto pointer = "abc" + 1;
    auto formatted = std::format("{}{}{}", name, a, b);
    return sum;
}
]]
local got = concatenationLines(concatenationCases)
assert(got == "3 4 5 6 7 9", "string-format findings: " .. got)

local streamCases = [[
std::string flagged(std::exception const& err, Parser const& program)
{
    std::ostringstream message;
    message << err.what() << '\n' << program;
    return message.str();
}
std::string also(int count)
{
    std::stringstream text;
    text << "count: " << count;
    text << '!';
    return text.str();
}
std::string allowed(std::ifstream const& file, std::string const& input)
{
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::ostringstream passed;
    passed << 1;
    write(passed);
    std::ostringstream reset;
    reset << 2;
    reset.str("");
    std::istringstream words(input);
    std::ostringstream unread;
    unread << 3;
    std::ostringstream chained;
    auto& same = chained << 4;
    consume(passed.str(), reset.str(), chained.str());
    return buffer.str();
}
]]
got = concatenationLines(streamCases)
assert(got == "3 9", "string-format stream findings: " .. got)

local noCout = dofile(".spells/lib/no_cout.lua")
local coutSource = [[
#include <iostream>
void bad() {
    std::cout << "hello";
    cout << 42;
    const char* mention = "std::cout";
    // std::cout is only a comment here.
    std::wcout << "wide";
}
]]
local parsed = vibe.cpp.parse(coutSource):value()
local coutFindings = noCout.check(coutSource, parsed:rootNode())
assert(#coutFindings == 2, "no-cout findings: " .. #coutFindings)
assert(coutFindings[1].line == 3 and coutFindings[2].line == 4)

return true
