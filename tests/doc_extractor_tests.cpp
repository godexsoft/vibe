#include "core/types.hpp"
#include "parse/detail/doc_extractor.hpp"
#include "util/treesitter_node.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace vibe::testing {
namespace {

using parse::detail::extractAuthoredPage;
using parse::detail::extractDocument;
using parse::detail::extractExplicitDocumentation;

TEST(DocExtractorDetailTest, ExposesParsedCommentAndExtractedDocument)
{
    std::string const comment = "/** A brief description. */";
    parse::detail::DocCommentParser const parser(comment);
    EXPECT_EQ(parser.source(), comment);
    EXPECT_EQ(parser.root().type(), "document");

    SourceRange const location{.file = "host.cpp"};
    parse::detail::DocExtractor extractor(comment, location);
    auto const document = extractor.extract();
    ASSERT_TRUE(document.has_value());
    EXPECT_EQ(document->brief, "A brief description.");
}

constexpr std::size_t kHostByte = 100;
constexpr std::size_t kHostLine = 10;
constexpr std::size_t kHostColumn = 5;

/**
 * Places the comment at line 10, column 5 of a host file, so extracted locations are distinguishable from the
 * comment's bounds.
 */
SourceRange
hosted(std::string_view comment)
{
    auto const newlines = static_cast<std::size_t>(std::ranges::count(comment, '\n'));
    auto const lastNewline = comment.rfind('\n');

    return {
        .file = "host.cpp",
        .start = {.byte = kHostByte, .line = kHostLine, .column = kHostColumn},
        .end = {
            .byte = kHostByte + comment.size(),
            .line = kHostLine + newlines,
            .column = newlines == 0 ? kHostColumn + comment.size() : comment.size() - lastNewline,
        },
    };
}

std::string
describe(SourcePosition const& position)
{
    return std::format("{}:{}@{}", position.line, position.column, position.byte - kHostByte);
}

std::string
describe(SourceRange const& range)
{
    return std::format("{}-{}", describe(range.start), describe(range.end));
}

std::string
describe(std::optional<SourceRange> const& range)
{
    return range.has_value() ? describe(*range) : "none";
}

std::vector<std::string>
describe(std::vector<DocumentationReference> const& references)
{
    std::vector<std::string> described;
    for (auto const& reference : references) {
        std::string kind;
        for (auto const& [flag, name] : {
                 std::pair{reference.isCode, " code"},
                 std::pair{reference.isBold, " bold"},
                 std::pair{reference.isEmphasis, " emphasis"},
                 std::pair{reference.isSubpage, " subpage"},
             }) {
            if (flag)
                kind += name;
        }

        described.push_back(
            std::format(
                "{} [{}{}] {}+{} {}{}",
                reference.target,
                reference.label,
                reference.hasExplicitLabel ? "!" : "",
                reference.offset,
                reference.length,
                describe(reference.location),
                kind
            )
        );
    }

    return described;
}

Document
extract(std::string const& comment)
{
    auto const doc = extractDocument(comment, hosted(comment));
    EXPECT_TRUE(doc.has_value()) << comment;

    return doc.value_or(Document{});
}

std::vector<std::string>
describe(std::vector<DocumentationCodeBlock> const& blocks)
{
    std::vector<std::string> described;
    described.reserve(blocks.size());
    for (auto const& block : blocks)
        described.push_back(std::format("{} [{}] {}", block.language, block.code, describe(block.location)));

    return described;
}

std::vector<std::string>
describe(std::vector<DocumentationTag> const& tags, std::vector<std::vector<DocumentationReference>> const& references)
{
    std::vector<std::string> described;
    for (auto const [index, tag] : std::views::enumerate(tags)) {
        described.push_back(std::format("{} {} [{}] {}", tag.kind, tag.name, tag.description, describe(tag.location)));
        auto const position = static_cast<std::size_t>(index);
        if (position < references.size()) {
            for (auto const& reference : describe(references[position]))
                described.push_back("  " + reference);
        }
    }

    return described;
}

TEST(DocExtractorTest, LocatesBriefAndDescriptionReferences)
{
    auto const doc = extract(
        "/**\n"
        " * @brief Uses \\ref Alpha and [the beta](@ref Beta).\n"
        " *\n"
        " * Details mention `@ref NotRef`, @@ref Escaped, \\p value,\n"
        " * \\b bold, \\e emph and [anchor](#part) with @link Gamma the gamma @endlink.\n"
        " */"
    );
    EXPECT_EQ(doc.brief, "Uses \\ref Alpha and [the beta](@ref Beta).");
    EXPECT_EQ(describe(doc.locations.brief), "11:11@14-11:53@56");
    EXPECT_EQ(
        describe(doc.briefReferences),
        (std::vector<std::string>{
            "Alpha [Alpha] 5+10 11:16@19-11:26@29",
            "Beta [the beta!] 20+21 11:31@34-11:52@55",
        })
    );
    EXPECT_EQ(
        doc.description,
        "Details mention `@ref NotRef`, @@ref Escaped, \\p value,\n"
        "\\b bold, \\e emph and [anchor](#part) with @link Gamma the gamma @endlink."
    );
    EXPECT_EQ(describe(doc.locations.description), "13:4@63-14:77@195");
    EXPECT_EQ(
        describe(doc.descriptionReferences),
        (std::vector<std::string>{
            "value [value] 46+8 13:50@109-13:58@117 code",
            "bold [bold] 56+7 14:4@122-14:11@129 bold",
            "emph [emph] 65+7 14:13@131-14:20@138 emphasis",
            "part [anchor!] 77+15 14:25@143-14:40@158",
            "Gamma [the gamma!] 98+30 14:46@164-14:76@194",
        })
    );
}

TEST(DocExtractorTest, EndsImplicitBriefAtFirstSentenceOutsideCode)
{
    auto const ticks = extract("/** Calls `a. b` and ``c. ` d`` first. Second.\n * More text. */");
    EXPECT_EQ(ticks.brief, "Calls `a. b` and ``c. ` d`` first.");
    EXPECT_EQ(describe(ticks.locations.brief), "10:9@4-10:43@38");
    EXPECT_EQ(ticks.description, "Second.\nMore text.");
    EXPECT_EQ(describe(ticks.locations.description), "10:44@39-11:14@60");

    auto const link = extract("/** Follows @link a.b Go. there @endlink to the end. Rest here. */");
    EXPECT_EQ(link.brief, "Follows @link a.b Go. there @endlink to the end.");
    EXPECT_EQ(describe(link.briefReferences), std::vector<std::string>{"a.b [Go. there!] 8+28 10:17@12-10:45@40"});
    EXPECT_EQ(link.description, "Rest here.");

    auto const details = extract("/**\n * Brief line\n * continues here\n *\n * @details More \\ref Foo.\n */");
    EXPECT_EQ(details.brief, "Brief line\ncontinues here");
    EXPECT_EQ(describe(details.locations.brief), "11:4@7-12:18@35");
    EXPECT_EQ(details.description, "More \\ref Foo.");
    EXPECT_EQ(describe(details.locations.description), "14:13@51-14:27@65");
    EXPECT_EQ(describe(details.descriptionReferences), std::vector<std::string>{"Foo [Foo] 5+8 14:18@56-14:26@64"});
}

TEST(DocExtractorTest, LocatesCodeAndVerbatimBlocks)
{
    auto const doc = extract(
        "/**\n"
        " * Intro.\n"
        " * @code{.cpp}\n"
        " * int x = 1;\n"
        " * @endcode\n"
        " * @verbatim raw text @endverbatim\n"
        " * @code\tint y; @endcode\n"
        " * @verbatim\tq @endverbatim\n"
        " * @codex not code @endcode\n"
        " * \\verbatim\n"
        " * kept\n"
        " * \\endverbatim\n"
        " */"
    );
    EXPECT_EQ(
        describe(doc.codeBlocks),
        (std::vector<std::string>{
            "cpp [int x = 1;] 12:4@17-14:12@54",
            "text [raw text] 15:4@58-15:35@89",
            "cpp [int y;] 16:4@93-16:25@114",
            "text [q] 17:4@118-17:28@142",
            "text [kept] 19:4@174-21:16@207",
        })
    );
}

TEST(DocExtractorTest, LocatesTagsAndTheirReferences)
{
    auto const doc = extract(
        "/**\n"
        " * Brief.\n"
        " * @param[in, out] value The value,\n"
        " *   see \\ref Other.\n"
        " * @tparam T The \\p type.\n"
        " * @see \\a first(), second\n"
        " * @details Extra \\ref Detail.\n"
        " * @par Title\n"
        " *   Body with \\ref Par.\n"
        " * @return The \\b result.\n"
        " */"
    );
    EXPECT_EQ(doc.params.at("value"), "The value,\nsee \\ref Other.");
    EXPECT_EQ(describe(doc.locations.params.at("value")), "12:4@17-13:21@70");
    EXPECT_EQ(
        describe(doc.paramReferences.at("value")), std::vector<std::string>{"Other [Other] 15+10 13:10@59-13:20@69"}
    );
    EXPECT_EQ(doc.parameterDirections.at("value"), "in,out");
    EXPECT_EQ(doc.templateParams.at("T"), "The \\p type.");
    EXPECT_EQ(
        describe(doc.templateParamReferences.at("T")),
        std::vector<std::string>{"type [type] 4+7 14:18@88-14:25@95 code"}
    );
    EXPECT_EQ(
        describe(doc.seeAlso),
        (std::vector<std::string>{
            "first() [first()] 0+0 15:12@108-15:19@115",
            "second [second] 0+0 15:21@117-15:27@123",
        })
    );
    EXPECT_EQ(doc.description, "Extra \\ref Detail.");
    EXPECT_EQ(
        describe(doc.descriptionReferences), std::vector<std::string>{"Detail [Detail] 6+11 16:19@142-16:30@153"}
    );
    EXPECT_EQ(
        describe(doc.tags, doc.tagReferences),
        (std::vector<std::string>{
            "par Title [Body with \\ref Par.] 17:4@158-18:25@193",
            "  Par [Par] 10+8 18:16@184-18:24@192",
            "return  [The \\b result.] 19:4@197-19:26@219",
            "  result [result] 4+9 19:16@209-19:25@218 bold",
        })
    );
}

TEST(DocExtractorTest, LocatesPageMarkup)
{
    auto const comment =
        "/**\n"
        " * @page guide The Guide\n"
        " * Intro \\ref Foo.\n"
        " * @section intro Intro \\ref Hidden\n"
        " * Text [link](@ref Bar).\n"
        " * @image html pic.png \"Caption \\ref Masked\"\n"
        " * @snippet file.cpp block\n"
        " * @anchor here\n"
        " */";
    auto const page = extractAuthoredPage(comment, hosted(comment), "ns");

    ASSERT_TRUE(page.has_value());
    EXPECT_EQ(page->id, "guide");
    EXPECT_EQ(page->title, "The Guide");
    EXPECT_EQ(describe(page->location), "11:4@7-11:25@28");
    EXPECT_EQ(
        page->doc.description,
        "Intro \\ref Foo.\n@section intro Intro \\ref Hidden\nText [link](@ref Bar).\n"
        "@image html pic.png \"Caption \\ref Masked\"\n@snippet file.cpp block\n@anchor here"
    );

    EXPECT_EQ(describe(page->doc.locations.description), "12:1@29-18:2@199");
    EXPECT_EQ(
        describe(page->doc.descriptionReferences),
        (std::vector<std::string>{"Foo [Foo] 6+8 12:10@38-12:18@46", "Bar [link!] 54+16 14:9@92-14:25@108"})
    );

    std::vector<std::string> anchors;
    anchors.reserve(page->anchors.size());
    for (auto const& anchor : page->anchors) {
        anchors.push_back(
            std::format(
                "{} {} [{}] {}+{} {}",
                anchor.level,
                anchor.id,
                anchor.title,
                anchor.offset,
                anchor.length,
                describe(anchor.location)
            )
        );
    }

    EXPECT_EQ(
        anchors,
        (std::vector<std::string>{
            "1 intro [Intro \\ref Hidden] 16+32 13:4@51-13:36@83",
            "0 here [] 138+12 17:4@185-17:16@197",
        })
    );

    std::vector<std::string> images;
    images.reserve(page->doc.images.size());
    for (auto const& image : page->doc.images) {
        images.push_back(
            std::format("{} {}+{} {}", image.url, image.offset.value_or(0), image.length, describe(image.location))
        );
    }

    EXPECT_EQ(images, std::vector<std::string>{"pic.png 72+41 15:4@113-15:45@154"});

    std::vector<std::string> includes;
    includes.reserve(page->doc.includedCode.size());
    for (auto const& include : page->doc.includedCode) {
        includes.push_back(
            std::format(
                "{} {}+{} {}", include.file, include.offset.value_or(0), include.length, describe(include.location)
            )
        );
    }

    EXPECT_EQ(includes, std::vector<std::string>{"file.cpp 114+23 16:4@158-16:27@181"});
}

TEST(DocExtractorTest, UnquotesExplicitFileTargets)
{
    for (auto const& [comment, target] : {
             std::pair{"/** @file \"my file.h\"\n * Brief. */", "my file.h"},
             std::pair{"/** @file \"\" */", ""},
             std::pair{"/** @file \"open.h */", "\"open.h"},
             std::pair{"/** @file close.h\" */", "close.h\""},
             std::pair{"/** @fn \"f\" */", "\"f\""},
         }) {
        auto const documentation = extractExplicitDocumentation(comment, hosted(comment), "");
        ASSERT_TRUE(documentation.has_value()) << comment;
        EXPECT_EQ(documentation->target, target) << comment;
    }
}

TEST(DocExtractorTest, RewritesListAndLineBreakCommands)
{
    auto const doc = extract(
        "/**\n"
        " * @brief Items.\n"
        " *\n"
        " * @li one\n"
        " * @arg two\n"
        " * line @n break, x@ny, line@n and `a @n b`\n"
        " * end @n\n"
        " */"
    );
    EXPECT_EQ(doc.description, "-   one\n-    two\nline \\\n break, x@ny, line@n and `a @n b`\nend   ");
}

TEST(DocExtractorTest, LocatesCopyDirectives)
{
    auto const doc = extract("/** @copybrief Foo::f()\n * Own text.\n * @copydetails Bar */");
    std::vector<std::string> copies;
    copies.reserve(doc.copyDirectives.size());

    for (auto const& copy : doc.copyDirectives)
        copies.push_back(std::format("{} {} {}", static_cast<int>(copy.kind), copy.target, describe(copy.location)));

    EXPECT_EQ(copies, (std::vector<std::string>{"1 Foo::f() 10:9@4-10:28@23", "2 Bar 12:4@40-12:20@56"}));
}

TEST(DocExtractorTest, StripsMarkersFromTrailingLineComments)
{
    auto const doc = extract("///< First.\n///< Second.");
    EXPECT_EQ(doc.brief, "First.");
    EXPECT_EQ(doc.description, "Second.");
}

TEST(DocExtractorTest, DistinguishesInlineReferencesFromImagesAndCode)
{
    auto const doc = extract(
        "/** @brief See [good](#part), ![image](#hidden), [bad](#two words),\n"
        " * `[@ref Code](@ref Ignored)` and [named](@ref Target).\n"
        " * @details Use @p value, @b strong, @em emphasis, and @ref Last. */"
    );

    EXPECT_EQ(describe(doc.briefReferences), (std::vector<std::string>{"part [good!] 4+13 10:20@15-10:33@28"}));

    std::vector<std::string> targets;
    targets.reserve(doc.descriptionReferences.size());
    for (auto const& reference : doc.descriptionReferences)
        targets.push_back(reference.target);

    EXPECT_EQ(targets, (std::vector<std::string>{"Target", "value", "strong", "emphasis", "Last"}));
    EXPECT_EQ(doc.descriptionReferences.front().label, "named");
}

TEST(DocExtractorTest, RejectsInvalidPageIdsAndPreservesMainPageTitles)
{
    for (auto const& [comment, id, title, invalid] : {
             std::tuple{"/** @page good_id Good title\n * Body. */", "good_id", "Good title", false},
             std::tuple{"/** @page bad-id Bad title\n * Body. */", "bad-id", "Bad title", true},
             std::tuple{"/** @page  Empty id\n * Body. */", "Empty", "id", false},
             std::tuple{"/** @mainpage notitle\n * Body. */", "index", "", false},
         }) {
        auto const page = extractAuthoredPage(comment, hosted(comment), "");
        ASSERT_TRUE(page.has_value()) << comment;
        EXPECT_EQ(page->id, id) << comment;
        EXPECT_EQ(page->title, title) << comment;
        EXPECT_EQ(page->diagnostic.has_value(), invalid) << comment;
    }
}

TEST(DocExtractorTest, ExtractsMetadataCommandsAndKeepsTheirReferences)
{
    auto const doc = extract(
        "/** @brief Summary.\n"
        " * @internal\n"
        " * @callgraph\n"
        " * @return See \\ref Result.\n"
        " * @deprecated Use \\ref Replacement.\n"
        " * @since 2.0\n"
        " * @version 3.0\n"
        " * @bug Broken on old systems.\n"
        " * @image html pic.png \"A picture\"\n"
        " * @include sample.cpp\n"
        " */"
    );

    EXPECT_TRUE(doc.isInternal);
    EXPECT_EQ(
        describe(doc.tags, doc.tagReferences),
        (std::vector<std::string>{
            "callgraph  [] 12:4@36-12:14@46",
            "return  [See \\ref Result.] 13:4@50-13:28@74",
            "  Result [Result] 4+11 13:16@62-13:27@73",
            "deprecated  [Use \\ref Replacement.] 14:4@78-14:37@111",
            "  Replacement [Replacement] 4+16 14:20@94-14:36@110",
            "since  [2.0] 15:4@115-15:14@125",
            "version  [3.0] 16:4@129-16:16@141",
            "bug  [Broken on old systems.] 17:4@145-17:31@172",
        })
    );

    ASSERT_EQ(doc.images.size(), 1);
    EXPECT_EQ(doc.images[0].url, "pic.png");
    ASSERT_EQ(doc.includedCode.size(), 1);
    EXPECT_EQ(doc.includedCode[0].file, "sample.cpp");
}

TEST(DocExtractorTest, ReadsReferenceSelectorsWithOperatorsAndQualifiers)
{
    for (auto const& [comment, expected] : {
             std::pair{"/** @brief See \\ref operator== here. */", "operator== [operator==] 4+15 10:20@15-10:35@30"},
             std::pair{"/** @brief See \\ref Foo> bar. */", "Foo [Foo] 4+8 10:20@15-10:28@23"},
             std::pair{"/** @brief See \\ref a- b here. */", "a [a] 4+6 10:20@15-10:26@21"},
             std::pair{"/** @brief See \\ref Foo const thing. */", "Foo [Foo] 4+8 10:20@15-10:28@23"},
             std::pair{"/** @brief See \\ref f() && x. */", "f() && [f() &&] 4+11 10:20@15-10:31@26"},
             std::pair{"/** @brief See \\ref f() & x. */", "f() & [f() &] 4+10 10:20@15-10:30@25"},
             std::pair{"/** @brief See \\ref f() const x. */", "f() const [f() const] 4+14 10:20@15-10:34@29"},
             std::pair{"/** @brief See \\ref f() volatile x. */", "f() volatile [f() volatile] 4+17 10:20@15-10:37@32"},
         }) {
        EXPECT_EQ(describe(extract(comment).briefReferences), std::vector<std::string>{expected}) << comment;
    }

    EXPECT_TRUE(extract("/** @brief See \\ref -x here. */").briefReferences.empty());
    EXPECT_EQ(
        describe(extract("/// See \\ref a-").descriptionReferences),
        std::vector<std::string>{"a [a] 4+6 10:13@8-10:19@14"}
    );
    EXPECT_EQ(
        describe(extract("/** @brief See \\ref operator<< and \\ref ns::operator+= and \\ref operator() too. */")
                     .briefReferences),
        (std::vector<std::string>{
            "operator<< [operator<<] 4+15 10:20@15-10:35@30",
            "ns::operator+= [ns::operator+=] 24+19 10:40@35-10:59@54",
            "operator() [operator()] 48+15 10:64@59-10:79@74",
        })
    );
}

TEST(DocExtractorTest, RewritesOnlyUnescapedLineBreaksOutsideCode)
{
    auto const escapes = extract("/**\n * @brief B.\n *\n * a @@n b and c \\@n d and e @nope f and g \\\\n h\n */");
    EXPECT_EQ(escapes.description, "a @@n b and c \\@n d and e @nope f and g \\\\n h");
    EXPECT_EQ(describe(escapes.locations.description), "13:4@23-13:49@68");

    auto const fenced = extract("/**\n * @brief B.\n *\n * Text\n * ```\n * a\n * b @n c\n * ```\n * after @n x\n */");
    EXPECT_EQ(fenced.description, "Text\n```\na\nb @n c\n```\nafter \\\n x");
    EXPECT_EQ(describe(fenced.locations.description), "13:4@23-18:14@70");
}

TEST(DocExtractorTest, EndsJavadocBriefAfterCodeSpansAndLinks)
{
    auto const code = extract("/** Calls `x`. Second sentence. */");
    EXPECT_EQ(code.brief, "Calls `x`.");
    EXPECT_EQ(code.description, "Second sentence.");

    auto const link = extract("/** See @link a.b label @endlink. More. */");
    EXPECT_EQ(link.brief, "See @link a.b label @endlink.");
    EXPECT_EQ(describe(link.locations.brief), "10:9@4-10:38@33");
    EXPECT_EQ(link.description, "More.");
}

TEST(DocExtractorTest, ShiftsReferencesAfterCopiedBriefAndDetails)
{
    auto const copied = extract("/** @copybrief Foo\n * Own brief with \\ref A.\n * More \\ref B here. */");
    EXPECT_FALSE(copied.brief.has_value());
    EXPECT_EQ(copied.description, "Own brief with \\ref A.\n\nMore \\ref B here.");
    EXPECT_EQ(
        describe(copied.descriptionReferences),
        (std::vector<std::string>{"A [A] 15+6 11:19@37-11:25@43", "B [B] 29+6 12:9@53-12:15@59"})
    );

    auto const details = extract("/** Brief.\n *\n * Desc \\ref A.\n * @details More \\ref X.\n */");
    EXPECT_EQ(details.description, "Desc \\ref A.\n\nMore \\ref X.");
    EXPECT_EQ(
        describe(details.descriptionReferences),
        (std::vector<std::string>{"A [A] 5+6 12:9@22-12:15@28", "X [X] 19+6 13:18@47-13:24@53"})
    );
}

TEST(DocExtractorTest, LocatesPageMarkupOnLastAndIndentedLines)
{
    auto const describePage = [](std::string const& comment) {
        auto const page = extractAuthoredPage(comment, hosted(comment), "ns");
        EXPECT_TRUE(page.has_value()) << comment;

        std::vector<std::string> described;
        if (!page.has_value())
            return described;

        for (auto const& anchor : page->anchors)
            described.push_back(std::format("anchor {} {}+{}", anchor.id, anchor.offset, anchor.length));

        for (auto const& image : page->doc.images) {
            described.push_back(
                std::format(
                    "image {} {}+{} {}", image.url, image.offset.value_or(0), image.length, describe(image.location)
                )
            );
        }

        for (auto const& include : page->doc.includedCode) {
            described
                .push_back(std::format("include {} {}+{}", include.file, include.offset.value_or(0), include.length));
        }

        for (auto const& reference : describe(page->doc.descriptionReferences))
            described.push_back("ref " + reference);

        return described;
    };

    EXPECT_EQ(
        describePage("/** @page p T\n * a\n * @image html pic.png */"),
        std::vector<std::string>{"image pic.png 2+19 12:4@22-12:23@41"}
    );
    EXPECT_EQ(
        describePage("/** @page p T\n * Intro.\n * @include f.cpp\n * Then \\ref Bar.\n */"),
        (std::vector<std::string>{"include f.cpp 7+14", "ref Bar [Bar] 27+8 13:9@50-13:17@58"})
    );
    EXPECT_EQ(
        describePage("/** @page p T\n * Intro.\n * @snippet file.cpp \\ref Masked\n * Then \\ref Bar.\n */"),
        (std::vector<std::string>{"include file.cpp 7+29", "ref Bar [Bar] 42+8 13:9@65-13:17@73"})
    );
    EXPECT_EQ(
        describePage(
            "/** @page p T\n * Intro.\n *   @section s Indented\n *   @image html i.png\n *   @include i.cpp\n * "
            "End.\n */"
        ),
        (std::vector<std::string>{
            "anchor s 9+19",
            "image i.png 31+17 13:6@54-13:23@71",
            "include i.cpp 51+14",
        })
    );
}

TEST(DocExtractorTest, HandlesInlineMarkupAtTextBoundaries)
{
    EXPECT_EQ(extract("/// Ends with marker @").description, "Ends with marker @");
    EXPECT_EQ(extract("/// Brief ends @").description, "Brief ends @");

    auto const unclosed = extract("/** @brief B.\n * See [x](@ref Foo */");
    EXPECT_EQ(unclosed.description, "See [x](@ref Foo");
    EXPECT_EQ(describe(unclosed.locations.description), "11:4@17-11:22@35");
    EXPECT_EQ(describe(unclosed.descriptionReferences), std::vector<std::string>{"Foo [Foo] 8+8 11:12@25-11:20@33"});

    EXPECT_EQ(
        describe(extract("/** [label](@ref X) text. */").briefReferences),
        std::vector<std::string>{"X [label!] 0+15 10:9@4-10:24@19"}
    );
    EXPECT_EQ(
        describe(extract("/** @brief See ![img](@ref Pic) here. */").briefReferences),
        std::vector<std::string>{"Pic [Pic] 11+8 10:27@22-10:35@30"}
    );
    EXPECT_EQ(
        describe(extract("/** @brief B.\n *\n * See [f()](#part) here.\n */").descriptionReferences),
        std::vector<std::string>{"part [f()!] 4+12 12:8@24-12:20@36"}
    );
    EXPECT_EQ(
        describe(extract("/** [x](#a) start. */").briefReferences),
        std::vector<std::string>{"a [x!] 0+7 10:9@4-10:16@11"}
    );
    EXPECT_EQ(
        describe(extract("/// Uses `code`@b bold here.").briefReferences),
        std::vector<std::string>{"bold [bold] 11+7 10:20@15-10:27@22 bold"}
    );
}

TEST(DocExtractorTest, ReadsSingleLineCodeBlocksAfterTheirLanguage)
{
    auto const doc = extract("/**\n * Brief.\n * @code{.py} x = 1 @endcode\n * @code{.cpp}\n * y;\n * @endcode\n */");
    EXPECT_EQ(
        describe(doc.codeBlocks),
        (std::vector<std::string>{"cpp [x = 1] 12:4@17-12:29@42", "cpp [y;] 13:4@46-15:12@75"})
    );
}

TEST(DocExtractorTest, LocatesReferencesOnTagContinuationLines)
{
    auto const doc = extract("/** @brief B.\n * @retval 0 \\ref Ok value\n *   and \\ref More.\n */");
    EXPECT_EQ(
        describe(doc.tags, doc.tagReferences),
        (std::vector<std::string>{
            "retval 0 [\\ref Ok value\nand \\ref More.] 11:4@17-12:20@60",
            "  Ok [Ok] 0+7 11:14@27-11:21@34",
            "  More [More] 18+9 12:10@50-12:19@59",
        })
    );
}

TEST(DocExtractorTest, LocatesImageAndIncludeCommands)
{
    auto const doc =
        extract("/** @brief B.\n * @image html pic.png \"Cap\"\n * @include sample.cpp\n * @snippet s.cpp tag\n */");
    std::vector<std::string> described;
    described.reserve(doc.images.size() + doc.includedCode.size());

    for (auto const& image : doc.images)
        described.push_back(std::format("{} {}", image.url, describe(image.location)));

    for (auto const& include : doc.includedCode)
        described.push_back(std::format("{} {}", include.file, describe(include.location)));

    EXPECT_EQ(
        described,
        (std::vector<std::string>{
            "pic.png 11:4@17-11:29@42",
            "sample.cpp 12:4@46-12:23@65",
            "s.cpp 13:4@69-13:22@87",
        })
    );
}

}  // namespace
}  // namespace vibe::testing
