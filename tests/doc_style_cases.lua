-- Documentation-like text inside a C++ raw string is not a source comment.
local style = dofile(".spells/lib/doc_comment_style.lua")
local source = [=[
auto sample = R"doc(
/// @brief A triple-slash example.
/// \verbatim
/** An inline block example. */
)doc";
/**
 * @brief A valid source comment.
 */
void accepted();
/// @brief A real source violation.
void rejected();
]=]
local root = vibe.cpp.parse(source):value():rootNode()
local findings, sourceFixes = style.analyze(source, root)
assert(#findings == 1, "expected only the real comment to be reported, got " .. #findings)
assert(findings[1].line == 10 and findings[1].category == "triple-slash")
assert(#sourceFixes == 1 and sourceFixes[1].first:startPoint().row == 9, "only the real comment gets a fix")

local fixable = [[
/** \brief Summarize. @returns the result. */
int answer();
]]
local fixRoot = vibe.cpp.parse(fixable):value():rootNode()
local fixableFindings, fixes = style.analyze(fixable, fixRoot)
assert(#fixableFindings >= 2, "multiple style violations should be reported")
assert(#fixes == 1)
assert(fixes[1].text == "/**\n * @brief Summarize. @return the result.\n */")

local converted = "/*! @brief A. */\r\n/* @param x B. */\r\n"
local _, convertedFixes = style.analyze(converted, vibe.cpp.parse(converted):value():rootNode())
assert(#convertedFixes == 2)
assert(convertedFixes[1].text == "/**\r\n * @brief A.\r\n */")
assert(convertedFixes[2].text == "/**\r\n * @param x B.\r\n */")

local triple = "    /// @brief The file containing the range, or empty for in-memory sources.\r\n"
    .. "    /// @return The path.\r\n    int path();\r\n"
local _, tripleFixes = style.analyze(triple, vibe.cpp.parse(triple):value():rootNode())
assert(#tripleFixes == 1)
assert(tripleFixes[1].first:startByte() < tripleFixes[1].last:endByte())
assert(
    tripleFixes[1].text
        == "/**\r\n     * @brief The file containing the range, or empty for in-memory sources.\r\n"
            .. "     * @return The path.\r\n     */\r"
)
return true
