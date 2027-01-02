#include "context/callable_identity.hpp"
#include "context/context_merger.hpp"
#include "context/symbol_resolver.hpp"
#include "core/constants.hpp"
#include "core/types.hpp"
#include "parse/detail/doc_extractor.hpp"
#include "parse/scanner.hpp"
#include "parse/source_processing.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * @brief Automated tests for Vibe.
 *
 * Exercises parsing, context merging, file discovery, template rendering, and the Lua integration.
 */
namespace vibe::testing {

TEST(TreeSitterNavigation, ReturnsEmptyOptionalForMissingNodes)
{
    auto tree = parse::parseCpp(SourceText{"int value;"});
    ASSERT_TRUE(tree.has_value());

    auto const root = tree->rootNode();
    EXPECT_FALSE(root.parent());
    EXPECT_FALSE(root.child(root.childCount()));
    EXPECT_FALSE(root.namedChild(root.namedChildCount()));
    if constexpr (sizeof(std::size_t) > sizeof(std::uint32_t)) {
        constexpr std::size_t kOutOfRangeIndex =
            static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()) + 1;
        EXPECT_FALSE(root.child(kOutOfRangeIndex));
        EXPECT_FALSE(root.namedChild(kOutOfRangeIndex));
    }

    auto declaration = root.namedChild(0);
    ASSERT_TRUE(declaration.has_value());
    EXPECT_TRUE(declaration->parent());
    EXPECT_FALSE(declaration->nextNamedSibling());
}

std::string
sampleCode(std::string const& code)
{
    return code;
}

class ScannerTestFixture : public ::testing::Test {
protected:
    static Context
    scanCode(std::string const& code)
    {
        Scanner scanner(SourceText{code});
        return scanner.scan().value();
    }

    static void
    expectNamespace(Context const& ctx, std::string const& name)
    {
        auto const it = std::ranges::find_if(ctx.namespaces, [&](auto const& ns) { return ns.name == name; });
        ASSERT_NE(it, ctx.namespaces.end()) << "Expected namespace " << name << " not found";
    }

    static void
    expectClass(Context const& ctx, std::string const& name)
    {
        auto const it = std::ranges::find_if(ctx.classes, [&](auto const& c) { return c.name == name; });
        ASSERT_NE(it, ctx.classes.end()) << "Expected class " << name << " not found";
    }

    static void
    expectStruct(Context const& ctx, std::string const& name)
    {
        auto const it = std::ranges::find_if(ctx.structs, [&](auto const& s) { return s.name == name; });
        ASSERT_NE(it, ctx.structs.end()) << "Expected struct " << name << " not found";
    }

    static void
    expectFunction(Context const& ctx, std::string const& name)
    {
        auto const it = std::ranges::find_if(ctx.functions, [&](auto const& f) {
            return f.name == name
                || (f.name.contains(constants::kNamespaceDelimiter)
                    && f.name.substr(f.name.find_last_of(constants::kNamespaceDelimiter) + 1) == name);
        });
        ASSERT_NE(it, ctx.functions.end()) << "Expected function " << name << " not found";
    }

    static void
    expectMemberFunction(Context const& ctx, std::string const& className, std::string const& name)
    {
        auto const it = std::ranges::find_if(ctx.memberFunctions, [&](auto const& f) {
            return f.className == className && f.name == name;
        });
        ASSERT_NE(it, ctx.memberFunctions.end())
            << "Expected member function "
            << className
            << constants::kNamespaceDelimiter
            << name
            << " not found";
    }

    static void
    expectMemberFunctionWithModifiers(
        Context const& ctx,
        std::string const& className,
        std::string const& name,
        bool isStatic,
        bool isVirtual,
        bool isConst,
        bool isPureVirtual
    )
    {
        auto const it = std::ranges::find_if(ctx.memberFunctions, [&](auto const& f) {
            return f.className == className && f.name == name;
        });
        ASSERT_NE(it, ctx.memberFunctions.end())
            << "Expected member function "
            << className
            << constants::kNamespaceDelimiter
            << name
            << " not found";

        EXPECT_EQ(it->isStatic, isStatic)
            << "Static modifier mismatch for "
            << className
            << constants::kNamespaceDelimiter
            << name;
        EXPECT_EQ(it->isVirtual, isVirtual)
            << "Virtual modifier mismatch for "
            << className
            << constants::kNamespaceDelimiter
            << name;
        EXPECT_EQ(it->isConst, isConst)
            << "Const modifier mismatch for "
            << className
            << constants::kNamespaceDelimiter
            << name;
        EXPECT_EQ(it->isPureVirtual, isPureVirtual)
            << "Pure virtual modifier mismatch for "
            << className
            << constants::kNamespaceDelimiter
            << name;
    }

    static void
    expectConstructor(Context const& ctx, std::string const& className)
    {
        auto const it = std::ranges::find_if(ctx.memberFunctions, [&](auto const& f) {
            return f.className == className
                && f.name == className.substr(className.find_last_of(constants::kNamespaceDelimiter) + 1)
                && f.isConstructor;
        });
        ASSERT_NE(it, ctx.memberFunctions.end()) << "Expected constructor for " << className << " not found";
    }

    static void
    expectDestructor(Context const& ctx, std::string const& className)
    {
        std::string baseName = className.substr(className.find_last_of(constants::kNamespaceDelimiter) + 1);
        auto const it = std::ranges::find_if(ctx.memberFunctions, [&](auto const& f) {
            return f.className == className && f.name == "~" + baseName && f.isDestructor;
        });
        ASSERT_NE(it, ctx.memberFunctions.end()) << "Expected destructor for " << className << " not found";
    }

    static void
    expectDocumented(Context const& ctx, std::string const& className)
    {
        auto const it = std::ranges::find_if(ctx.classes, [&](auto const& c) { return c.name == className; });
        ASSERT_NE(it, ctx.classes.end()) << "Expected class " << className << " not found";
        ASSERT_TRUE(it->doc.has_value()) << "Expected class " << className << " to be documented";
    }

    static void
    expectDocumentedMemberFunction(Context const& ctx, std::string const& className, std::string const& name)
    {
        auto const it = std::ranges::find_if(ctx.memberFunctions, [&](auto const& f) {
            return f.className == className && f.name == name;
        });
        ASSERT_NE(it, ctx.memberFunctions.end())
            << "Expected member function "
            << className
            << constants::kNamespaceDelimiter
            << name
            << " not found";
        ASSERT_TRUE(it->doc.has_value())
            << "Expected member function "
            << className
            << constants::kNamespaceDelimiter
            << name
            << " to be documented";
    }

    static void
    expectDocumentedFunction(Context const& ctx, std::string const& name)
    {
        auto const it = std::ranges::find_if(ctx.functions, [&](auto const& f) {
            return f.name == name
                || (f.name.contains(constants::kNamespaceDelimiter)
                    && f.name.substr(f.name.find_last_of(constants::kNamespaceDelimiter) + 1) == name);
        });
        ASSERT_NE(it, ctx.functions.end()) << "Expected function " << name << " not found";
        ASSERT_TRUE(it->doc.has_value()) << "Expected function " << name << " to be documented";
    }
};

TEST_F(ScannerTestFixture, CollectsConstructorCallForms)
{
    auto const ctx = scanCode(R"CPP(
namespace sample { class Journal { public: Journal() = delete; explicit Journal(int& sink) : sink_(&sink) {} int* sink_; }; }
class Derived : public sample::Journal { public: explicit Derived(int& sink) : sample::Journal(sink) {} };
sample::Journal make(int& sink) { return sample::Journal{sink}; }
void use(int& sink) { sample::Journal value{sink}; auto copy = sample::Journal(sink); auto ptr = new sample::Journal(sink); }
)CPP");
    auto const hasConstruction = [](auto const& function) {
        return std::ranges::any_of(function.calls, [](CallReference const& call) {
            return call.name == "sample::Journal" && call.argumentCount == 1 && call.constructor;
        });
    };
    auto const make =
        std::ranges::find_if(ctx.functions, [](Function const& function) { return function.name == "::make"; });
    auto const use =
        std::ranges::find_if(ctx.functions, [](Function const& function) { return function.name == "::use"; });
    ASSERT_NE(make, ctx.functions.end());
    ASSERT_NE(use, ctx.functions.end());
    EXPECT_TRUE(hasConstruction(*make));
    EXPECT_TRUE(hasConstruction(*use));
    auto const derived = std::ranges::find_if(ctx.memberFunctions, [](MemberFunction const& member) {
        return member.className == "::Derived" && member.name == "Derived";
    });
    ASSERT_NE(derived, ctx.memberFunctions.end());
    EXPECT_TRUE(hasConstruction(*derived));
}

TEST_F(ScannerTestFixture, ParsesEmptyReferenceAndPointerFunctionDeclarations)
{
    auto const ctx = scanCode(R"CPP(
namespace util::build {
std::string const& getVersion();
std::string* getVersionPointer();
std::string const& current = getVersion();
}
)CPP");
    auto const function = std::ranges::find_if(ctx.functions, [](Function const& item) {
        return item.name == "::util::build::getVersion";
    });
    ASSERT_NE(function, ctx.functions.end());
    EXPECT_EQ(function->returnType, "std::string const&");
    EXPECT_TRUE(function->parameters.empty());
    EXPECT_TRUE(std::ranges::any_of(ctx.functions, [](Function const& item) {
        return item.name == "::util::build::getVersionPointer" && item.returnType == "std::string*";
    }));
    EXPECT_FALSE(std::ranges::any_of(ctx.variables, [](Variable const& item) {
        return item.name == "::util::build::getVersion";
    }));
    EXPECT_TRUE(std::ranges::any_of(ctx.variables, [](Variable const& item) {
        return item.name == "::util::build::current";
    }));
}

TEST_F(ScannerTestFixture, CollectsSimpleCallArgumentAndParameterReceiverTypes)
{
    auto const ctx = scanCode(R"CPP(
struct Plan { void execute(); };
template <typename T> void run(T const& plan) { plan.execute(); }
void demo() { Plan plan; run(plan); }
)CPP");
    auto const run =
        std::ranges::find_if(ctx.functions, [](Function const& function) { return function.name == "::run"; });
    auto const demo =
        std::ranges::find_if(ctx.functions, [](Function const& function) { return function.name == "::demo"; });
    ASSERT_NE(run, ctx.functions.end());
    ASSERT_NE(demo, ctx.functions.end());
    ASSERT_EQ(run->calls.size(), 1);
    EXPECT_EQ(run->calls.front().receiverType, "T const&");
    auto const call =
        std::ranges::find_if(demo->calls, [](CallReference const& candidate) { return candidate.name == "run"; });
    ASSERT_NE(call, demo->calls.end());
    ASSERT_EQ(call->argumentTypes.size(), 1);
    EXPECT_EQ(call->argumentTypes.front(), "Plan");
}

TEST_F(ScannerTestFixture, CallgraphCollectsCallsInsideLocalLambda)
{
    auto const ctx = scanCode(R"CPP(
void work();
void later();
struct Service { void serve(); };
/** @callgraph */
void acquire() { auto callback = [] { work(); std::shared_ptr<Service> service; service->serve(); }; run(callback); }
void schedule() { auto callback = [] { later(); }; run(callback); }
)CPP");
    auto const acquire =
        std::ranges::find_if(ctx.functions, [](Function const& function) { return function.name == "::acquire"; });
    auto const schedule =
        std::ranges::find_if(ctx.functions, [](Function const& function) { return function.name == "::schedule"; });
    ASSERT_NE(acquire, ctx.functions.end());
    ASSERT_NE(schedule, ctx.functions.end());
    EXPECT_TRUE(std::ranges::any_of(acquire->calls, [](CallReference const& call) { return call.name == "work"; }));
    EXPECT_TRUE(std::ranges::any_of(acquire->calls, [](CallReference const& call) {
        return call.name == "service->serve" && call.receiverType == "Service";
    }));
    EXPECT_FALSE(std::ranges::any_of(schedule->calls, [](CallReference const& call) { return call.name == "later"; }));
}

class CommentCommandTest : public ScannerTestFixture {};

TEST_F(CommentCommandTest, ParsesDocComments)
{
    auto ctx = scanCode(R"(
        /**
         * @brief A brief description
         * This is a documentation comment.
         */
        void someFunction() {}

        // This is a regular comment
        int x = 5;
    )");

    ASSERT_EQ(ctx.comments.size(), 1);
    EXPECT_TRUE(ctx.comments[0].text.contains("This is a documentation comment"));
}

TEST_F(CommentCommandTest, ReadsLlvmInlineCommandsAndTrailingProse)
{
    EXPECT_FALSE(parse::detail::isLineDocComment("//// CachingVPExpander {"));

    for (auto const comment : {
             "/** Plain description. */",
             "/// Plain description.",
             "/**< Plain description. */",
             "/**< True if unordered, greater than, or equal. */",
             "/**< True if unordered, greater than, or equal */",
             "/// Merge \\p Other into the currently assumed simplified value",
             "/// Merge @p Other into the currently assumed simplified value",
             "/// @p Value - The value to emit.",
             R"(/// Compute the range of \p Coeff * X for \p Lower <=s X <=s \p Upper.)",
             "///  0:  r: cr + ar * br",
         }) {
        auto const doc = parse::detail::extractDocument(comment, {});
        EXPECT_TRUE(doc.has_value()) << comment;
        if (doc.has_value()) {
            EXPECT_TRUE(doc->brief.has_value() || doc->description.has_value()) << comment;
            auto const content = doc->brief.value_or("") + doc->description.value_or("");
            if (std::string_view(comment) == "/**< True if unordered, greater than, or equal */")
                EXPECT_EQ(content, "True if unordered, greater than, or equal");

            if (std::string_view(comment).contains("\\p") || std::string_view(comment).contains("@p")) {
                EXPECT_TRUE(content.contains("\\p") || content.contains("@p")) << comment;
                auto const hasCodeReference = [&](auto const& reference) { return reference.isCode; };
                EXPECT_TRUE(
                    std::ranges::any_of(doc->briefReferences, hasCodeReference)
                    || std::ranges::any_of(doc->descriptionReferences, hasCodeReference)
                ) << comment;
            }
        }
    }
}

TEST_F(CommentCommandTest, AcceptsCapitalizedReturnCommands)
{
    for (auto const command : {"Return", "Returns"}) {
        auto const source = std::format("/// \\{} true if successful.", command);
        auto const doc = parse::detail::extractDocument(source, {});
        ASSERT_TRUE(doc.has_value());
        ASSERT_EQ(doc->tags.size(), 1);
        EXPECT_EQ(doc->tags[0].kind, "return");
        EXPECT_EQ(doc->tags[0].description, "true if successful.");
    }
}

TEST_F(CommentCommandTest, ReadsItalicSeeAlsoAndBugCommands)
{
    auto const doc = parse::detail::extractDocument(
        "/// Remove by reference.\n/// \\see \\a erase(), \\a removeAndDispose().\n/// \\bug "
        "Primary templates are "
        "absent.",
        {}
    );
    ASSERT_TRUE(doc.has_value());
    ASSERT_EQ(doc->seeAlso.size(), 2);
    EXPECT_EQ(doc->seeAlso[0].target, "erase()");
    EXPECT_EQ(doc->seeAlso[1].target, "removeAndDispose()");
    ASSERT_EQ(doc->tags.size(), 1);
    EXPECT_EQ(doc->tags[0].kind, "bug");
    EXPECT_EQ(doc->tags[0].description, "Primary templates are absent.");
}

TEST_F(CommentCommandTest, TreatsHyphenatedAtWordAsProse)
{
    auto const doc =
        parse::detail::extractDocument("/// @property-specific behavior for doing lvalue-to-rvalue conversion.", {});
    ASSERT_TRUE(doc.has_value());
    ASSERT_TRUE(doc->brief.has_value());
    EXPECT_EQ(*doc->brief, "@property-specific behavior for doing lvalue-to-rvalue conversion.");
}

TEST_F(CommentCommandTest, KeepsCodeExampleWithExtensibleRttiComment)
{
    auto const ctx = scanCode(R"CPP(
/// Inheritance utility for extensible RTTI.
///
/// Multiple inheritance is supported.
///
/// @code{.cpp}
/// class MyType : public RTTIExtends<MyType, RTTIRoot> {
/// public:
///   static char ID;
/// };
///
/// class MyDerivedType : public RTTIExtends<MyDerivedType, MyType> {
/// public:
///   static char ID;
/// };
///
/// @endcode
///
template <typename ThisT, typename ParentT>
class RTTIExtends : public ParentT {};
)CPP");
    ASSERT_EQ(ctx.comments.size(), 1);
    EXPECT_TRUE(ctx.comments[0].text.contains("@code{.cpp}"));
    EXPECT_TRUE(ctx.comments[0].text.contains("@endcode"));
    auto const doc = parse::detail::extractDocument(ctx.comments[0].text, ctx.comments[0].location);
    ASSERT_TRUE(doc.has_value());
    EXPECT_EQ(doc->brief, "Inheritance utility for extensible RTTI.");
    EXPECT_FALSE(doc->codeBlocks.empty());
}

TEST_F(CommentCommandTest, ReadsCodeOnlyAndVerbatimComments)
{
    auto const inlineCode = parse::detail::extractDocument("///< \\code /// stuff \\endcode", {});
    ASSERT_TRUE(inlineCode.has_value());
    ASSERT_EQ(inlineCode->codeBlocks.size(), 1);
    EXPECT_EQ(inlineCode->codeBlocks[0].code, "/// stuff");

    auto const verbatim = parse::detail::extractDocument(
        "/// \\verbatim\n/// [C11] atomic-specifier:\n///     _Atomic ( type-name )\n/// "
        "\\endverbatim",
        {}
    );
    ASSERT_TRUE(verbatim.has_value());
    ASSERT_EQ(verbatim->codeBlocks.size(), 1);
    EXPECT_EQ(verbatim->codeBlocks[0].language, "text");
    EXPECT_TRUE(verbatim->codeBlocks[0].code.contains("atomic-specifier:"));
}

TEST_F(CommentCommandTest, ReadsShortPunctuationHeavyProse)
{
    for (auto const comment : {"/// [[...]]", "///< [a = b]", "/// [BoundsSafety] Represents a parent type."}) {
        auto const doc = parse::detail::extractDocument(comment, {});
        ASSERT_TRUE(doc.has_value());
        EXPECT_TRUE(doc->brief.has_value() || doc->description.has_value()) << comment;
    }
}

TEST_F(CommentCommandTest, ReadsGroupMarkerWithTrailingDescription)
{
    auto const ctx = scanCode(R"CPP(struct Group {
///@{ Members in this group.
void first();
void second();
///@}
void outside();
};)CPP");
    ASSERT_EQ(ctx.memberFunctions.size(), 3);
    EXPECT_TRUE(ctx.memberFunctions[0].memberGroupLocation.has_value());
    EXPECT_TRUE(ctx.memberFunctions[1].memberGroupLocation.has_value());
    EXPECT_FALSE(ctx.memberFunctions[2].memberGroupLocation.has_value());
}

TEST_F(CommentCommandTest, IgnoresAsteriskSeparatorBeforeNamespace)
{
    auto const ctx = scanCode(R"CPP(/* Loan */
/******************************************************************************/
namespace loan {}
/** Documented namespace. */
namespace documented {}
)CPP");
    ASSERT_EQ(ctx.namespaces.size(), 2);
    EXPECT_FALSE(ctx.namespaces[0].doc.has_value());
    ASSERT_TRUE(ctx.namespaces[1].doc.has_value());
    EXPECT_EQ(ctx.namespaces[1].doc->brief, "Documented namespace.");
    ASSERT_EQ(ctx.comments.size(), 1);
}

TEST_F(CommentCommandTest, ConditionalSectionsAndSlashSeparatorsFollowDoxygenDefaults)
{
    auto const ctx = scanCode(
        R"CPP(////////////////////////////////////////////////////////////////////////////////
namespace api {
/** @cond INTERNAL */
void hidden();
/** @cond YES */
void stillHidden();
/** @endcond */
/** @endcond */
/** @cond YES */
void visible();
/** @endcond */
/** @internal Internal notes. */
void internal();
/** @callgraph */
void graph();
})CPP"
    );
    ASSERT_EQ(ctx.functions.size(), 3);
    EXPECT_EQ(ctx.functions[0].name, "::api::visible");
    EXPECT_EQ(ctx.functions[1].name, "::api::internal");
    ASSERT_TRUE(ctx.functions[1].doc.has_value());
    EXPECT_FALSE(ctx.functions[1].doc->brief.has_value());
    EXPECT_FALSE(ctx.functions[1].doc->description.has_value());
    EXPECT_TRUE(ctx.functions[1].doc->isInternal);
    EXPECT_TRUE(ctx.functions[1].doc->tags.empty());
    EXPECT_EQ(ctx.functions[2].name, "::api::graph");
    ASSERT_TRUE(ctx.functions[2].doc.has_value());
    EXPECT_FALSE(ctx.functions[2].doc->isInternal);
    ASSERT_EQ(ctx.functions[2].doc->tags.size(), 1);
    EXPECT_EQ(ctx.functions[2].doc->tags[0].kind, "callgraph");
}

TEST_F(CommentCommandTest, DisjointAndUnclosedConditionalSectionsKeepVisibleDeclarations)
{
    auto const ctx = scanCode(R"CPP(
        void before();
        /** @cond HIDDEN */
        void firstHidden();
        /** @endcond */
        void middle();
        /** @cond HIDDEN */
        void secondHidden();
        /** @endcond */
        void after();
        /** @cond HIDDEN */
        void finalHidden();
    )CPP");
    ASSERT_EQ(ctx.functions.size(), 3);
    EXPECT_EQ(ctx.functions[0].name, "::before");
    EXPECT_EQ(ctx.functions[1].name, "::middle");
    EXPECT_EQ(ctx.functions[2].name, "::after");
}

TEST_F(CommentCommandTest, IgnoresMalformedConditionalCommandPrefixes)
{
    auto const ctx = scanCode(R"CPP(
        /** @condHIDDEN */
        void first();
        /** @endcondX */
        void second();
        /// @cond HIDDEN
        void hidden();
        /// @endcond
        void third();
        /** @cond-INVALID */
        void fourth();
    )CPP");
    std::vector<std::string> names;
    names.reserve(ctx.functions.size());
    for (auto const& function : ctx.functions)
        names.push_back(function.name);

    EXPECT_EQ(names, (std::vector<std::string>{"::first", "::second", "::third", "::fourth"}));
}

TEST_F(CommentCommandTest, AcceptsBackslashConditionalCommandsInEveryCommentStyle)
{
    auto const ctx = scanCode(R"CPP(
        /*! \cond HIDDEN */
        void blockHidden();
        /*! \endcond */
        void first();
        //! \cond HIDDEN
        void lineHidden();
        //! \endcond
        void second();
        /** x@cond HIDDEN */
        void third();
    )CPP");
    std::vector<std::string> names;
    names.reserve(ctx.functions.size());
    for (auto const& function : ctx.functions)
        names.push_back(function.name);

    EXPECT_EQ(names, (std::vector<std::string>{"::first", "::second", "::third"}));
}

TEST_F(CommentCommandTest, AssignsCommentsToEntities)
{
    auto ctx = scanCode(R"(
        /**
         * @brief Brief description
         * Function documentation
         */
        void someFunction() {}
    )");

    EXPECT_EQ(ctx.comments.size(), 1);
    EXPECT_TRUE(ctx.comments[0].is_assigned);
    expectFunction(ctx, "someFunction");

    auto const funcIt =
        std::ranges::find_if(ctx.functions, [](auto const& f) { return f.name.contains("someFunction"); });
    EXPECT_TRUE(funcIt->doc.has_value());
    EXPECT_TRUE(funcIt->doc->brief.has_value());
}

TEST_F(CommentCommandTest, ExtractsContractTagsAndDirectionsWithoutAProseParagraph)
{
    std::string const source = R"CPP(
/**
 * @brief Updates the value.
 * @param[in, out] value The input and output.
 * @return The new value.
 * @retval -1 No update was made.
 * \exception Failure The value is invalid.
 * @pre The input is initialized.
 * @post The output is updated.
 * @invariant The value is bounded.
 * @note This may allocate.
 * @warning The old reference is invalid.
 * @deprecated Use update instead.
 * @since 2.0
 * @version 3
 * @code{.cpp}
 * @return not a contract
 * @endcode
 */
int update(int& value);
)CPP";
    auto const ctx = scanCode(source);
    ASSERT_EQ(ctx.functions.size(), 1);
    ASSERT_TRUE(ctx.functions[0].doc.has_value());
    auto const& doc = *ctx.functions[0].doc;
    ASSERT_EQ(doc.params.size(), 1);
    EXPECT_EQ(doc.params.at("value"), "The input and output.");
    EXPECT_EQ(doc.parameterDirections.at("value"), "in,out");
    ASSERT_EQ(doc.tags.size(), 11);
    EXPECT_EQ(doc.tags[0].kind, "return");
    EXPECT_EQ(doc.tags[0].description, "The new value.");
    EXPECT_EQ(doc.tags[1].kind, "retval");
    EXPECT_EQ(doc.tags[1].name, "-1");
    EXPECT_EQ(doc.tags[2].kind, "throws");
    EXPECT_EQ(doc.tags[2].name, "Failure");
    EXPECT_EQ(doc.tags[2].location.start.line, 7);
    EXPECT_EQ(doc.tags[2].location.start.column, 4);
    EXPECT_TRUE(source.substr(doc.tags[2].location.start.byte, 10).starts_with("\\exception"));
    EXPECT_EQ(doc.tags[3].kind, "pre");
    EXPECT_EQ(doc.tags[4].kind, "post");
    EXPECT_EQ(doc.tags[5].kind, "invariant");
    EXPECT_EQ(doc.tags[6].kind, "note");
    EXPECT_EQ(doc.tags[7].kind, "warning");
    EXPECT_EQ(doc.tags[8].kind, "deprecated");
    EXPECT_EQ(doc.tags[9].kind, "since");
    EXPECT_EQ(doc.tags[10].kind, "version");
}

TEST_F(CommentCommandTest, GroupsLineDocumentationAndBindsTrailingForms)
{
    std::string const source =
        "/// @brief Reads a value.\r\n"
        "//! Additional details.\r\n"
        "///\r\n"
        "/// @param value The input.\r\n"
        "int read(int value);\r\n"
        "/*! @brief Block documentation. */\r\n"
        "int configured;\r\n"
        "int state; /*!< @brief Current state. */\r\n"
        "enum Mode {\r\n"
        "    fast, ///< @brief Fast.\r\n"
        "    slow  //!< @brief Slow.\r\n"
        "};\r\n";
    auto const ctx = scanCode(source);
    ASSERT_EQ(ctx.comments.size(), 5);
    EXPECT_TRUE(ctx.comments[0].text.starts_with("/// @brief"));
    EXPECT_TRUE(ctx.comments[0].text.contains("//! Additional details."));
    EXPECT_EQ(ctx.comments[0].location.end.line, 4);
    ASSERT_EQ(ctx.functions.size(), 1);
    ASSERT_TRUE(ctx.functions[0].doc.has_value());
    auto const& docs = *ctx.functions[0].doc;
    ASSERT_TRUE(docs.brief.has_value());
    EXPECT_TRUE(docs.brief->starts_with("Reads a value."));
    EXPECT_TRUE(docs.params.at("value").starts_with("The input."));
    auto const param = docs.locations.params.at("value");
    EXPECT_EQ(param.start.line, 4);
    EXPECT_EQ(param.start.column, 5);
    EXPECT_TRUE(source.substr(param.start.byte, param.end.byte - param.start.byte).starts_with("@param"));
    ASSERT_EQ(ctx.variables.size(), 2);
    ASSERT_TRUE(ctx.variables[0].doc.has_value());
    EXPECT_TRUE(ctx.variables[0].doc->brief.value_or("").starts_with("Block documentation."));
    ASSERT_TRUE(ctx.variables[1].doc.has_value());
    EXPECT_TRUE(ctx.variables[1].doc->brief.value_or("").starts_with("Current state."));
    ASSERT_EQ(ctx.enums.size(), 1);
    ASSERT_EQ(ctx.enums[0].enumerators.size(), 2);
    ASSERT_TRUE(ctx.enums[0].enumerators[0].doc.has_value());
    ASSERT_TRUE(ctx.enums[0].enumerators[1].doc.has_value());
    EXPECT_TRUE(ctx.enums[0].enumerators[0].doc->brief.value_or("").starts_with("Fast."));
    EXPECT_TRUE(ctx.enums[0].enumerators[1].doc->brief.value_or("").starts_with("Slow."));
}

TEST_F(CommentCommandTest, BindsDocumentationWrittenBeforeTheDeclaratorToTheDeclaration)
{
    auto const ctx = scanCode(R"(
        struct Box {
            constexpr void
            /** @brief Swaps the contents. */
            swap(Box& other) noexcept;

            template <class U>
            constexpr explicit(true)
                /** @brief Converts a value. */
                Box(U&& u)
            {
            }
        };
    )");

    ASSERT_EQ(ctx.memberFunctions.size(), 2);
    auto const find = [&](std::string const& name) {
        return std::ranges::find(ctx.memberFunctions, name, &MemberFunction::name);
    };
    auto const swap = find("swap");
    ASSERT_NE(swap, ctx.memberFunctions.end());
    ASSERT_TRUE(swap->doc.has_value());
    EXPECT_TRUE(swap->doc->brief.value_or("").starts_with("Swaps the contents."));
    auto const constructor = find("Box");
    ASSERT_NE(constructor, ctx.memberFunctions.end());
    ASSERT_TRUE(constructor->doc.has_value());
    EXPECT_TRUE(constructor->doc->brief.value_or("").starts_with("Converts a value."));
}

class NamespaceCommandTest : public ScannerTestFixture {};

TEST_F(NamespaceCommandTest, ParsesSingleNamespace)
{
    auto ctx = scanCode(R"(
        namespace test {
            int x;
        }
    )");

    ASSERT_EQ(ctx.namespaces.size(), 1);
    EXPECT_EQ(ctx.namespaces[0].name, "::test");
}

TEST_F(NamespaceCommandTest, ParsesNestedNamespaces)
{
    auto const ctx = scanCode(R"(
        namespace outer {
            namespace inner {
                int x;
            }
        }
    )");

    ASSERT_EQ(ctx.namespaces.size(), 2);
    expectNamespace(ctx, "::outer");
    expectNamespace(ctx, "::outer::inner");
}

TEST_F(NamespaceCommandTest, ParsesNamespaceWithScopeResolution)
{
    auto const ctx = scanCode(R"(
        namespace ns1::ns2 {
            int x;
        }
    )");

    ASSERT_EQ(ctx.namespaces.size(), 2);
    expectNamespace(ctx, "::ns1");
    expectNamespace(ctx, "::ns1::ns2");
}

TEST_F(NamespaceCommandTest, ParsesDocumentedNamespace)
{
    auto ctx = scanCode(R"(
        /**
         * @brief A utility namespace
         * Namespace documentation
         */
        namespace util {
            int x;
        }
    )");

    ASSERT_EQ(ctx.namespaces.size(), 1);
    EXPECT_TRUE(ctx.namespaces[0].doc.has_value());
    if (ctx.namespaces[0].doc.has_value()) {
        EXPECT_TRUE(ctx.namespaces[0].doc->brief.has_value());
        EXPECT_EQ(*ctx.namespaces[0].doc->brief, "A utility namespace");
    }
}

class ClassStructCommandTest : public ScannerTestFixture {};

TEST_F(ClassStructCommandTest, ParsesSimpleClass)
{
    auto const ctx = scanCode(R"(
        class TestClass {
            int x;
        };
    )");

    ASSERT_EQ(ctx.classes.size(), 1);
    expectClass(ctx, "::TestClass");
}

TEST_F(ClassStructCommandTest, ParsesSimpleStruct)
{
    auto const ctx = scanCode(R"(
        struct TestStruct {
            int x;
        };
    )");

    ASSERT_EQ(ctx.structs.size(), 1);
    expectStruct(ctx, "::TestStruct");
}

TEST_F(ClassStructCommandTest, CapturesRecordTemplateConstraints)
{
    auto const ctx = scanCode(R"(
        template<class T> requires Small<T>
        struct Restricted { T value; };
        template<class T>
        class Free {};
    )");

    ASSERT_EQ(ctx.structs.size(), 1);
    EXPECT_EQ(ctx.structs[0].record.requiresClauses, std::vector<std::string>{"requires Small<T>"});
    ASSERT_EQ(ctx.classes.size(), 1);
    EXPECT_TRUE(ctx.classes[0].record.requiresClauses.empty());
}

TEST_F(ClassStructCommandTest, ExcludesRecordsDeclaredInsideFunctionsAndLambdas)
{
    auto const ctx = scanCode(R"CPP(
        struct Public {};
        void test() {
            struct T {};
            class V {};
            union U { int value; };
            auto make = [] { struct Nested {}; return 0; };
        }
        TEST_CASE("local record") {
            struct MacroBody {};
        }
    )CPP");

    ASSERT_EQ(ctx.structs.size(), 1);
    EXPECT_EQ(ctx.structs.front().name, "::Public");
    EXPECT_TRUE(ctx.classes.empty());
    EXPECT_TRUE(ctx.unions.empty());
    EXPECT_FALSE(ctx.namedTypes.contains("::T"));
    EXPECT_FALSE(ctx.namedTypes.contains("::V"));
    EXPECT_FALSE(ctx.namedTypes.contains("::MacroBody"));
}

TEST_F(ClassStructCommandTest, ParsesClassInNamespace)
{
    auto const ctx = scanCode(R"(
        namespace ns {
            class TestClass {
                int x;
            };
        }
    )");

    ASSERT_EQ(ctx.classes.size(), 1);
    expectClass(ctx, "::ns::TestClass");
}

TEST_F(ClassStructCommandTest, ParsesNestedClasses)
{
    auto const ctx = scanCode(R"(
        class OuterClass {
            class InnerClass {
                int x;
            };
        };
    )");

    ASSERT_EQ(ctx.classes.size(), 2);
    expectClass(ctx, "::OuterClass");
    expectClass(ctx, "::OuterClass::InnerClass");
}

TEST_F(ClassStructCommandTest, ParsesMultiLevelNestedClassesInNamespace)
{
    auto const ctx = scanCode(R"(
        namespace ns1 {
            namespace ns2 {
                class OuterClass {
                    struct InnerStruct {
                        class DeepInner {
                            int x;
                        };
                    };
                };
            }
        }
    )");

    ASSERT_EQ(ctx.classes.size(), 2);
    ASSERT_EQ(ctx.structs.size(), 1);
    ASSERT_EQ(ctx.classes.size() + ctx.structs.size(), 3);

    expectClass(ctx, "::ns1::ns2::OuterClass");
    expectStruct(ctx, "::ns1::ns2::OuterClass::InnerStruct");
    expectClass(ctx, "::ns1::ns2::OuterClass::InnerStruct::DeepInner");
}

class FunctionCommandTest : public ScannerTestFixture {};

TEST_F(FunctionCommandTest, ParsesSimpleFunction)
{
    auto const ctx = scanCode(R"(
        void testFunction() {
            int x = 5;
        }
    )");

    ASSERT_EQ(ctx.functions.size(), 1);
    expectFunction(ctx, "testFunction");
}

TEST_F(FunctionCommandTest, ParsesFunctionWithParameters)
{
    auto ctx = scanCode(R"(
        int add(int a, int b) {
            return a + b;
        }
    )");

    ASSERT_EQ(ctx.functions.size(), 1);
    expectFunction(ctx, "add");

    auto const funcIt = std::ranges::find_if(ctx.functions, [](auto const& f) { return f.name.contains("add"); });
    ASSERT_NE(funcIt, ctx.functions.end());
    EXPECT_EQ(funcIt->parameters.size(), 2);
    EXPECT_EQ(funcIt->parameters[0].name, "a");
    EXPECT_EQ(funcIt->parameters[0].type, "int");
    EXPECT_EQ(funcIt->parameters[1].name, "b");
    EXPECT_EQ(funcIt->parameters[1].type, "int");
    EXPECT_EQ(funcIt->returnType, "int");
}

TEST_F(FunctionCommandTest, SeparatesParameterNamesFromDeclaratorSyntax)
{
    auto const ctx = scanCode(R"(
        struct LuaResult {
            LuaResult(const LuaResult&) = delete;
            LuaResult(LuaResult&& other) = delete;
        };
        void inspect(int, int* const*, int** ptr, void (*callback)(int), void (*)(int), int items[3], int[3]);
    )");

    ASSERT_EQ(ctx.memberFunctions.size(), 2);
    ASSERT_EQ(ctx.memberFunctions[0].parameters.size(), 1);
    EXPECT_EQ(ctx.memberFunctions[0].parameters[0].type, "LuaResult const&");
    EXPECT_TRUE(ctx.memberFunctions[0].parameters[0].name.empty());
    ASSERT_EQ(ctx.memberFunctions[1].parameters.size(), 1);
    EXPECT_EQ(ctx.memberFunctions[1].parameters[0].type, "LuaResult&&");
    EXPECT_EQ(ctx.memberFunctions[1].parameters[0].name, "other");

    ASSERT_EQ(ctx.functions.size(), 1);
    auto const& parameters = ctx.functions[0].parameters;
    ASSERT_EQ(parameters.size(), 7);
    EXPECT_EQ(parameters[0].type, "int");
    EXPECT_TRUE(parameters[0].name.empty());
    EXPECT_EQ(parameters[1].type, "int* const*");
    EXPECT_TRUE(parameters[1].name.empty());
    EXPECT_EQ(parameters[2].type, "int**");
    EXPECT_EQ(parameters[2].name, "ptr");
    EXPECT_EQ(parameters[3].type, "void(*)(int)");
    EXPECT_EQ(parameters[3].name, "callback");
    EXPECT_EQ(parameters[4].type, parameters[3].type);
    EXPECT_TRUE(parameters[4].name.empty());
    EXPECT_EQ(parameters[5].type, "int[3]");
    EXPECT_EQ(parameters[5].name, "items");
    EXPECT_EQ(parameters[6].type, parameters[5].type);
    EXPECT_TRUE(parameters[6].name.empty());
}

TEST_F(FunctionCommandTest, KeepsParameterDefaultsAsWritten)
{
    auto const ctx = scanCode(R"(
        void configure(int depth = 3, const char* name = "x", std::in_place_type_t<int> = std::in_place_type<int>, bool flag);
    )");

    ASSERT_EQ(ctx.functions.size(), 1);
    auto const& parameters = ctx.functions[0].parameters;
    ASSERT_EQ(parameters.size(), 4);
    EXPECT_EQ(parameters[0].defaultValue, "3");
    EXPECT_EQ(parameters[1].type, "char const*");
    EXPECT_EQ(parameters[1].defaultValue, "\"x\"");
    EXPECT_EQ(parameters[2].name, "");
    EXPECT_EQ(parameters[2].defaultValue, "std::in_place_type<int>");
    EXPECT_TRUE(parameters[3].defaultValue.empty());
}

TEST_F(FunctionCommandTest, KeepsRefQualifiedMembersDistinctAcrossFiles)
{
    auto const header = scanCode(R"(
        namespace api {
            struct Widget {
                auto read() const & noexcept -> int;
                auto read() const && noexcept -> int;
            };
        }
    )");
    auto const implementation = scanCode(R"(
        auto api::Widget::read() const & noexcept -> int { return 1; }
        auto api::Widget::read() const && noexcept -> int { return 2; }
    )");

    auto const merged = ContextMerger::merge({implementation, header});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    EXPECT_TRUE(merged->functions.empty());
    ASSERT_EQ(merged->memberFunctions.size(), 2);
    for (auto const& member : merged->memberFunctions) {
        EXPECT_EQ(member.className, "::api::Widget");
        EXPECT_EQ(member.returnType, "int");
        EXPECT_TRUE(member.isConst);
        EXPECT_EQ(member.qualifiers.exceptionSpecification, "noexcept");
        EXPECT_EQ(member.locations.size(), 2);
    }

    EXPECT_EQ(merged->memberFunctions[0].qualifiers.refQualifier, "&");
    EXPECT_EQ(merged->memberFunctions[1].qualifiers.refQualifier, "&&");
}

TEST_F(FunctionCommandTest, DoesNotGiveAnUnsupportedDeclarationCommentToTheNextFunction)
{
    auto const ctx = scanCode(R"(
        /** @brief A compile-time check. */
        static_assert(true);
        void unrelated();
        /** @brief A function. */
        template<class T> void documented(T);
    )");
    ASSERT_EQ(ctx.functions.size(), 2);
    EXPECT_FALSE(ctx.functions[0].doc.has_value());
    EXPECT_TRUE(ctx.functions[1].doc.has_value());
    ASSERT_EQ(ctx.comments.size(), 2);
    ASSERT_TRUE(ctx.comments[0].ownerLocation.has_value());
    EXPECT_LT(ctx.comments[0].ownerLocation->end.byte, ctx.functions[0].locations[0].start.byte);
    ASSERT_TRUE(ctx.comments[1].ownerLocation.has_value());
    EXPECT_EQ(ctx.comments[1].ownerLocation->start.byte, ctx.functions[1].locations[0].start.byte);
}

TEST_F(ScannerTestFixture, PublishesModuleUnitsImportsExportsAndCoroutineSignatures)
{
    auto const primary = scanCode(R"(
        module;
        #include <vector>
        /** @brief The API interface. */
        export module api.net;
        export import :client;
        import <vector>;
        export { struct Request {}; Task fetch() { co_return 1; } }
        export int version();
        module :private;
        int hidden();
    )");
    auto const partition = scanCode("export module api.net:client; import dependency;");
    auto const consumer = scanCode("import api.net;");
    ASSERT_EQ(primary.modules.size(), 1);
    auto const& module = primary.modules[0];
    EXPECT_EQ(module.name, "api.net");
    EXPECT_TRUE(module.isInterface);
    EXPECT_TRUE(module.doc.has_value());
    EXPECT_TRUE(module.globalFragment.has_value());
    EXPECT_TRUE(module.privateFragment.has_value());
    ASSERT_EQ(module.imports.size(), 2);
    EXPECT_EQ(module.imports[0].partition, "client");
    EXPECT_TRUE(module.imports[0].isExported);
    EXPECT_EQ(module.imports[1].header, "<vector>");
    ASSERT_EQ(module.exports.size(), 3);
    EXPECT_TRUE(module.exports[0].declaration.starts_with("struct Request"));
    EXPECT_EQ(module.exports[2].declaration, "export int version();");
    ASSERT_EQ(primary.functions.size(), 3);
    EXPECT_TRUE(primary.functions[0].qualifiers.isCoroutine);
    EXPECT_EQ(primary.functions[0].returnType, "Task");
    EXPECT_FALSE(primary.functions[2].qualifiers.isCoroutine);

    auto const merged = ContextMerger::merge({primary, partition, consumer});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->modules.size(), 2);
    EXPECT_EQ(merged->modules[1].partition, "client");
    ASSERT_EQ(merged->imports.size(), 1);
    EXPECT_EQ(merged->imports[0].name, "api.net");
}

TEST_F(ScannerTestFixture, CapturesWrittenReflectionSplicesAndExpansionWithoutEvaluatingThem)
{
    auto const source = std::string{R"(
        template<class T> void inspect(T value) {
            constexpr auto info = ^^T;
            using Alias = [:info:];
            auto copied = [:info:];
            template for (auto element : {1, 2}) { consume(element); }
        }
    )"};
    auto const context = scanCode(source);
    ASSERT_EQ(context.compileTimeConstructs.size(), 4);
    EXPECT_EQ(context.compileTimeConstructs[0].kind, "reflection");
    EXPECT_EQ(context.compileTimeConstructs[0].source, "^^T");
    EXPECT_EQ(context.compileTimeConstructs[0].operand, "T");
    EXPECT_EQ(context.compileTimeConstructs[1].kind, "splice");
    EXPECT_EQ(context.compileTimeConstructs[1].source, "[:info:]");
    EXPECT_EQ(context.compileTimeConstructs[1].operand, "info");
    EXPECT_EQ(context.compileTimeConstructs[1].form, "type");
    EXPECT_EQ(context.compileTimeConstructs[2].kind, "splice");
    EXPECT_EQ(context.compileTimeConstructs[2].form, "expression");
    EXPECT_EQ(context.compileTimeConstructs[3].kind, "expansion");
    EXPECT_TRUE(context.compileTimeConstructs[3].source.starts_with("template for"));
    EXPECT_EQ(context.compileTimeConstructs[3].operand, "{1, 2}");
    EXPECT_EQ(context.compileTimeConstructs[3].binding, "element");
    EXPECT_EQ(context.compileTimeConstructs[3].bodyCalls, (std::vector<std::string>{"consume"}));
    EXPECT_EQ(context.compileTimeConstructs[3].location.start.byte, source.find("template for"));
    auto const merged = ContextMerger::merge({context, context});
    ASSERT_TRUE(merged.has_value());
    EXPECT_EQ(merged->compileTimeConstructs.size(), 8);
}

TEST_F(ScannerTestFixture, IdentifiesReflectedMemberExpansionWithoutEvaluatingIt)
{
    auto const context = scanCode(R"(
        template<class T, class Visitor> void visit(T const& value, Visitor visitor) {
            template for (constexpr auto member : std::meta::nonstatic_data_members_of(^^T, access)) {
                visitor(value.[:member:]);
            }
        }
    )");
    auto const expansion = std::ranges::find_if(context.compileTimeConstructs, [](auto const& construct) {
        return construct.kind == "expansion";
    });
    ASSERT_NE(expansion, context.compileTimeConstructs.end());
    EXPECT_EQ(expansion->collection, "nonstatic_data_members_of");
    EXPECT_EQ(expansion->collectionTarget, "T");
    EXPECT_EQ(expansion->binding, "member");
    EXPECT_EQ(expansion->bodyCalls, (std::vector<std::string>{"visitor"}));
    auto const splice = std::ranges::find_if(context.compileTimeConstructs, [](auto const& construct) {
        return construct.kind == "splice";
    });
    ASSERT_NE(splice, context.compileTimeConstructs.end());
    EXPECT_EQ(splice->receiver, "value");
}

TEST_F(ScannerTestFixture, ElaboratedTypeSpecifiersAreNotRecordDeclarations)
{
    auto const context = scanCode(R"CPP(
        template <typename T, typename Tag> struct Strong {};
        using Name = Strong<int, struct name_t>;
        struct Forward;
        class Handle;
        void take(struct Other* other);
    )CPP");
    std::vector<std::string> records;
    records.reserve(context.structs.size());
    for (auto const& record : context.structs)
        records.push_back(record.name);

    for (auto const& record : context.classes)
        records.push_back(record.name);

    EXPECT_EQ(records, (std::vector<std::string>{"::Strong", "::Forward", "::Handle"}));
}

TEST_F(ScannerTestFixture, DeclarationsInFunctionBodiesAreLocal)
{
    auto const context = scanCode(R"CPP(
        struct Holder {
            int read() const { std::unique_ptr<char, Deleter> const owned(acquire(), release); return 0; }
        };
        void outer() { int helper(int); }
    )CPP");
    ASSERT_EQ(context.memberFunctions.size(), 1);
    EXPECT_EQ(context.memberFunctions[0].name, "read");
    ASSERT_EQ(context.functions.size(), 1);
    EXPECT_EQ(context.functions[0].name, "::outer");
}

TEST_F(ScannerTestFixture, CoroutineDetectionIgnoresCommentsAndNestedLambdas)
{
    auto const context = scanCode(R"CPP(
        void ordinary() { /* co_return is only a comment */ int value = 1; }
        void nested() { auto callback = []() { co_return; }; }
        void coroutine() { co_return; }
    )CPP");
    ASSERT_EQ(context.functions.size(), 3);
    EXPECT_FALSE(context.functions[0].qualifiers.isCoroutine);
    EXPECT_FALSE(context.functions[1].qualifiers.isCoroutine);
    EXPECT_TRUE(context.functions[2].qualifiers.isCoroutine);
}

TEST_F(ScannerTestFixture, PublishesFilesAndMacrosWithIndependentDocumentation)
{
    std::string const source = R"(
        /**
         * @file
         * @brief Public constants and helpers.
         */
        /** @brief API version. */
        #define API_VERSION 42
        #define ENABLED
        #define LOG(fmt, ...) write(fmt, __VA_ARGS__)
    )";
    auto const ctx = parse::extractContext(SourceText{source}, "api.hpp");
    ASSERT_TRUE(ctx.has_value()) << ctx.error();
    ASSERT_EQ(ctx->files.size(), 1);
    EXPECT_EQ(ctx->files[0].name, "api.hpp");
    ASSERT_TRUE(ctx->files[0].doc.has_value());
    EXPECT_EQ(ctx->files[0].doc->brief, "Public constants and helpers.");
    EXPECT_EQ(ctx->files[0].locations[0].start.byte, 0);
    EXPECT_EQ(ctx->files[0].locations[0].end.byte, source.size());
    ASSERT_EQ(ctx->macros.size(), 3);
    EXPECT_EQ(ctx->macros[0].replacement, "42");
    ASSERT_TRUE(ctx->macros[0].doc.has_value());
    EXPECT_EQ(ctx->macros[0].doc->brief, "API version.");
    EXPECT_TRUE(ctx->macros[1].replacement.empty());
    EXPECT_TRUE(ctx->macros[2].isFunctionLike);
    EXPECT_EQ(ctx->macros[2].parameters, (std::vector<std::string>{"fmt", "..."}));
    EXPECT_EQ(ctx->macros[2].replacement, "write(fmt, __VA_ARGS__)");
}

TEST_F(ScannerTestFixture, PreservesTemplateParameterShapesAndSpecializationKinds)
{
    auto const ctx = scanCode(R"(
        template<class T, typename = void, int N = 4, class... Ts> struct Pack {};
        template<template<class> class Container, int... N> struct Uses {};
        template<class T> struct Box {};
        template<> struct Box<int> {};
        template<class T> struct Box<T*> {};
        template struct Box<double>;
        template<class T> Box(T) -> Box<T>;
        template<class T> T id(T);
        template int id<int>(int);
        template<Small T> void inspect(T);
        template<Large T> void inspect(T);
    )");
    auto const merged = ContextMerger::merge({ctx});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->structs.size(), 6);
    auto const& pack = merged->structs[0].templateParams;
    ASSERT_EQ(pack.size(), 4);
    EXPECT_EQ(pack[0].name, "T");
    EXPECT_EQ(pack[1].defaultValue, "void");
    EXPECT_TRUE(pack[1].name.empty());
    EXPECT_EQ(pack[2].defaultValue, "4");
    EXPECT_EQ(pack[3].name, "Ts");
    EXPECT_TRUE(pack[3].isPack);
    auto const& uses = merged->structs[1].templateParams;
    ASSERT_EQ(uses.size(), 2);
    EXPECT_EQ(uses[0].name, "Container");
    ASSERT_EQ(uses[0].templateParams.size(), 1);
    EXPECT_TRUE(uses[0].templateParams[0].name.empty());
    EXPECT_EQ(uses[1].type, "int");
    EXPECT_TRUE(uses[1].isPack);
    EXPECT_EQ(merged->structs[2].record.templateKind, "primary");
    EXPECT_EQ(merged->structs[3].record.templateKind, "explicit-specialization");
    EXPECT_EQ(merged->structs[4].record.templateKind, "partial-specialization");
    EXPECT_EQ(merged->structs[5].record.templateKind, "explicit-instantiation");
    ASSERT_EQ(merged->functions.size(), 5);
    EXPECT_TRUE(merged->functions[0].qualifiers.isDeductionGuide);
    EXPECT_EQ(merged->functions[0].returnType, "Box<T>");
    EXPECT_EQ(merged->functions[2].qualifiers.templateKind, "explicit-instantiation");
    EXPECT_NE(
        callable_identity::signatureKey(merged->functions[1]), callable_identity::signatureKey(merged->functions[2])
    );
    EXPECT_EQ(merged->functions[3].templateParams[0].type, "Small");
    EXPECT_EQ(merged->functions[4].templateParams[0].type, "Large");
}

TEST_F(ScannerTestFixture, MemberTemplatesDoNotInheritEnclosingRecordParameters)
{
    auto const ctx = scanCode(R"(
        template<class T, class Lock = int>
        class Box {
        public:
            Box() = default;
            explicit Box(T value);
            template<class U> Box(U value);
            template<class... Args> static Box make(Args&&... args);
        };
    )");
    ASSERT_EQ(ctx.classes.size(), 1);
    ASSERT_EQ(ctx.classes[0].templateParams.size(), 2);
    ASSERT_EQ(ctx.memberFunctions.size(), 4);
    EXPECT_TRUE(ctx.memberFunctions[0].templateParams.empty());
    EXPECT_TRUE(ctx.memberFunctions[1].templateParams.empty());
    ASSERT_EQ(ctx.memberFunctions[2].templateParams.size(), 1);
    EXPECT_EQ(ctx.memberFunctions[2].templateParams[0].name, "U");
    ASSERT_EQ(ctx.memberFunctions[3].templateParams.size(), 1);
    EXPECT_EQ(ctx.memberFunctions[3].templateParams[0].name, "Args");
}

TEST_F(ScannerTestFixture, ExtractsConversionOperatorsAndCallableSpecifiers)
{
    auto const ctx = scanCode(R"(
        struct Value {
            [[nodiscard]] explicit operator bool() const noexcept;
            operator const char*() const;
            explicit(false) constexpr Value(int x);
            Value() = delete;
            Value(Value&&) noexcept = default;
            consteval int compile(int x) { return x; }
        };
        Value::operator bool() const noexcept { return true; }
        [[nodiscard, deprecated("old")]] int format(int count, ...);
        int format(int count);
        template<class... Ts> void visit(Ts&&... args);
        int (*factory())(int);
        int (*callback)(int);
    )");
    auto const merged = ContextMerger::merge({ctx});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    auto const& members = merged->memberFunctions;
    auto const conversion = std::ranges::find(members, "operator bool", &MemberFunction::name);
    ASSERT_NE(conversion, members.end());
    EXPECT_EQ(conversion->returnType, "bool");
    EXPECT_EQ(conversion->locations.size(), 2);
    EXPECT_TRUE(conversion->qualifiers.isConversion);
    EXPECT_TRUE(conversion->isConst);
    EXPECT_EQ(conversion->qualifiers.explicitSpecifier, "explicit");
    EXPECT_EQ(conversion->qualifiers.attributes, std::vector<std::string>{"[[nodiscard]]"});
    auto const pointer = std::ranges::find(members, "operator const char*", &MemberFunction::name);
    ASSERT_NE(pointer, members.end());
    EXPECT_EQ(pointer->returnType, "char const*");
    EXPECT_EQ(std::ranges::count_if(members, [](auto const& member) { return member.qualifiers.isDeleted; }), 1);
    EXPECT_EQ(std::ranges::count_if(members, [](auto const& member) { return member.qualifiers.isDefaulted; }), 1);
    EXPECT_EQ(std::ranges::count_if(members, [](auto const& member) { return member.qualifiers.isConsteval; }), 1);
    EXPECT_EQ(
        std::ranges::count_if(
            members,
            [](auto const& member) {
                return member.qualifiers.isConstexpr && member.qualifiers.explicitSpecifier == "explicit(false)";
            }
        ),
        1
    );

    ASSERT_EQ(merged->functions.size(), 4);
    EXPECT_TRUE(merged->functions[0].qualifiers.isVariadic);
    EXPECT_FALSE(merged->functions[1].qualifiers.isVariadic);
    ASSERT_EQ(merged->functions[2].parameters.size(), 1);
    EXPECT_EQ(merged->functions[2].parameters[0].type, "Ts&&...");
    EXPECT_EQ(merged->functions[2].parameters[0].name, "args");
    EXPECT_EQ(merged->functions[3].returnType, "int(*)(int)");
    ASSERT_EQ(merged->variables.size(), 1);
    EXPECT_EQ(merged->variables[0].name, "::callback");
}

TEST_F(ScannerTestFixture, PublishesAnonymousUnionsWithoutInventingMemberNamespaces)
{
    auto const ctx = scanCode(R"(
        namespace api {
            class Owner {
                /** @brief Raw storage. */
                union { int number; float real; };
            public:
                union { char byte; };
                union { int hidden; } object;
            };
            /** @brief Namespace storage. */
            static union { unsigned flags; };
        }
    )");
    ASSERT_EQ(ctx.unions.size(), 3);
    EXPECT_TRUE(ctx.unions[0].name.empty());
    EXPECT_TRUE(ctx.unions[0].doc.has_value());
    EXPECT_EQ(ctx.unions[0].record.enclosingRecord, "::api::Owner");
    EXPECT_EQ(ctx.unions[0].record.access, "private");
    EXPECT_EQ(ctx.unions[1].record.access, "public");
    EXPECT_TRUE(ctx.unions[2].doc.has_value());

    ASSERT_EQ(ctx.variables.size(), 5);
    auto const& number = ctx.variables[0];
    EXPECT_EQ(number.name, "::api::Owner::number");
    EXPECT_EQ(number.className, "::api::Owner");
    EXPECT_EQ(number.access, "private");
    ASSERT_TRUE(number.anonymousUnion.has_value());
    EXPECT_EQ(number.anonymousUnion->start.byte, ctx.unions[0].locations[0].start.byte);
    EXPECT_EQ(ctx.variables[2].name, "::api::Owner::byte");
    EXPECT_EQ(ctx.variables[2].access, "public");
    EXPECT_EQ(ctx.variables[3].name, "::api::Owner::object");
    EXPECT_FALSE(ctx.variables[3].anonymousUnion.has_value());
    EXPECT_EQ(ctx.variables[4].name, "::api::flags");
    EXPECT_TRUE(ctx.variables[4].isStatic);
}

TEST_F(ScannerTestFixture, FriendSignaturesPreserveDeclaratorsAndOmitFunctionBodies)
{
    std::string const source = R"CPP(struct Record {
    friend class Inspector;
    /** @brief Inspects the record. */
    friend auto inspect(Record const& value) noexcept -> int
    {
        return value.data;
    }
    friend int recover(Record const&) try { return 1; } catch (...) { return 0; }
    int data;
};)CPP";
    auto const context = scanCode(source);
    ASSERT_EQ(context.structs.size(), 1);
    auto const& friends = context.structs[0].record.friends;
    ASSERT_EQ(friends.size(), 3);
    EXPECT_EQ(friends[0].signature, "friend class Inspector;");
    EXPECT_EQ(friends[1].signature, "friend auto inspect(Record const& value) noexcept -> int;");
    EXPECT_EQ(friends[2].signature, "friend int recover(Record const&);");
    auto const& definition = friends[1];
    ASSERT_TRUE(definition.doc.has_value());
    EXPECT_TRUE(definition.declaration.contains("return value.data;"));
    auto const function = std::ranges::find(context.functions, "::inspect", &Function::name);
    ASSERT_NE(function, context.functions.end());
    ASSERT_TRUE(function->doc.has_value());
    EXPECT_TRUE(function->doc->brief.value_or("").starts_with("Inspects the record."));
    EXPECT_EQ(
        definition.declaration,
        source.substr(definition.location.start.byte, definition.location.end.byte - definition.location.start.byte)
    );
}

TEST_F(ScannerTestFixture, RecognizesFriendTemplatesAndFriendsAfterOtherSpecifiers)
{
    std::string const source = R"CPP(struct Record {
    /** @brief Compares with another. */
    template <class Other> constexpr friend bool equal(Record const&, Other const&) { return true; }
    /** @brief Pipes a value. */
    [[nodiscard]] constexpr friend auto pipe(auto&& value, Record const&) -> decltype(auto) { return value; }
    [[nodiscard]] constexpr friend auto deduced(Record const&) { return 0; }
};)CPP";
    auto const context = scanCode(source);
    ASSERT_EQ(context.structs.size(), 1);
    EXPECT_TRUE(context.memberFunctions.empty());
    auto const& friends = context.structs[0].record.friends;
    ASSERT_EQ(friends.size(), 3);
    EXPECT_TRUE(source.substr(friends[0].location.start.byte).starts_with("template <class Other>"));
    EXPECT_EQ(
        friends[1].signature, "[[nodiscard]] constexpr friend auto pipe(auto&& value, Record const&) -> decltype(auto);"
    );

    auto const find = [&](std::string const& name) {
        return std::ranges::find(context.functions, name, &Function::name);
    };
    auto const equal = find("::equal");
    ASSERT_NE(equal, context.functions.end());
    ASSERT_TRUE(equal->doc.has_value());
    EXPECT_TRUE(equal->doc->brief.value_or("").starts_with("Compares with another."));
    auto const pipe = find("::pipe");
    ASSERT_NE(pipe, context.functions.end());
    EXPECT_EQ(pipe->returnType, "decltype(auto)");
    ASSERT_TRUE(pipe->doc.has_value());
    EXPECT_TRUE(pipe->doc->brief.value_or("").starts_with("Pipes a value."));
    auto const deduced = find("::deduced");
    ASSERT_NE(deduced, context.functions.end());
    EXPECT_EQ(deduced->returnType, "auto");
}

TEST_F(ScannerTestFixture, ResolvesRecordInheritanceAndPublishesUnionsAndFriends)
{
    auto const interface = scanCode(R"(
        namespace api {
            struct Interface { virtual void run() = 0; };
            struct Traits {};
        }
    )");
    auto const consumer = scanCode(R"(
        namespace api {
            using InterfaceAlias = Interface;
            typedef InterfaceAlias PublicInterface;
            class Pending : public virtual PublicInterface, Traits {
                /** @brief Can inspect this record. */
                friend class Inspector;
                friend void visit(Pending&);
                struct Hidden {};
            public:
                union Value { int number; };
            };
            struct Ready : public Pending { void run() override; };
        }
    )");
    auto const merged = ContextMerger::merge({consumer, interface});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->classes.size(), 1);
    auto const& pending = merged->classes[0];
    ASSERT_EQ(pending.record.bases.size(), 2);
    EXPECT_EQ(pending.record.bases[0].type, "PublicInterface");
    EXPECT_EQ(pending.record.bases[0].qualifiedName, "::api::Interface");
    EXPECT_EQ(pending.record.bases[0].access, "public");
    EXPECT_TRUE(pending.record.bases[0].isVirtual);
    EXPECT_EQ(pending.record.bases[1].qualifiedName, "::api::Traits");
    EXPECT_EQ(pending.record.bases[1].access, "private");
    EXPECT_TRUE(pending.record.isAbstract);
    EXPECT_EQ(pending.record.derivedRecords, std::vector<std::string>{"::api::Ready"});
    ASSERT_EQ(pending.record.friends.size(), 2);
    EXPECT_EQ(pending.record.friends[0].declaration, "friend class Inspector;");
    EXPECT_TRUE(pending.record.friends[0].doc.has_value());
    EXPECT_EQ(pending.record.friends[1].declaration, "friend void visit(Pending&);");
    ASSERT_EQ(merged->functions.size(), 1);
    EXPECT_EQ(merged->functions[0].name, "::api::visit");

    auto const ready = std::ranges::find(merged->structs, "::api::Ready", &Struct::name);
    ASSERT_NE(ready, merged->structs.end());
    EXPECT_FALSE(ready->record.isAbstract);
    auto const hidden = std::ranges::find(merged->structs, "::api::Pending::Hidden", &Struct::name);
    ASSERT_NE(hidden, merged->structs.end());
    EXPECT_EQ(hidden->record.enclosingRecord, "::api::Pending");
    EXPECT_EQ(hidden->record.access, "private");
    ASSERT_EQ(merged->unions.size(), 1);
    EXPECT_EQ(merged->unions[0].name, "::api::Pending::Value");
    EXPECT_EQ(merged->unions[0].record.enclosingRecord, "::api::Pending");
    EXPECT_EQ(merged->unions[0].record.access, "public");
    ASSERT_EQ(merged->variables.size(), 1);
    EXPECT_EQ(merged->variables[0].className, "::api::Pending::Value");
    EXPECT_EQ(merged->variables[0].access, "public");
}

TEST_F(ScannerTestFixture, PublishesVariablesFieldsAndStaticMemberDefinitions)
{
    auto const declaration = scanCode(R"(
        namespace api {
            /** @brief A count. */
            inline constexpr int count = 7;
            extern int current;
            class Widget {
                int hidden = 1;
            protected:
                unsigned bits : 3;
            public:
                static int instances;
                int a = 2, b{3};
                void (*callback)(int);
                void run() { int local = 5; }
            };
        }
    )");
    auto const definition = scanCode("int api::Widget::instances = 42;");
    auto const merged = ContextMerger::merge({definition, declaration});
    ASSERT_TRUE(merged.has_value()) << merged.error();

    auto const find = [&](std::string const& name) {
        return std::ranges::find(merged->variables, name, &Variable::name);
    };
    auto const count = find("::api::count");
    ASSERT_NE(count, merged->variables.end());
    EXPECT_EQ(count->type, "int");
    EXPECT_EQ(count->initializer, "7");
    EXPECT_TRUE(count->isConstexpr);
    EXPECT_TRUE(count->doc.has_value());

    auto const hidden = find("::api::Widget::hidden");
    ASSERT_NE(hidden, merged->variables.end());
    EXPECT_EQ(hidden->access, "private");
    auto const bits = find("::api::Widget::bits");
    ASSERT_NE(bits, merged->variables.end());
    EXPECT_EQ(bits->access, "protected");
    EXPECT_EQ(bits->bitWidth, "3");
    auto const instances = find("::api::Widget::instances");
    ASSERT_NE(instances, merged->variables.end());
    EXPECT_EQ(instances->className, "::api::Widget");
    EXPECT_EQ(instances->access, "public");
    EXPECT_EQ(instances->initializer, "42");
    EXPECT_EQ(instances->locations.size(), 2);
    EXPECT_TRUE(instances->isStatic);

    auto const first = find("::api::Widget::a");
    auto const second = find("::api::Widget::b");
    ASSERT_NE(first, merged->variables.end());
    ASSERT_NE(second, merged->variables.end());
    EXPECT_EQ(first->initializer, "2");
    EXPECT_EQ(second->initializer, "{3}");
    auto const callback = find("::api::Widget::callback");
    ASSERT_NE(callback, merged->variables.end());
    EXPECT_EQ(callback->type, "void(*)(int)");
    EXPECT_EQ(merged->memberFunctions.size(), 1);
    EXPECT_EQ(merged->variables.size(), 8);
}

TEST_F(ScannerTestFixture, PublishesVariableTemplatesAndObjectsDeclaredWithTheirType)
{
    auto const ctx = scanCode(R"(
        namespace api {
            /** @brief Whether it fits. */
            template <typename T, typename... Ts> constexpr inline bool fits_v = sizeof(T) < 8;

            /**
             * @brief Applies a callable.
             */
            constexpr inline struct apply_t final {
                int operator()(int) const;
            } apply = {}; ///< The applier.
        }
    )");

    auto const find = [&](std::string const& name) { return std::ranges::find(ctx.variables, name, &Variable::name); };
    auto const fits = find("::api::fits_v");
    ASSERT_NE(fits, ctx.variables.end());
    ASSERT_EQ(fits->templateParams.size(), 2);
    EXPECT_EQ(fits->templateParams[0].name, "T");
    EXPECT_TRUE(fits->templateParams[1].isPack);

    auto const apply = find("::api::apply");
    ASSERT_NE(apply, ctx.variables.end());
    EXPECT_EQ(apply->type, "struct apply_t");
    EXPECT_EQ(apply->initializer, "{}");
    EXPECT_TRUE(apply->templateParams.empty());
    ASSERT_TRUE(apply->doc.has_value());
    EXPECT_EQ(apply->doc->brief, "The applier.");

    auto const record = std::ranges::find(ctx.structs, "::api::apply_t", &Struct::name);
    ASSERT_NE(record, ctx.structs.end());
    ASSERT_TRUE(record->doc.has_value());
    EXPECT_EQ(record->doc->brief, "Applies a callable.");
}

TEST_F(ScannerTestFixture, PublishesEnumsAndTheirDocumentedEnumerators)
{
    auto const declarations = scanCode("namespace api { enum class Mode : unsigned; }");
    auto const definitions = scanCode(R"(
        namespace api {
            /** @brief An execution mode. */
            enum class Mode : unsigned {
                /** @brief Runs quickly. */
                fast = 1u,
                slow = fast + 2, /**< @brief Runs slowly. */
            };
            enum Color { red, blue = 4 };
            enum Mode* selected;
            enum { sentinel = 8 };
        }
    )");
    ASSERT_EQ(definitions.enums.size(), 3);
    auto const merged = ContextMerger::merge({declarations, definitions});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->enums.size(), 3);
    auto const& mode = merged->enums[0];
    EXPECT_EQ(mode.name, "::api::Mode");
    EXPECT_TRUE(mode.isScoped);
    EXPECT_EQ(mode.underlyingType, "unsigned");
    EXPECT_EQ(mode.locations.size(), 2);
    ASSERT_TRUE(mode.doc.has_value());
    ASSERT_EQ(mode.enumerators.size(), 2);
    EXPECT_EQ(mode.enumerators[0].initializer, "1u");
    EXPECT_EQ(mode.enumerators[1].initializer, "fast + 2");
    ASSERT_TRUE(mode.enumerators[0].doc.has_value());
    ASSERT_TRUE(mode.enumerators[1].doc.has_value());
    EXPECT_TRUE(mode.enumerators[1].doc->brief.value_or("").starts_with("Runs slowly."));
    EXPECT_FALSE(merged->enums[1].isScoped);
    EXPECT_TRUE(merged->enums[1].enumerators[0].initializer.empty());
    EXPECT_TRUE(merged->enums[2].name.empty());
    EXPECT_EQ(merged->enums[2].enumerators[0].name, "sentinel");
}

TEST_F(ScannerTestFixture, PublishesAliasTemplatesAndComplexTypedefs)
{
    auto const ctx = scanCode(R"(
        namespace api {
            /** @brief A pointer alias. */
            template<class T> using Ptr = T*;
            typedef int Count, *CountPtr;
            typedef void (*Handler)(int);
            struct Owner { using Value = int; };
            void f() { using Local = int; }
        }
    )");
    ASSERT_EQ(ctx.typeAliases.size(), 5);
    auto const& ptr = ctx.typeAliases[0];
    EXPECT_EQ(ptr.name, "::api::Ptr");
    EXPECT_EQ(ptr.targetType, "T*");
    EXPECT_FALSE(ptr.isTypedef);
    ASSERT_EQ(ptr.templateParams.size(), 1);
    EXPECT_EQ(ptr.templateParams[0].name, "T");
    ASSERT_TRUE(ptr.doc.has_value());
    EXPECT_EQ(ctx.typeAliases[1].targetType, "int");
    EXPECT_EQ(ctx.typeAliases[2].targetType, "int*");
    EXPECT_EQ(ctx.typeAliases[3].targetType, "void(*)(int)");
    EXPECT_TRUE(ctx.typeAliases[3].isTypedef);
    EXPECT_EQ(ctx.typeAliases[4].name, "::api::Owner::Value");
}

TEST_F(ScannerTestFixture, ExtractsAndMergesConceptDefinitions)
{
    std::string const source = R"(
        namespace api {
            /**
             * @brief Supports addition.
             * Values of this type can be added.
             *
             * @tparam T Operand type.
             */
            template<class T>
            concept Addable = requires(T lhs, T rhs) { lhs + rhs; };
        }
        namespace other {
            template<class T>
            concept Addable = true;
        }
    )";
    auto const ctx = scanCode(source);
    ASSERT_EQ(ctx.concepts.size(), 2);
    EXPECT_TRUE(ctx.functions.empty());
    auto const& definition = ctx.concepts[0];
    EXPECT_EQ(definition.name, "::api::Addable");
    EXPECT_EQ(definition.constraint, "requires(T lhs, T rhs) { lhs + rhs; }");
    ASSERT_EQ(definition.templateParams.size(), 1);
    EXPECT_EQ(definition.templateParams[0].name, "T");
    ASSERT_TRUE(definition.doc.has_value());
    EXPECT_EQ(definition.doc->brief, "Supports addition.");
    EXPECT_EQ(definition.doc->templateParams.at("T"), "Operand type.");
    ASSERT_EQ(definition.locations.size(), 1);
    auto const& range = definition.locations[0];
    EXPECT_TRUE(source.substr(range.start.byte, range.end.byte - range.start.byte).starts_with("template<class T>"));
    auto const& constraint = definition.constraintLocation;
    EXPECT_EQ(source.substr(constraint.start.byte, constraint.end.byte - constraint.start.byte), definition.constraint);
    ASSERT_TRUE(ctx.comments[0].ownerLocation.has_value());
    EXPECT_EQ(ctx.comments[0].ownerLocation->start.byte, range.start.byte);

    auto const merged = ContextMerger::merge({ctx, ctx});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->concepts.size(), 2);
    EXPECT_EQ(merged->concepts[0].locations.size(), 2);
    EXPECT_EQ(merged->concepts[1].name, "::other::Addable");
}

TEST_F(ScannerTestFixture, InlineCodeKeepsBlockCommandTextOutOfProse)
{
    auto const context = scanCode(R"CPP(/**
 * Determine if a system file is associated with the log.
 * @return `true` if a system file is associated and opened for
 * writing.
 */
bool isOpen();

/**
 * Opening sentence. Further explanation with `inline code`.
 *
 * A second paragraph.
 * @note ``x`` is special.
 * @return `true` if it opens.
 * @code{.cpp}
 * bool open = isOpen();
 * @endcode
 */
bool open();
)CPP");
    ASSERT_EQ(context.functions.size(), 2);
    ASSERT_TRUE(context.functions[0].doc.has_value());
    auto const& simple = *context.functions[0].doc;
    EXPECT_EQ(simple.brief, "Determine if a system file is associated with the log.");
    EXPECT_FALSE(simple.description.has_value());
    EXPECT_FALSE(simple.locations.description.has_value());
    ASSERT_EQ(simple.tags.size(), 1);
    EXPECT_EQ(simple.tags[0].description, "`true` if a system file is associated and opened for\nwriting.");
    EXPECT_EQ(simple.tags[0].location.start.line, 3);
    EXPECT_EQ(simple.tags[0].location.end.line, 4);

    ASSERT_TRUE(context.functions[1].doc.has_value());
    auto const& detailed = *context.functions[1].doc;
    EXPECT_EQ(detailed.brief, "Opening sentence.");
    ASSERT_TRUE(detailed.description.has_value());
    EXPECT_EQ(*detailed.description, "Further explanation with `inline code`.\n\nA second paragraph.");
    ASSERT_EQ(detailed.tags.size(), 2);
    EXPECT_EQ(detailed.tags[0].description, "``x`` is special.");
    ASSERT_EQ(detailed.examples.size(), 1);
    EXPECT_TRUE(detailed.examples[0].value_of().contains("bool open = isOpen();"));
}

TEST_F(ScannerTestFixture, MemberGroupMarkersPreserveImplicitBriefAndDeclarationOwnership)
{
    auto const context = scanCode(R"CPP(struct Buffer {
    /**
     * Return a pointer to beginning of the storage.
     * @note The return type is guaranteed to be a pointer to a single byte.
     */
    /** @{ */
    [[nodiscard]] unsigned char const* data() const noexcept { return nullptr; }
    unsigned char* data() noexcept { return nullptr; }
    /** @} */
    void outside();
};
/// @{
/** First sentence. More detail. */
void grouped();
/// @}
void ungrouped();
)CPP");
    ASSERT_EQ(context.memberFunctions.size(), 3);
    auto const& first = context.memberFunctions[0];
    auto const& second = context.memberFunctions[1];
    ASSERT_TRUE(first.doc.has_value());
    EXPECT_EQ(first.doc->brief, "Return a pointer to beginning of the storage.");
    ASSERT_TRUE(first.doc->locations.brief.has_value());
    EXPECT_EQ(first.doc->locations.brief->start.line, 3);
    EXPECT_EQ(first.doc->locations.brief->start.column, 8);
    ASSERT_EQ(first.doc->tags.size(), 1);
    EXPECT_EQ(first.doc->tags.front().kind, "note");
    ASSERT_TRUE(first.memberGroupLocation.has_value());
    ASSERT_TRUE(second.memberGroupLocation.has_value());
    EXPECT_EQ(first.memberGroupLocation->start.line, 6);
    EXPECT_EQ(second.memberGroupLocation->end.line, 9);
    EXPECT_FALSE(second.doc.has_value());
    EXPECT_FALSE(context.memberFunctions[2].memberGroupLocation.has_value());
    ASSERT_EQ(context.functions.size(), 2);
    ASSERT_TRUE(context.functions[0].doc.has_value());
    EXPECT_EQ(context.functions[0].doc->brief, "First sentence.");
    EXPECT_EQ(context.functions[0].doc->description, "More detail.");
    EXPECT_TRUE(context.functions[0].memberGroupLocation.has_value());
    EXPECT_FALSE(context.functions[1].memberGroupLocation.has_value());
    ASSERT_TRUE(context.comments[0].ownerLocation.has_value());
    EXPECT_EQ(context.comments[0].ownerLocation->start.line, 7);
    EXPECT_FALSE(context.comments[1].ownerLocation.has_value());
    EXPECT_FALSE(context.comments[2].ownerLocation.has_value());
}

TEST_F(ScannerTestFixture, DistributesGroupDocumentationFromFirstDocumentedMember)
{
    auto const source = scanCode(R"CPP(struct Log {
    /** @{ */
    void before();
    /** @brief Writes a line. */
    void write();
    void writeln();
    /** @brief Flushes the log. */
    void flush();
    /** @} */
    void outside();
};)CPP");
    auto const definitions = scanCode(R"CPP(void Log::writeln() {})CPP");
    auto const shared = ContextMerger::merge({definitions, source}, DistributeGroupDocs{true});
    ASSERT_TRUE(shared.has_value()) << shared.error();
    auto const& members = shared->memberFunctions;
    ASSERT_EQ(members.size(), 5);
    for (auto name : {"before", "writeln"}) {
        auto const entry = std::ranges::find(members, name, &MemberFunction::name);
        ASSERT_NE(entry, members.end());
        ASSERT_TRUE(entry->doc.has_value());
        EXPECT_EQ(entry->doc->brief, "Writes a line.");
        EXPECT_TRUE(entry->doc->inheritedFromMemberGroup);
        ASSERT_TRUE(entry->doc->locations.brief.has_value());
        EXPECT_EQ(entry->doc->locations.brief->start.line, 4);
    }

    ASSERT_TRUE(members[3].doc.has_value());
    EXPECT_EQ(members[3].doc->brief, "Flushes the log.");
    EXPECT_FALSE(members[3].doc->inheritedFromMemberGroup);
    EXPECT_FALSE(members[4].doc.has_value());

    auto const explicitDocumentation = scanCode(R"CPP(
/** @brief Writes a newline. */
void Log::writeln() {}
)CPP");
    auto const mergedAgain = ContextMerger::merge({*shared, explicitDocumentation}, DistributeGroupDocs{true});
    ASSERT_TRUE(mergedAgain.has_value());
    ASSERT_TRUE(mergedAgain->memberFunctions[0].doc.has_value());
    EXPECT_EQ(mergedAgain->memberFunctions[0].doc->brief, "Writes a newline.");
    EXPECT_FALSE(mergedAgain->memberFunctions[0].doc->inheritedFromMemberGroup);
}

TEST_F(ScannerTestFixture, KeepsMemberGroupOffsetsLocalToEachInput)
{
    auto const written = scanCode(R"CPP(/** @{ */
/** @brief Available. */
void available();
void alias();
/** @} */
)CPP");
    auto const unwritten = scanCode(R"CPP(/** @{ */
void unrelated();
/** @} */
)CPP");
    auto const merged = ContextMerger::merge({written, unwritten}, DistributeGroupDocs{true});
    ASSERT_TRUE(merged.has_value());
    ASSERT_EQ(merged->functions.size(), 3);
    ASSERT_TRUE(merged->functions[1].doc.has_value());
    EXPECT_EQ(merged->functions[1].doc->brief, "Available.");
    EXPECT_FALSE(merged->functions[2].doc.has_value());
}

TEST_F(ScannerTestFixture, ReusesDocumentationWithOverloadScopesAndSourceLocations)
{
    auto const source = scanCode(R"CPP(namespace api {
struct Helper {};
/**
 * @brief Opens an integer.
 *
 * See @ref Helper.
 * @param value Integer to open.
 * @return The original result.
 */
int open(int value);
/** @brief Opens a double. */
int open(double value);
}
)CPP");
    auto const wrappers = scanCode(R"CPP(namespace wrapper {
struct Helper {};
/**
 * @copydoc ::api::open(int)
 * Adds wrapper details.
 * @return The wrapper result.
 */
int all(int value);
/** @brief \copybrief ::api::open(double) */
int brief(double value);
/**
 * @brief Local brief.
 * \copydetails all(int)
 */
int details(int value);
/** @copydoc ::api::open */
int ambiguous();
/** @copydoc absent() */
int missing();
/** @copydoc other() */
int cycle();
/** @copydoc cycle() */
int other();
}
)CPP");
    auto const merged = ContextMerger::merge({wrappers, source});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_TRUE(merged->functions[0].doc.has_value());
    auto const& all = *merged->functions[0].doc;
    ASSERT_TRUE(all.resolvedCopy);
    EXPECT_TRUE(all.resolvedCopy->brief.value_or("").starts_with("Opens an integer."));
    EXPECT_EQ(all.copyDirectives[0].location.start.line, 4);
    ASSERT_TRUE(all.copyDirectives[0].targetLocation.has_value());
    EXPECT_EQ(all.copyDirectives[0].targetLocation->start.line, 3);
    ASSERT_TRUE(all.resolvedCopy->description.has_value());
    EXPECT_TRUE(all.resolvedCopy->description->starts_with("See @ref Helper."));
    EXPECT_TRUE(all.resolvedCopy->description->ends_with("Adds wrapper details."));
    ASSERT_EQ(all.resolvedCopy->descriptionReferences.size(), 1);
    auto const& related = all.resolvedCopy->descriptionReferences[0];
    ASSERT_TRUE(related.targetLocation.has_value());
    EXPECT_EQ(related.targetLocation->start.byte, merged->structs[1].locations[0].start.byte);
    EXPECT_EQ(all.resolvedCopy->params.at("value"), "Integer to open.");
    ASSERT_EQ(all.resolvedCopy->tags.size(), 1);
    EXPECT_EQ(all.resolvedCopy->tags[0].description, "The wrapper result.");

    ASSERT_TRUE(merged->functions[1].doc.has_value());
    auto const& brief = *merged->functions[1].doc;
    ASSERT_TRUE(brief.resolvedCopy);
    EXPECT_TRUE(brief.resolvedCopy->brief.value_or("").starts_with("Opens a double."));
    EXPECT_FALSE(brief.resolvedCopy->description.has_value());
    ASSERT_TRUE(merged->functions[2].doc.has_value());
    auto const& details = *merged->functions[2].doc;
    ASSERT_TRUE(details.resolvedCopy);
    EXPECT_TRUE(details.resolvedCopy->brief.value_or("").starts_with("Local brief."));
    EXPECT_EQ(details.resolvedCopy->description, all.resolvedCopy->description);
    EXPECT_EQ(details.resolvedCopy->params.at("value"), "Integer to open.");

    for (auto const index : {3uz, 4uz, 5uz, 6uz}) {
        ASSERT_TRUE(merged->functions[index].doc.has_value());
        auto const& copy = merged->functions[index].doc->copyDirectives[0];
        ASSERT_TRUE(copy.diagnostic.has_value());
        EXPECT_FALSE(copy.targetLocation.has_value());
    }

    ASSERT_TRUE(merged->functions[3].doc.has_value());
    ASSERT_TRUE(merged->functions[4].doc.has_value());
    ASSERT_TRUE(merged->functions[5].doc.has_value());
    EXPECT_TRUE(merged->functions[3].doc->copyDirectives[0].diagnostic.value_or("").starts_with("Ambiguous"));
    EXPECT_TRUE(merged->functions[4].doc->copyDirectives[0].diagnostic.value_or("").starts_with(
        "Documentation copy target not found"
    ));
    EXPECT_TRUE(merged->functions[5].doc->copyDirectives[0].diagnostic.value_or("").starts_with("Cyclic"));

    auto const repeated = ContextMerger::merge({*merged});
    ASSERT_TRUE(repeated.has_value());
    ASSERT_TRUE(repeated->functions[0].doc.has_value());
    EXPECT_EQ(repeated->functions[0].doc->resolvedCopy->description, all.resolvedCopy->description);
}

TEST_F(ScannerTestFixture, LoadsStandaloneMarkdownAndResolvesItsFileReferencesAsPages)
{
    std::string const markdown = "\r\n# Project *Guide*\r\n\r\nThis is prose.\r\n\r\n```cpp\r\nint sample;\r\n```\r\n";
    auto const manual = parse::extractContext(SourceText{markdown}, "docs/guide.md");
    auto const api =
        parse::extractContext(SourceText{"/** @brief Read @ref docs/guide.md. */\nvoid open();"}, "api.hpp");
    ASSERT_TRUE(manual.has_value() && api.has_value());
    ASSERT_EQ(manual->pages.size(), 1);
    auto const& page = manual->pages[0];
    EXPECT_TRUE(page.isMarkdown);
    EXPECT_TRUE(page.titleFromHeading);
    EXPECT_EQ(page.title, "Project Guide");
    EXPECT_EQ(page.location.start.line, 2);
    EXPECT_EQ(page.location.start.column, 1);
    EXPECT_EQ(page.location.start.byte, 2);
    EXPECT_EQ(page.location.end.byte, markdown.find("\r\n", 2));
    EXPECT_EQ(page.doc.description, markdown);
    EXPECT_TRUE(manual->variables.empty());
    auto const merged = ContextMerger::merge({*api, *manual});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_TRUE(merged->functions[0].doc.has_value());
    auto const& references = merged->functions[0].doc->briefReferences;
    ASSERT_EQ(references.size(), 1);
    EXPECT_EQ(references[0].targetPage, page.id);
    EXPECT_EQ(references[0].label, "Project Guide");
    ASSERT_TRUE(references[0].targetLocation.has_value());
    EXPECT_EQ(references[0].targetLocation->file, "docs/guide.md");
    EXPECT_EQ(references[0].targetLocation->start.line, 2);
}

TEST_F(ScannerTestFixture, MarkdownImageRangesLocateWrittenReferences)
{
    std::string const source =
        "# Manual\r\n\r\nSee ![diagram](media.svg?raw=true) here.\r\n"
        "\r\n```text\r\n![literal](not-a-file.svg)\r\n```\r\n";
    auto const context = parse::extractContext(SourceText{source}, "docs/manual.md");
    ASSERT_TRUE(context.has_value());
    ASSERT_EQ(context->pages.size(), 1);
    auto const& images = context->pages[0].images;
    ASSERT_EQ(images.size(), 1);
    auto const& image = images[0];
    EXPECT_EQ(image.url, "media.svg?raw=true");
    EXPECT_EQ(image.location.file, "docs/manual.md");
    EXPECT_EQ(image.location.start.line, 3);
    EXPECT_EQ(image.location.start.column, 5);
    EXPECT_EQ(
        source.substr(image.location.start.byte, image.location.end.byte - image.location.start.byte),
        "![diagram](media.svg?raw=true)"
    );
}

TEST_F(ScannerTestFixture, CodeIncludeDirectivesPreserveTargetsAndHostLocations)
{
    std::string const source = R"CPP(/** @page Guide A guide
 * Before.
 * \snippet "a file.cpp" [build a widget]
 * After.
 */
/** @snippet this */
void broken();
/** @include demo.cpp */
void full();
/** @include{doc} demo.cpp */
void unsupported();
)CPP";
    auto const context = parse::extractContext(SourceText{source}, "guide.hpp");
    ASSERT_TRUE(context.has_value());
    ASSERT_EQ(context->pages.size(), 1);
    auto const& page = context->pages[0];
    ASSERT_EQ(page.doc.includedCode.size(), 1);
    auto const& snippet = page.doc.includedCode[0];
    EXPECT_EQ(snippet.file, "a file.cpp");
    EXPECT_EQ(snippet.block, "build a widget");
    EXPECT_EQ(snippet.location.file, "guide.hpp");
    EXPECT_EQ(snippet.location.start.line, 3);
    EXPECT_EQ(snippet.location.start.column, 4);
    ASSERT_TRUE(snippet.offset.has_value());
    auto const raw =
        source.substr(snippet.location.start.byte, snippet.location.end.byte - snippet.location.start.byte);
    ASSERT_TRUE(page.doc.description.has_value());
    EXPECT_EQ(raw, page.doc.description->substr(*snippet.offset, snippet.length));
    ASSERT_EQ(context->functions.size(), 3);
    ASSERT_TRUE(context->functions[0].doc.has_value());
    EXPECT_EQ(context->functions[0].doc->includedCode[0].diagnostic, "Expected a file and block ID for @snippet");
    ASSERT_TRUE(context->functions[1].doc.has_value());
    EXPECT_EQ(context->functions[1].doc->includedCode[0].diagnostic, "Included source 'demo.cpp' was not scanned");
    ASSERT_TRUE(context->functions[2].doc.has_value());
    EXPECT_EQ(context->functions[2].doc->includedCode[0].diagnostic, "Unsupported @include modifier 'doc'");
}

TEST_F(ScannerTestFixture, ImageCommandsRetainFormatCaptionDimensionsAndHostRanges)
{
    std::string const source = R"CPP(/** @page Guide A guide
 * Before.
 * \image html "diagram one.svg" "A drawing" width=50% height=200
 * After.
 */
/** @brief Draw a chart.
 * @image latex graph.pdf "Print chart" width=10cm
 * @image html
 */
void draw();
)CPP";
    auto const context = parse::extractContext(SourceText{source}, "guide.hpp");
    ASSERT_TRUE(context.has_value());
    ASSERT_EQ(context->pages.size(), 1);
    auto const& page = context->pages[0];
    ASSERT_EQ(page.doc.images.size(), 1);
    auto const& image = page.doc.images[0];
    EXPECT_EQ(image.url, "diagram one.svg");
    EXPECT_EQ(image.format, "html");
    EXPECT_EQ(image.caption, "A drawing");
    EXPECT_EQ(image.width, "50%");
    EXPECT_EQ(image.height, "200");
    EXPECT_EQ(image.location.file, "guide.hpp");
    EXPECT_EQ(image.location.start.line, 3);
    EXPECT_EQ(image.location.start.column, 4);
    ASSERT_TRUE(image.offset.has_value());
    auto const spelling = source.substr(image.location.start.byte, image.location.end.byte - image.location.start.byte);
    ASSERT_TRUE(page.doc.description.has_value());
    EXPECT_EQ(spelling, page.doc.description->substr(*image.offset, image.length));
    ASSERT_EQ(context->functions.size(), 1);
    ASSERT_TRUE(context->functions[0].doc.has_value());
    auto const& images = context->functions[0].doc->images;
    ASSERT_EQ(images.size(), 2);
    EXPECT_EQ(images[0].format, "latex");
    EXPECT_FALSE(images[0].offset.has_value());
    EXPECT_TRUE(images[1].diagnostic.has_value());
}

TEST_F(ScannerTestFixture, ResolvesQuotedAndQualifiedFileReferences)
{
    auto const docs = parse::extractContext(
        SourceText{R"CPP(/**
 * @brief Open @ref include/api.hpp, @ref "Guide File.hpp" "the guide", or @ref api.hpp.
 */
void open();
)CPP"},
        "/root/docs/current.hpp"
    );
    auto const api = parse::extractContext(SourceText{"void api();"}, "/root/include/api.hpp");
    auto const other = parse::extractContext(SourceText{"void other();"}, "/root/extra/api.hpp");
    auto const guide = parse::extractContext(SourceText{"void guide();"}, "/root/docs/Guide File.hpp");
    ASSERT_TRUE(docs.has_value() && api.has_value() && other.has_value() && guide.has_value());
    auto const merged = ContextMerger::merge({*docs, *api, *other, *guide});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    auto const open = std::ranges::find(merged->functions, "::open", &Function::name);
    ASSERT_NE(open, merged->functions.end());
    ASSERT_TRUE(open->doc.has_value());
    auto const& links = open->doc->briefReferences;
    ASSERT_EQ(links.size(), 3);
    ASSERT_TRUE(links[0].targetLocation.has_value());
    EXPECT_EQ(links[0].target, "include/api.hpp");
    EXPECT_EQ(links[0].targetLocation->file, "/root/include/api.hpp");
    EXPECT_EQ(links[0].targetLocation->start.line, 1);
    ASSERT_TRUE(links[1].targetLocation.has_value());
    EXPECT_EQ(links[1].targetLocation->file, "/root/docs/Guide File.hpp");
    EXPECT_EQ(links[1].label, "the guide");
    EXPECT_FALSE(links[2].targetLocation.has_value());
    EXPECT_EQ(links[2].diagnostic, "Ambiguous documentation file reference 'api.hpp'");
}

TEST_F(ScannerTestFixture, ResolvesAuthoredAnchorsAndChecksSubpageHierarchy)
{
    auto const guide = scanCode(R"CPP(/** @page Guide A guide
 * @section install Getting started
 * See @ref options and @ref pin-point.
 * \subsection options Options
 * Inline @anchor pin-point text goes here.
 * Read these settings.
 * @subpage Leaf
 * @code
 * @section ignored Literal heading
 * @ref Missing
 * @endcode
 */
/** @page Leaf Further reading
 * @subpage Guide
 */
)CPP");
    auto const index = scanCode(R"CPP(/** @mainpage Manual
 * @subpage Guide "Start here"
 */
/** @brief See @ref install. */
void open();
/** @page Other Another guide
 * @subpage Leaf
 */
)CPP");
    auto const merged = ContextMerger::merge({index, guide});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->pages.size(), 4);
    auto const& authored = merged->pages[2];
    EXPECT_EQ(authored.id, "Guide");
    EXPECT_EQ(authored.parentPage, "index");
    ASSERT_EQ(authored.anchors.size(), 3);
    EXPECT_EQ(authored.anchors[0].id, "install");
    EXPECT_EQ(authored.anchors[0].level, 1);
    EXPECT_EQ(authored.anchors[1].level, 2);
    EXPECT_EQ(authored.anchors[2].level, 0);
    EXPECT_EQ(authored.anchors[2].location.start.line, 5);
    ASSERT_TRUE(authored.doc.description.has_value());
    EXPECT_EQ(
        authored.doc.description->substr(authored.anchors[1].offset, authored.anchors[1].length),
        "\\subsection options Options"
    );
    ASSERT_EQ(authored.doc.descriptionReferences.size(), 3);
    EXPECT_EQ(authored.doc.descriptionReferences[0].targetAnchor, "options");
    EXPECT_EQ(authored.doc.descriptionReferences[0].label, "Options");
    EXPECT_EQ(authored.doc.descriptionReferences[1].targetAnchor, "pin-point");
    EXPECT_EQ(authored.doc.descriptionReferences[1].label, "pin-point");
    EXPECT_TRUE(authored.doc.descriptionReferences[2].diagnostic.has_value());
    EXPECT_EQ(merged->pages[3].parentPage, "Other");
    EXPECT_TRUE(merged->pages[3].doc.descriptionReferences[0].diagnostic.has_value());
    ASSERT_TRUE(merged->functions[0].doc.has_value());
    auto const& fromApi = merged->functions[0].doc->briefReferences[0];
    EXPECT_EQ(fromApi.targetPage, "Guide");
    EXPECT_EQ(fromApi.targetAnchor, "install");
    EXPECT_EQ(fromApi.label, "Getting started");

    auto const duplicate = scanCode("/** @page Duplicate Duplicates\n * @anchor pin-point\n */");
    auto const ambiguous = ContextMerger::merge({*merged, duplicate});
    ASSERT_TRUE(ambiguous.has_value());
    ASSERT_TRUE(ambiguous->pages[2].anchors[2].diagnostic.has_value());
    auto const& ambiguousLink = ambiguous->pages[2].doc.descriptionReferences[1];
    EXPECT_FALSE(ambiguousLink.targetAnchor.has_value());
    EXPECT_TRUE(ambiguousLink.diagnostic.has_value());
}

TEST_F(ScannerTestFixture, AuthoredPagesAreDetachedAndResolveReferencesAcrossInputs)
{
    auto const guide = scanCode(R"CPP(/**
 * @page Guide How to use the API
 *
 * Call @ref api::open to get started.
 *
 * Keep the same handle.
 */
void unrelated();
)CPP");
    auto const library = scanCode(R"CPP(namespace api {
/** @brief Read @ref Guide "the guide". */
void open();
}
/// \mainpage Project manual
/// Start with @ref Guide.
)CPP");
    auto const merged = ContextMerger::merge({guide, library});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->pages.size(), 2);
    ASSERT_EQ(merged->functions.size(), 2);
    auto const& page = merged->pages[0];
    EXPECT_EQ(page.title, "How to use the API");
    EXPECT_EQ(page.location.start.line, 2);
    EXPECT_EQ(page.doc.description, "Call @ref api::open to get started.\n\nKeep the same handle.");
    ASSERT_EQ(page.doc.descriptionReferences.size(), 1);
    EXPECT_EQ(page.doc.descriptionReferences[0].offset, 5);
    ASSERT_TRUE(page.doc.descriptionReferences[0].targetLocation.has_value());
    EXPECT_EQ(page.doc.descriptionReferences[0].targetLocation->start.line, 3);
    EXPECT_TRUE(merged->pages[1].isMainPage);
    EXPECT_EQ(merged->pages[1].id, "index");
    ASSERT_EQ(merged->pages[1].doc.descriptionReferences.size(), 1);
    EXPECT_EQ(merged->pages[1].doc.descriptionReferences[0].targetPage, "Guide");
    EXPECT_EQ(merged->pages[1].doc.descriptionReferences[0].label, "How to use the API");
    EXPECT_FALSE(merged->functions[0].doc.has_value());
    EXPECT_FALSE(merged->comments[0].ownerLocation.has_value());
    ASSERT_TRUE(merged->functions[1].doc.has_value());
    ASSERT_EQ(merged->functions[1].doc->briefReferences.size(), 1);
    EXPECT_EQ(merged->functions[1].doc->briefReferences[0].targetPage, "Guide");

    auto const duplicate = scanCode("/** @page Guide A duplicate title */");
    auto const ambiguous = ContextMerger::merge({*merged, duplicate});
    ASSERT_TRUE(ambiguous.has_value());
    ASSERT_TRUE(ambiguous->pages[0].diagnostic.has_value());
    ASSERT_TRUE(ambiguous->functions[1].doc.has_value());
    auto const& reference = ambiguous->functions[1].doc->briefReferences[0];
    EXPECT_FALSE(reference.targetPage.has_value());
    ASSERT_TRUE(reference.diagnostic.has_value());
    EXPECT_EQ(*reference.diagnostic, "Ambiguous authored page reference 'Guide'");
}

TEST_F(ScannerTestFixture, ResolvesSymbolicOperatorReferencesAndScopedParameterTypes)
{
    auto const source = scanCode(R"CPP(namespace json {
struct Value {};
std::istream& operator>>(std::istream&, Value&);
/** @see json::operator>>(std::istream&, json::Value&), json::operator>>(), json::operator>> */
std::ostream& operator<<(std::ostream&, Value const&);
bool operator<(Value const&, Value const&);
/** @see json::operator<(json::Value const&, json::Value const&) */
void compare();
struct Callable { void operator()(int); void operator[](int); };
/** @see Callable::operator()(int), Callable::operator[](int) */
void call();
int find();
int find(int);
/** @see find() */
void findDefault();
})CPP");
    ASSERT_TRUE(source.functions[1].doc.has_value());
    auto const& operators = source.functions[1].doc->seeAlso;
    ASSERT_EQ(operators.size(), 3);
    EXPECT_EQ(operators[0].target, "json::operator>>(std::istream&, json::Value&)");
    EXPECT_EQ(operators[1].target, "json::operator>>()");
    EXPECT_EQ(operators[2].target, "json::operator>>");
    for (auto const& link : operators) {
        ASSERT_TRUE(link.targetLocation.has_value()) << link.diagnostic.value_or("");
        EXPECT_EQ(link.targetLocation->start.line, 3);
    }

    ASSERT_TRUE(source.functions[3].doc.has_value());
    auto const& comparison = source.functions[3].doc->seeAlso[0];
    ASSERT_TRUE(comparison.targetLocation.has_value()) << comparison.diagnostic.value_or("");
    EXPECT_EQ(comparison.targetLocation->start.line, 6);
    ASSERT_TRUE(source.functions[4].doc.has_value());
    ASSERT_EQ(source.functions[4].doc->seeAlso.size(), 2);
    for (auto const& link : source.functions[4].doc->seeAlso)
        ASSERT_TRUE(link.targetLocation.has_value()) << link.diagnostic.value_or("");

    ASSERT_TRUE(source.functions[7].doc.has_value());
    auto const& zero = source.functions[7].doc->seeAlso[0];
    ASSERT_TRUE(zero.targetLocation.has_value()) << zero.diagnostic.value_or("");
    EXPECT_EQ(zero.targetLocation->start.line, 12);

    auto const second = scanCode(R"CPP(namespace other {struct Value {};}
namespace json { std::istream& operator>>(std::istream&, other::Value&); }
)CPP");
    auto const merged = ContextMerger::merge({source, second});
    ASSERT_TRUE(merged.has_value());
    ASSERT_TRUE(merged->functions[1].doc.has_value());
    auto const& links = merged->functions[1].doc->seeAlso;
    ASSERT_TRUE(links[0].targetLocation.has_value()) << links[0].diagnostic.value_or("");
    EXPECT_EQ(links[0].targetLocation->start.line, 3);
    EXPECT_FALSE(links[1].targetLocation.has_value());
    ASSERT_TRUE(links[1].diagnostic.has_value());
    EXPECT_TRUE(links[1].diagnostic->starts_with("Ambiguous"));
}

TEST_F(ScannerTestFixture, AmbiguousReferencesAreDiagnosedAndPinnedSignaturesResolve)
{
    auto const verify = [&](std::string_view firstFile, std::string_view secondFile) {
        auto const docs = parse::extractContext(
            SourceText{R"CPP(
void read(double);
void read();
/** @see read, read(), read(int) */
void use();
)CPP"},
            std::string(secondFile),
            DocumentationResolution::Deferred
        );
        auto const overload = parse::extractContext(
            SourceText{"void read(int);"}, std::string(firstFile), DocumentationResolution::Deferred
        );
        ASSERT_TRUE(docs.has_value());
        ASSERT_TRUE(overload.has_value());
        auto const merged = ContextMerger::merge({*docs, *overload});
        ASSERT_TRUE(merged.has_value()) << merged.error();
        auto const use = std::ranges::find(merged->functions, "::use", &Function::name);
        ASSERT_NE(use, merged->functions.end());
        ASSERT_TRUE(use->doc.has_value());
        auto const& links = use->doc->seeAlso;
        ASSERT_EQ(links.size(), 3);
        EXPECT_FALSE(links[0].targetLocation.has_value());
        ASSERT_TRUE(links[0].diagnostic.has_value());
        EXPECT_TRUE(links[0].diagnostic->starts_with("Ambiguous"));
        ASSERT_TRUE(links[1].targetLocation.has_value());
        EXPECT_EQ(links[1].targetLocation->file, secondFile);
        EXPECT_EQ(links[1].targetLocation->start.line, 3);
        ASSERT_TRUE(links[2].targetLocation.has_value());
        EXPECT_EQ(links[2].targetLocation->file, firstFile);
    };
    verify("aaa.h", "zzz.h");
    verify("zzz.h", "aaa.h");
}

TEST_F(ScannerTestFixture, UnqualifiedReferencesResolveOnlyWhenTheGlobalMatchIsUnique)
{
    auto const unique = scanCode(R"CPP(namespace api { struct Widget {}; }
/** @brief See @ref Widget. */
void use();
)CPP");
    ASSERT_EQ(unique.functions.size(), 1);
    ASSERT_EQ(unique.structs.size(), 1);
    ASSERT_TRUE(unique.functions[0].doc.has_value());
    ASSERT_EQ(unique.functions[0].doc->briefReferences.size(), 1);
    auto const& resolved = unique.functions[0].doc->briefReferences[0];
    ASSERT_TRUE(resolved.targetLocation.has_value()) << resolved.diagnostic.value_or("");
    EXPECT_EQ(resolved.targetLocation->start.byte, unique.structs[0].locations[0].start.byte);

    auto const ambiguous = scanCode(R"CPP(namespace api { struct Widget {}; }
namespace other { struct Widget {}; }
/** @brief See @ref Widget. */
void use();
)CPP");
    ASSERT_EQ(ambiguous.structs.size(), 2);
    ASSERT_TRUE(ambiguous.functions[0].doc.has_value());
    auto const& unresolved = ambiguous.functions[0].doc->briefReferences[0];
    EXPECT_FALSE(unresolved.targetLocation.has_value());
    EXPECT_EQ(unresolved.diagnostic, "Ambiguous documentation reference 'Widget'");

    auto const scoped = scanCode(R"CPP(namespace api { struct Widget {}; }
namespace other {
struct Widget {};
/** @brief See @ref Widget. */
void use();
}
)CPP");
    ASSERT_EQ(scoped.structs.size(), 2);
    ASSERT_TRUE(scoped.functions[0].doc.has_value());
    auto const& local = scoped.functions[0].doc->briefReferences[0];
    ASSERT_TRUE(local.targetLocation.has_value()) << local.diagnostic.value_or("");
    EXPECT_EQ(local.targetLocation->start.byte, scoped.structs[1].locations[0].start.byte);
}

TEST_F(ScannerTestFixture, MergedSymbolLinksChooseTheSameOccurrenceInEitherInputOrder)
{
    auto const declaration = parse::extractContext(
        SourceText{"void target(int);\n/** @see target(int) */\nvoid use();\n"},
        "a.hpp",
        DocumentationResolution::Deferred
    );
    auto const definition =
        parse::extractContext(SourceText{"void target(int) {}\n"}, "z.cpp", DocumentationResolution::Deferred);
    ASSERT_TRUE(declaration.has_value());
    ASSERT_TRUE(definition.has_value());
    for (auto const& inputs : {
             std::vector<Context>{*declaration, *definition},
             std::vector<Context>{*definition, *declaration},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        auto const use =
            std::ranges::find_if(merged->functions, [](Function const& function) { return function.name == "::use"; });
        ASSERT_NE(use, merged->functions.end());
        ASSERT_TRUE(use->doc.has_value());
        ASSERT_EQ(use->doc->seeAlso.size(), 1);
        ASSERT_TRUE(use->doc->seeAlso[0].targetLocation.has_value());
        EXPECT_EQ(use->doc->seeAlso[0].targetLocation->file, "a.hpp");
        EXPECT_EQ(use->doc->seeAlso[0].targetLocation->start.line, 1);
    }
}

TEST_F(ScannerTestFixture, MergesQualifiedMemberOverloadsAcrossFilesInEitherOrder)
{
    auto const header = parse::extractContext(
        SourceText{
            "namespace api { struct Reader { /** @brief Lvalue read. */ int read() const &; int read() &&; }; }\n"
        },
        "reader.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{"int api::Reader::read() const & { return 1; }\nint api::Reader::read() && { return 2; }\n"},
        "reader.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();

    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        ASSERT_EQ(merged->memberFunctions.size(), 2);
        for (auto const& member : merged->memberFunctions) {
            EXPECT_EQ(member.className, "::api::Reader");
            ASSERT_EQ(member.locations.size(), 2);
            EXPECT_TRUE(std::ranges::any_of(member.locations, [](SourceRange const& location) {
                return location.file == "reader.hpp";
            }));
            EXPECT_TRUE(std::ranges::any_of(member.locations, [](SourceRange const& location) {
                return location.file == "reader.cpp";
            }));
            if (member.qualifiers.refQualifier == "&") {
                ASSERT_TRUE(member.doc.has_value());
                EXPECT_EQ(member.doc->brief, "Lvalue read.");
            } else {
                EXPECT_EQ(member.qualifiers.refQualifier, "&&");
                EXPECT_FALSE(member.doc.has_value());
            }
        }
    }
}

TEST_F(ScannerTestFixture, ResolvesNamespaceAliasesAndUsingDeclarationsAcrossFiles)
{
    auto const api = parse::extractContext(
        SourceText{"namespace api { struct Record {}; void read(int); void read(double); }\n"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const client = parse::extractContext(
        SourceText{"namespace client { namespace short_api = api; using api::read; "
                   "/** @see short_api::Record, read(int), ::client::short_api::Record, short_api */ void use(); }\n"
                   "/** @see client::short_api::Record, client::read(int), client::short_api */ void outside();\n"},
        "client.hpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(api.has_value()) << api.error();
    ASSERT_TRUE(client.has_value()) << client.error();
    ASSERT_EQ(client->scopeBindings.size(), 2);
    for (auto const& inputs : {
             std::vector<Context>{*api, *client},
             std::vector<Context>{*client, *api},
         }) {
        auto merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        auto const use = std::ranges::find(merged->functions, "::client::use", &Function::name);
        ASSERT_NE(use, merged->functions.end());
        ASSERT_TRUE(use->doc.has_value());
        ASSERT_EQ(use->doc->seeAlso.size(), 4);
        for (auto const& reference : use->doc->seeAlso) {
            ASSERT_TRUE(reference.targetLocation.has_value()) << reference.diagnostic.value_or("");
            EXPECT_EQ(reference.targetLocation->file, "api.hpp");
        }

        auto const outside = std::ranges::find(merged->functions, "::outside", &Function::name);
        ASSERT_NE(outside, merged->functions.end());
        ASSERT_TRUE(outside->doc.has_value());
        ASSERT_EQ(outside->doc->seeAlso.size(), 3);
        for (auto const& reference : outside->doc->seeAlso) {
            ASSERT_TRUE(reference.targetLocation.has_value()) << reference.diagnostic.value_or("");
            EXPECT_EQ(reference.targetLocation->file, "api.hpp");
        }
    }
}

TEST_F(ScannerTestFixture, ScopeBindingsBeginAtTheirDeclaration)
{
    auto const context = scanCode(R"CPP(
        namespace api { struct Record {}; }
        namespace client {
            /** @see late::Record */ void before();
            namespace late = api;
            /** @see late::Record */ void after();
        }
    )CPP");
    auto const before = std::ranges::find(context.functions, "::client::before", &Function::name);
    auto const after = std::ranges::find(context.functions, "::client::after", &Function::name);
    ASSERT_NE(before, context.functions.end());
    ASSERT_NE(after, context.functions.end());
    ASSERT_TRUE(before->doc.has_value());
    ASSERT_TRUE(after->doc.has_value());
    ASSERT_EQ(before->doc->seeAlso.size(), 1);
    ASSERT_EQ(after->doc->seeAlso.size(), 1);
    EXPECT_FALSE(before->doc->seeAlso[0].targetLocation.has_value());
    EXPECT_TRUE(after->doc->seeAlso[0].targetLocation.has_value());
}

TEST_F(ScannerTestFixture, UsingDeclarationsBeginAtTheirDeclaration)
{
    auto const context = scanCode(R"CPP(
        namespace api { void read(int); }
        namespace client {
            /** @see read(int) */ void before();
            using api::read;
            /** @see read(int) */ void after();
        }
    )CPP");
    auto const before = std::ranges::find(context.functions, "::client::before", &Function::name);
    auto const after = std::ranges::find(context.functions, "::client::after", &Function::name);
    ASSERT_NE(before, context.functions.end());
    ASSERT_NE(after, context.functions.end());
    ASSERT_TRUE(before->doc.has_value());
    ASSERT_TRUE(after->doc.has_value());
    ASSERT_EQ(before->doc->seeAlso.size(), 1);
    ASSERT_EQ(after->doc->seeAlso.size(), 1);
    EXPECT_FALSE(before->doc->seeAlso[0].targetLocation.has_value());
    EXPECT_TRUE(after->doc->seeAlso[0].targetLocation.has_value());
}

TEST_F(ScannerTestFixture, ReportsAmbiguousImportedOverloads)
{
    auto const api = parse::extractContext(
        SourceText{"namespace left { void read(int); } namespace right { void read(int); }"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const client = parse::extractContext(
        SourceText{"namespace client { using left::read; using right::read; "
                   "/** @see read(int) */ void use(); }"},
        "client.hpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(api.has_value()) << api.error();
    ASSERT_TRUE(client.has_value()) << client.error();
    auto merged = ContextMerger::merge({*api, *client});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    auto const use = std::ranges::find(merged->functions, "::client::use", &Function::name);
    ASSERT_NE(use, merged->functions.end());
    ASSERT_TRUE(use->doc.has_value());
    ASSERT_EQ(use->doc->seeAlso.size(), 1);
    auto const& reference = use->doc->seeAlso.front();
    EXPECT_FALSE(reference.targetLocation.has_value());
    ASSERT_TRUE(reference.diagnostic.has_value());
    EXPECT_TRUE(reference.diagnostic->starts_with("Ambiguous"));
    EXPECT_EQ(reference.location.file, "client.hpp");
    EXPECT_EQ(reference.location.start.line, 1);
}

TEST_F(ScannerTestFixture, ReportsAmbiguityBetweenLocalAndImportedFunctions)
{
    auto const context = scanCode(R"CPP(
        namespace api { void read(int); }
        namespace client {
            using api::read;
            void read(double);
            /** @see read */ void use();
        }
    )CPP");
    auto const use = std::ranges::find(context.functions, "::client::use", &Function::name);
    ASSERT_NE(use, context.functions.end());
    ASSERT_TRUE(use->doc.has_value());
    ASSERT_EQ(use->doc->seeAlso.size(), 1);
    EXPECT_FALSE(use->doc->seeAlso[0].targetLocation.has_value());
    ASSERT_TRUE(use->doc->seeAlso[0].diagnostic.has_value());
    EXPECT_TRUE(use->doc->seeAlso[0].diagnostic->starts_with("Ambiguous"));
}

TEST_F(ScannerTestFixture, ResolvesReferencesThroughUsingDirectives)
{
    auto const context = scanCode(R"CPP(
        namespace api { struct Record {}; void read(int); }
        namespace client {
            /** @see read(int) */ void before();
            using namespace api;
            /** @see Record, read(int) */ void after();
        }
        void f() { using namespace api; }
    )CPP");
    ASSERT_EQ(context.scopeBindings.size(), 1);
    EXPECT_TRUE(context.scopeBindings[0].namespaceDirective);
    EXPECT_EQ(context.scopeBindings[0].scope, "::client");
    EXPECT_EQ(context.scopeBindings[0].target, "api");
    auto const before = std::ranges::find(context.functions, "::client::before", &Function::name);
    auto const after = std::ranges::find(context.functions, "::client::after", &Function::name);
    ASSERT_NE(before, context.functions.end());
    ASSERT_NE(after, context.functions.end());
    ASSERT_TRUE(before->doc.has_value());
    ASSERT_TRUE(after->doc.has_value());
    EXPECT_FALSE(before->doc->seeAlso[0].targetLocation.has_value());
    ASSERT_EQ(after->doc->seeAlso.size(), 2);
    for (auto const& reference : after->doc->seeAlso)
        EXPECT_TRUE(reference.targetLocation.has_value()) << reference.diagnostic.value_or("");
}

TEST_F(ScannerTestFixture, DirectNamesHideNamesFromUsingDirectives)
{
    auto const context = scanCode(R"CPP(
        namespace api { void read(int); }
        namespace client {
            using namespace api;
            void read(int);
            /** @see read(int) */ void use();
        }
    )CPP");
    auto const use = std::ranges::find(context.functions, "::client::use", &Function::name);
    ASSERT_NE(use, context.functions.end());
    ASSERT_TRUE(use->doc.has_value());
    ASSERT_TRUE(use->doc->seeAlso[0].targetLocation.has_value()) << use->doc->seeAlso[0].diagnostic.value_or("");
    EXPECT_EQ(use->doc->seeAlso[0].targetLocation->start.line, 5);
}

TEST_F(ScannerTestFixture, ReportsAmbiguousNamesFromUsingDirectives)
{
    auto const context = scanCode(R"CPP(
        namespace left { void read(int); }
        namespace right { void read(int); }
        namespace client {
            using namespace left;
            using namespace right;
            /** @see read(int) */ void use();
        }
    )CPP");
    auto const use = std::ranges::find(context.functions, "::client::use", &Function::name);
    ASSERT_NE(use, context.functions.end());
    ASSERT_TRUE(use->doc.has_value());
    EXPECT_FALSE(use->doc->seeAlso[0].targetLocation.has_value());
    ASSERT_TRUE(use->doc->seeAlso[0].diagnostic.has_value());
    EXPECT_TRUE(use->doc->seeAlso[0].diagnostic->starts_with("Ambiguous")) << *use->doc->seeAlso[0].diagnostic;
}

TEST_F(ScannerTestFixture, FollowsUsingDirectivesTransitively)
{
    auto const context = scanCode(R"CPP(
        namespace base { void read(); }
        namespace middle { using namespace base; }
        /** @see middle::read() */ void qualified();
        namespace client {
            using namespace middle;
            /** @see read() */ void unqualified();
        }
    )CPP");
    for (auto const* name : {"::qualified", "::client::unqualified"}) {
        auto const function = std::ranges::find(context.functions, name, &Function::name);
        ASSERT_NE(function, context.functions.end()) << name;
        ASSERT_TRUE(function->doc.has_value());
        ASSERT_TRUE(function->doc->seeAlso[0].targetLocation.has_value())
            << name
            << ": "
            << function->doc->seeAlso[0].diagnostic.value_or("");
        EXPECT_EQ(function->doc->seeAlso[0].targetLocation->start.line, 2);
    }
}

TEST_F(ScannerTestFixture, MergesDeclarationsWrittenThroughUsingDirectives)
{
    auto const header = parse::extractContext(
        SourceText{"namespace api { struct Widget {}; } void use(api::Widget);"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{"using namespace api; void use(Widget) {}"}, "api.cpp", DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        ASSERT_EQ(merged->functions.size(), 1);
        EXPECT_EQ(merged->functions[0].locations.size(), 2);
        EXPECT_EQ(merged->functions[0].identityKey, "::use(13, ::api::Widget)");
    }
}

TEST_F(ScannerTestFixture, CollectsEachUsingDeclarationInAList)
{
    auto const context = scanCode(R"CPP(
        namespace api { void first(); void second(); }
        namespace client {
            using api::first, api::second;
            /** @see first(), second() */ void use();
        }
    )CPP");
    ASSERT_EQ(context.scopeBindings.size(), 2);
    auto const use = std::ranges::find(context.functions, "::client::use", &Function::name);
    ASSERT_NE(use, context.functions.end());
    ASSERT_TRUE(use->doc.has_value());
    ASSERT_EQ(use->doc->seeAlso.size(), 2);
    for (auto const& reference : use->doc->seeAlso)
        EXPECT_TRUE(reference.targetLocation.has_value()) << reference.diagnostic.value_or("");
}

TEST_F(ScannerTestFixture, ResolvesImportedOperatorNames)
{
    auto context = scanCode(R"CPP(
        struct Base { int operator()(int); };
        struct Derived : Base { using Base::operator(); };
    )CPP");
    ASSERT_EQ(context.scopeBindings.size(), 1);
    EXPECT_EQ(context.scopeBindings[0].name, "operator()");
    auto const index = symbol_resolution::buildTargetIndex(context, true, {});
    auto const match = symbol_resolution::findNamed(
        index,
        symbol_resolution::SymbolSelector{"operator()"},
        ScopeName{"::Derived"},
        SourceFile{""},
        DocumentationTarget::Function,
        std::nullopt
    );
    EXPECT_EQ(match.resolution, symbol_resolution::Resolution::Found);
}

TEST_F(ScannerTestFixture, ResolvesImportedTypename)
{
    auto const context = scanCode(R"CPP(
        struct Base { using Key = int; };
        struct Derived : Base {
            using typename Base::Key;
            /** @see Key */ void use();
        };
    )CPP");
    ASSERT_EQ(context.scopeBindings.size(), 1);
    EXPECT_EQ(context.scopeBindings[0].name, "Key");
    auto const use = std::ranges::find(context.memberFunctions, "use", &MemberFunction::name);
    ASSERT_NE(use, context.memberFunctions.end());
    ASSERT_TRUE(use->doc.has_value());
    ASSERT_EQ(use->doc->seeAlso.size(), 1);
    EXPECT_TRUE(use->doc->seeAlso[0].targetLocation.has_value()) << use->doc->seeAlso[0].diagnostic.value_or("");
}

TEST_F(ScannerTestFixture, MergesDeclarationsWrittenThroughTypeAliases)
{
    auto const header = parse::extractContext(
        SourceText{"namespace api { using Number = int; /** @brief Reads. */ void read(Number); }"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation =
        parse::extractContext(SourceText{"void api::read(int) {}"}, "api.cpp", DocumentationResolution::Deferred);
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        ASSERT_EQ(merged->functions.size(), 1);
        auto const& read = merged->functions.front();
        EXPECT_EQ(read.locations.size(), 2);
        EXPECT_EQ(read.identityKey, "::api::read(3, int)");

        // The documented declaration provides the displayed spelling in either scan order.
        ASSERT_EQ(read.parameters.size(), 1);
        EXPECT_EQ(read.parameters[0].type, "Number");
    }
}

TEST_F(ScannerTestFixture, MergesDeclarationsThroughLayeredAliasTemplates)
{
    auto const header = parse::extractContext(
        SourceText{R"CPP(
            #include <optional>
            #include <vector>
            namespace api {
                template <typename T> using Opt = std::optional<T>;
                template <typename T> using MaybeList = Opt<std::vector<T>>;
                /** @brief Reads. */ void read(MaybeList<int> const& value);
                template <typename T> void put(MaybeList<T>);
                /** @see read(std::optional<std::vector<int>> const&), read(Opt<std::vector<int>> const&) */
                void use();
            }
        )CPP"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{R"CPP(
            void api::read(std::optional<std::vector<int>> const& value) {}
            template <typename U> void api::put(::std::optional<std::vector<U>>) {}
        )CPP"},
        "api.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        ASSERT_EQ(merged->functions.size(), 3);
        auto const read = std::ranges::find(merged->functions, "::api::read", &Function::name);
        ASSERT_NE(read, merged->functions.end());
        EXPECT_EQ(read->locations.size(), 2);
        EXPECT_TRUE(read->identityKey.ends_with("std::optional<std::vector<int>> const&)")) << read->identityKey;
        ASSERT_EQ(read->parameters.size(), 1);
        EXPECT_EQ(read->parameters[0].type, "MaybeList<int> const&");

        auto const put = std::ranges::find(merged->functions, "::api::put", &Function::name);
        ASSERT_NE(put, merged->functions.end());
        EXPECT_EQ(put->locations.size(), 2);
        EXPECT_TRUE(put->identityKey.ends_with("std::optional<std::vector<$1>>) -> 4, void")) << put->identityKey;

        auto const use = std::ranges::find(merged->functions, "::api::use", &Function::name);
        ASSERT_NE(use, merged->functions.end());
        ASSERT_TRUE(use->doc.has_value());
        ASSERT_EQ(use->doc->seeAlso.size(), 2);
        for (auto const& reference : use->doc->seeAlso)
            EXPECT_TRUE(reference.targetLocation.has_value()) << reference.diagnostic.value_or("");
    }
}

TEST_F(ScannerTestFixture, MergesDeclarationsWithEquivalentParameterSpellings)
{
    auto const header = parse::extractContext(
        SourceText{R"CPP(
            namespace api {
                struct Reader { using size_type = unsigned; void resize(size_type); };
                using Pointer = int*;
                template <class T> void each(T const&);
                void count(int);
                void point(Pointer const);
                void point(int const*);
            }
        )CPP"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{R"CPP(
            void api::Reader::resize(unsigned) {}
            template <class U> void api::each(const U&) {}
            void api::count(const int) {}
            void api::point(int*) {}
            void api::point(const int*) {}
        )CPP"},
        "api.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        ASSERT_EQ(merged->memberFunctions.size(), 1);
        EXPECT_EQ(merged->memberFunctions[0].locations.size(), 2);

        // `each`, `count`, and two `point` overloads: `int*` and `int const*` stay distinct.
        ASSERT_EQ(merged->functions.size(), 4);
        for (auto const& function : merged->functions)
            EXPECT_EQ(function.locations.size(), 2) << function.identityKey;
    }
}

TEST_F(ScannerTestFixture, MergesOutOfClassMembersOfClassTemplates)
{
    auto const header = parse::extractContext(
        SourceText{R"CPP(
            namespace api {
                template <class T> struct Box {
                    Box(T);
                    ~Box();
                    void put(T);
                    template <class V> void emplace(V, T);
                    struct Inner { void get(T); };
                    template <class V> struct Nested { void set(T, V); };
                    void fill(T const (&)[4]);
                    static int count;
                };
                template <class T> struct Box<T*> { void put(T*); };
                template <> struct Box<int> { void put(int); };
                template <class K, int N> struct Pair { void set(K const (&)[N]); };
                template <class T> requires (sizeof(T) > 1) struct Wide { void put(T); };
            }
        )CPP"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{R"CPP(
            namespace api {
                template <class U> Box<U>::Box(U) {}
                template <class U> Box<U>::~Box() {}
                /** @brief Stores a value. */
                template <class U> void Box<U>::put(U) {}
                template <class U> template <class W> void Box<U>::emplace(W, U) {}
                template <class U> void Box<U>::Inner::get(U) {}
                template <class U> template <class X> void Box<U>::Nested<X>::set(U, X) {}
                template <class U> void Box<U>::fill(U const (&)[4]) {}
                template <class U> int Box<U>::count = 0;
                template <class X> void Box<X*>::put(X*) {}
                void Box<int>::put(int) {}
                template <> void Box<char>::put(char) {}
                template <class Key, int M> void Pair<Key, M>::set(Key const (&)[M]) {}
                template <class U> requires (sizeof(U) > 1) void Wide<U>::put(U) {}
            }
        )CPP"},
        "api.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        auto const member = [&](std::string_view owner, std::string_view name) {
            return std::ranges::find_if(merged->memberFunctions, [&](MemberFunction const& function) {
                return function.className == owner && function.name == name;
            });
        };
        for (auto const& [owner, name] : std::vector<std::pair<std::string_view, std::string_view>>{
                 {"::api::Box", "Box"},
                 {"::api::Box", "~Box"},
                 {"::api::Box", "put"},
                 {"::api::Box", "emplace"},
                 {"::api::Box::Inner", "get"},
                 {"::api::Box::Nested", "set"},
                 {"::api::Box", "fill"},
                 {"::api::Box<T*>", "put"},
                 {"::api::Box<int>", "put"},
                 {"::api::Pair", "set"},
                 {"::api::Wide", "put"},
             }) {
            auto const found = member(owner, name);
            ASSERT_NE(found, merged->memberFunctions.end()) << owner << "::" << name;
            EXPECT_EQ(found->locations.size(), 2) << owner << "::" << name << " " << found->identityKey;
        }

        EXPECT_EQ(merged->memberFunctions.size(), 11);
        ASSERT_EQ(merged->functions.size(), 1);
        EXPECT_EQ(merged->functions[0].name, "::api::Box<char>::put");
        EXPECT_EQ(merged->functions[0].qualifiers.templateKind, "explicit-specialization");

        auto const put = member("::api::Box", "put");
        EXPECT_TRUE(put->isConstructor == false);
        EXPECT_TRUE(member("::api::Box", "Box")->isConstructor);
        EXPECT_TRUE(member("::api::Box", "~Box")->isDestructor);
        ASSERT_TRUE(put->doc.has_value());
        EXPECT_EQ(put->doc->brief, "Stores a value.");

        // The class's header is not the member's own, so `put` is not a member template.
        EXPECT_FALSE(put->qualifiers.isTemplate);
        EXPECT_TRUE(put->templateParams.empty());

        // The in-class declaration provides the displayed spelling, with the class's parameter names.
        auto const emplace = member("::api::Box", "emplace");
        ASSERT_EQ(emplace->parameters.size(), 2);
        EXPECT_EQ(emplace->parameters[1].type, "T");
        ASSERT_EQ(emplace->templateParams.size(), 1);
        EXPECT_EQ(emplace->templateParams[0].name, "V");
        EXPECT_TRUE(emplace->ownerTemplateParams.empty());

        auto const count = std::ranges::find(merged->variables, "::api::Box::count", &Variable::name);
        ASSERT_NE(count, merged->variables.end());
        EXPECT_EQ(count->locations.size(), 2);
        EXPECT_EQ(count->className, "::api::Box");
    }
}

TEST_F(ScannerTestFixture, MergesMembersWrittenWithDependentAndInjectedNames)
{
    auto const header = parse::extractContext(
        SourceText{R"CPP(
            namespace api {
                struct Vec { using value_type = int; };
                template <class C> using Elem = typename C::value_type;
                void sum(Elem<Vec>);
                template <class T> struct Box {
                    using value_type = typename T::value_type;
                    void put(value_type);
                    void copy(Box const&);
                    void same(value_type);
                    struct Inner { void back(Box*); };
                };
                template <> struct Box<int> { void copy(Box const&); };
            }
        )CPP"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{R"CPP(
            namespace api {
                void sum(int) {}
                template <class U> void Box<U>::put(typename U::value_type) {}
                template <class U> void Box<U>::copy(Box<U> const&) {}
                template <class U> void Box<U>::same(typename Box<U>::value_type) {}
                template <class U> void Box<U>::Inner::back(Box<U>*) {}
                void Box<int>::copy(Box<int> const&) {}
            }
        )CPP"},
        "api.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        ASSERT_EQ(merged->functions.size(), 1);
        EXPECT_EQ(merged->functions[0].locations.size(), 2) << merged->functions[0].identityKey;
        ASSERT_EQ(merged->memberFunctions.size(), 5);
        for (auto const& member : merged->memberFunctions)
            EXPECT_EQ(member.locations.size(), 2) << member.identityKey;
    }
}

TEST_F(ScannerTestFixture, LinksExplicitSpecializationsToTheirTemplates)
{
    auto const header = parse::extractContext(
        SourceText{R"CPP(
            namespace api {
                struct Vec { using value_type = int; };
                template <class T> struct Box {
                    void put(T);
                    void fill(typename T::value_type);
                    template <class V> void emplace(V);
                };
                template <class T> void f(T);
                template <class T> T max(T, T);
                template <class T> void pick(T);
                template <class T> void pick(T*);
                template <class T> bool operator<(Box<T> const&, Box<T> const&);
            }
        )CPP"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{R"CPP(
            namespace api {
                template <> void Box<char>::put(char) {}
                template <> void Box<Vec>::fill(int) {}
                template <> template <> void Box<int>::emplace<long>(long) {}
                template <> void f<int>(int) {}
                template <> void f(double) {}
                template <> char const* max(char const*, char const*) { return nullptr; }
                template <> void pick(int*) {}
                template <> void f(int, int) {}
                template <> bool operator<(Box<int> const&, Box<int> const&) { return false; }
            }
        )CPP"},
        "api.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        auto const member = [&](std::string_view name) {
            auto const found = std::ranges::find_if(merged->memberFunctions, [&](MemberFunction const& function) {
                return function.className == "::api::Box" && function.name == name;
            });
            EXPECT_NE(found, merged->memberFunctions.end()) << name;

            return found == merged->memberFunctions.end() ? std::string{} : found->identityKey;
        };
        auto const primary = [&](std::string_view name, std::size_t parameters) {
            auto const found = std::ranges::find_if(merged->functions, [&](Function const& function) {
                return function.name == name
                    && function.qualifiers.templateKind == "primary"
                    && function.parameters.size() == parameters
                    && (name != "::api::pick" || function.parameters[0].type == "T");
            });
            EXPECT_NE(found, merged->functions.end()) << name;

            return found == merged->functions.end() ? std::string{} : found->identityKey;
        };
        auto const linked = [&](std::string_view name, std::string_view parameter) {
            auto const found = std::ranges::find_if(merged->functions, [&](Function const& function) {
                return function.name == name
                    && function.qualifiers.templateKind == "explicit-specialization"
                    && !function.parameters.empty()
                    && function.parameters[0].type == parameter;
            });
            EXPECT_NE(found, merged->functions.end()) << name << "(" << parameter << ")";

            return found == merged->functions.end() ? std::string{"missing"} : found->specializationOf;
        };
        EXPECT_EQ(linked("::api::Box<char>::put", "char"), member("put"));
        EXPECT_EQ(linked("::api::Box<Vec>::fill", "int"), member("fill"));
        EXPECT_EQ(linked("::api::Box<int>::emplace<long>", "long"), member("emplace"));
        EXPECT_EQ(linked("::api::f<int>", "int"), primary("::api::f", 1));
        EXPECT_EQ(linked("::api::f", "double"), primary("::api::f", 1));
        EXPECT_EQ(linked("::api::max", "char const*"), primary("::api::max", 2));
        EXPECT_EQ(linked("::api::operator<", "Box<int> const&"), primary("::api::operator<", 2));

        // `pick(T)` and `pick(T*)` both accept `int*`; choosing one needs partial ordering, so nothing is linked.
        EXPECT_EQ(linked("::api::pick", "int*"), "");

        // No template `f` takes two parameters.
        EXPECT_EQ(linked("::api::f", "int"), "");
    }
}

TEST_F(ScannerTestFixture, MergesExternTemplateDeclarationsWithTheirInstantiations)
{
    auto const header = parse::extractContext(
        SourceText{R"CPP(
            namespace api {
                template <class T> struct Box { void put(T); };
                template <class T> void f(T);
                extern template struct Box<int>;
                extern template void f<int>(int);
                extern template void Box<char>::put(char);
                extern template struct Box<long>;
            }
        )CPP"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{R"CPP(
            namespace api {
                template struct Box<int>;
                template void f<int>(int);
                template void Box<char>::put(char);
            }
        )CPP"},
        "api.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    auto const kind = [](Context const& context, std::string_view name) {
        auto const found = std::ranges::find(context.structs, name, &Struct::name);
        return found == context.structs.end() ? std::string{"missing"} : found->record.templateKind;
    };
    EXPECT_EQ(kind(*header, "::api::Box<int>"), "explicit-instantiation-declaration");
    EXPECT_EQ(kind(*implementation, "::api::Box<int>"), "explicit-instantiation");
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();

        // A definition outranks an `extern template` declaration of the same instantiation.
        EXPECT_EQ(kind(*merged, "::api::Box<int>"), "explicit-instantiation");
        EXPECT_EQ(kind(*merged, "::api::Box<long>"), "explicit-instantiation-declaration");
        auto const put = std::ranges::find(merged->memberFunctions, "put", &MemberFunction::name);
        auto const f = std::ranges::find_if(merged->functions, [](Function const& function) {
            return function.name == "::api::f" && function.qualifiers.templateKind == "primary";
        });
        ASSERT_NE(put, merged->memberFunctions.end());
        ASSERT_NE(f, merged->functions.end());
        for (auto const& [name, primary] :
             {std::pair{"::api::f<int>", f->identityKey}, std::pair{"::api::Box<char>::put", put->identityKey}}) {
            auto const instantiation = std::ranges::find(merged->functions, name, &Function::name);
            ASSERT_NE(instantiation, merged->functions.end()) << name;
            EXPECT_EQ(instantiation->locations.size(), 2) << name;
            EXPECT_EQ(instantiation->qualifiers.templateKind, "explicit-instantiation") << name;
            EXPECT_EQ(instantiation->specializationOf, primary) << name;
        }
    }
}

TEST_F(ScannerTestFixture, AssignsStaticMembersOfSpecializationsWithQualifiedArguments)
{
    auto const header = parse::extractContext(
        SourceText{"namespace api { template <class T> struct Box; "
                   "template <> struct Box<std::string> { static int count; }; }"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{"namespace api { int Box<std::string>::count = 0; }"}, "api.cpp", DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        auto const count = std::ranges::find(merged->variables, "::api::Box<std::string>::count", &Variable::name);
        ASSERT_NE(count, merged->variables.end());
        EXPECT_EQ(count->locations.size(), 2);
        EXPECT_EQ(count->className, "::api::Box<std::string>");
    }
}

TEST_F(ScannerTestFixture, ResolvesReferencesToMembersOfClassTemplates)
{
    auto const context = scanCode(R"CPP(
        namespace api {
            template <class T> struct Box {
                void put(T);
                void put(T, int);
                /** @see put(T), Box::put(T, int), Box<T>::put(T) */ void use();
            };
            /** @see Box::put(T), Box<T>::put(T, int) */ void outside();
        }
    )CPP");
    auto const check = [](std::optional<Document> const& doc, std::size_t count) {
        ASSERT_TRUE(doc.has_value());
        ASSERT_EQ(doc->seeAlso.size(), count);
        for (auto const& reference : doc->seeAlso)
            EXPECT_TRUE(reference.targetLocation.has_value()) << reference.diagnostic.value_or("");
    };
    auto const use = std::ranges::find(context.memberFunctions, "use", &MemberFunction::name);
    ASSERT_NE(use, context.memberFunctions.end());
    check(use->doc, 3);
    auto const outside = std::ranges::find(context.functions, "::api::outside", &Function::name);
    ASSERT_NE(outside, context.functions.end());
    check(outside->doc, 2);
}

TEST_F(ScannerTestFixture, ResolvesTemplateOwnerReferencesToTheMatchingSpecialization)
{
    auto const context = scanCode(R"CPP(
        namespace api {
            template <class T> struct Box { void put(T); };
            template <class T> struct Box<T*> { void put(T*); };
            /** @see Box<U*>::put(U*), Box<long>::put, Box<std::string>::put */ void use();
        }
    )CPP");
    auto const use = std::ranges::find(context.functions, "::api::use", &Function::name);
    ASSERT_NE(use, context.functions.end());
    ASSERT_TRUE(use->doc.has_value());
    ASSERT_EQ(use->doc->seeAlso.size(), 3);
    for (auto const& reference : use->doc->seeAlso)
        ASSERT_TRUE(reference.targetLocation.has_value()) << reference.diagnostic.value_or("");

    ASSERT_TRUE(use->doc->seeAlso[0].targetLocation.has_value());
    EXPECT_EQ(use->doc->seeAlso[0].targetLocation->start.line, 4);
    ASSERT_TRUE(use->doc->seeAlso[1].targetLocation.has_value());
    EXPECT_EQ(use->doc->seeAlso[1].targetLocation->start.line, 3);
    ASSERT_TRUE(use->doc->seeAlso[2].targetLocation.has_value());
    EXPECT_EQ(use->doc->seeAlso[2].targetLocation->start.line, 3);
}

TEST_F(ScannerTestFixture, KeepsDeclarationsApartWhenTheirAliasIsAmbiguous)
{
    auto const header =
        parse::extractContext(SourceText{"void use(Handle);"}, "api.hpp", DocumentationResolution::Deferred);
    auto const first =
        parse::extractContext(SourceText{"using Handle = int;"}, "first.cpp", DocumentationResolution::Deferred);
    auto const second =
        parse::extractContext(SourceText{"using Handle = long;"}, "second.cpp", DocumentationResolution::Deferred);
    auto const implementation =
        parse::extractContext(SourceText{"void use(int) {}"}, "use.cpp", DocumentationResolution::Deferred);
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(first.has_value()) << first.error();
    ASSERT_TRUE(second.has_value()) << second.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    auto const merged = ContextMerger::merge({*header, *first, *second, *implementation});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    EXPECT_EQ(merged->functions.size(), 2);
}

TEST_F(ScannerTestFixture, OverridesMatchPureVirtualsThroughAliases)
{
    auto const context = scanCode(R"CPP(
        struct Base { using Size = int; virtual void resize(Size) = 0; };
        struct Derived : Base { void resize(int) override; };
    )CPP");
    auto const derived = std::ranges::find(context.structs, "::Derived", &Struct::name);
    auto const base = std::ranges::find(context.structs, "::Base", &Struct::name);
    ASSERT_NE(derived, context.structs.end());
    ASSERT_NE(base, context.structs.end());
    EXPECT_TRUE(base->record.isAbstract);
    EXPECT_FALSE(derived->record.isAbstract);
}

TEST_F(ScannerTestFixture, SourceOnlyScanDoesNotInventMacroGeneratedDeclarations)
{
    auto const context = scanCode(R"CPP(
        #define DECLARE(name) void name();
        DECLARE(generated)
    )CPP");
    ASSERT_EQ(context.macros.size(), 1);
    EXPECT_TRUE(context.functions.empty());
}

TEST_F(ScannerTestFixture, MergesQualifiedDefinitionWrittenThroughNamespaceAlias)
{
    auto const header = parse::extractContext(
        SourceText{"namespace api { struct Reader { int read(); }; "
                   "/** @see Reader::read() */ void use(); }"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{"namespace short_api = api; int short_api::Reader::read() { return 1; }"},
        "api.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    ASSERT_EQ(implementation->functions.size(), 1);
    EXPECT_EQ(implementation->functions[0].name, "::short_api::Reader::read");
    EXPECT_EQ(implementation->functions[0].qualifiedOwner, "::short_api::Reader");
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        ASSERT_EQ(merged->memberFunctions.size(), 1);
        EXPECT_EQ(merged->memberFunctions[0].className, "::api::Reader");
        EXPECT_EQ(merged->memberFunctions[0].locations.size(), 2);
        ASSERT_EQ(merged->memberFunctions[0].writtenNames.size(), 2);
        auto const& member = merged->memberFunctions[0];
        for (auto const& [location, writtenName] : std::views::zip(member.locations, member.writtenNames)) {
            if (location.file == "api.hpp") {
                EXPECT_EQ(writtenName, "::api::Reader::read");
            } else {
                EXPECT_EQ(location.file, "api.cpp");
                EXPECT_EQ(writtenName, "::short_api::Reader::read");
            }
        }

        auto const use = std::ranges::find(merged->functions, "::api::use", &Function::name);
        ASSERT_NE(use, merged->functions.end());
        ASSERT_TRUE(use->doc.has_value());
        ASSERT_EQ(use->doc->seeAlso.size(), 1);
        ASSERT_TRUE(use->doc->seeAlso[0].targetLocation.has_value()) << use->doc->seeAlso[0].diagnostic.value_or("");
        EXPECT_EQ(use->doc->seeAlso[0].targetLocation->file, "api.cpp");
    }
}

TEST_F(ScannerTestFixture, MergesDefinitionThroughNamespaceAliasChain)
{
    auto const header = parse::extractContext(
        SourceText{"namespace api { struct Reader { int read(); }; }"}, "api.hpp", DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{"namespace one = api; namespace two = one; int two::Reader::read() { return 1; }"},
        "api.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    auto const merged = ContextMerger::merge({*implementation, *header});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->memberFunctions.size(), 1);
    EXPECT_EQ(merged->memberFunctions[0].className, "::api::Reader");
    EXPECT_EQ(merged->memberFunctions[0].locations.size(), 2);
}

TEST_F(ScannerTestFixture, PrefersTheDefinitionFilesNamespaceAlias)
{
    auto const declarations = parse::extractContext(
        SourceText{"namespace api { struct Reader { int read(); }; } "
                   "namespace other { struct Reader { int read(); }; }"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const first =
        parse::extractContext(SourceText{"namespace short_api = api;"}, "one.hpp", DocumentationResolution::Deferred);
    auto const second = parse::extractContext(
        SourceText{"namespace short_api = other; int short_api::Reader::read() { return 1; }"},
        "two.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(declarations.has_value()) << declarations.error();
    ASSERT_TRUE(first.has_value()) << first.error();
    ASSERT_TRUE(second.has_value()) << second.error();
    for (auto const& inputs : {
             std::vector<Context>{*declarations, *first, *second},
             std::vector<Context>{*second, *first, *declarations},
         }) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        EXPECT_TRUE(merged->functions.empty());
        ASSERT_EQ(merged->memberFunctions.size(), 2);
        auto const other = std::ranges::find(merged->memberFunctions, "::other::Reader", &MemberFunction::className);
        ASSERT_NE(other, merged->memberFunctions.end());
        EXPECT_EQ(other->locations.size(), 2);
        EXPECT_TRUE(std::ranges::contains(other->writtenNames, "::short_api::Reader::read"));
    }
}

TEST_F(ScannerTestFixture, KeepsDefinitionUnmergedWhenOtherFilesDisagreeOnItsAlias)
{
    auto const declarations = parse::extractContext(
        SourceText{"namespace api { struct Reader { int read(); }; } "
                   "namespace other { struct Reader { int read(); }; }"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const first =
        parse::extractContext(SourceText{"namespace short_api = api;"}, "one.hpp", DocumentationResolution::Deferred);
    auto const second =
        parse::extractContext(SourceText{"namespace short_api = other;"}, "two.hpp", DocumentationResolution::Deferred);
    auto const definition = parse::extractContext(
        SourceText{"int short_api::Reader::read() { return 1; }"}, "reader.cpp", DocumentationResolution::Deferred
    );
    ASSERT_TRUE(declarations.has_value()) << declarations.error();
    ASSERT_TRUE(first.has_value()) << first.error();
    ASSERT_TRUE(second.has_value()) << second.error();
    ASSERT_TRUE(definition.has_value()) << definition.error();
    auto const merged = ContextMerger::merge({*declarations, *first, *second, *definition});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    EXPECT_EQ(merged->memberFunctions.size(), 2);
    ASSERT_EQ(merged->functions.size(), 1);
    EXPECT_EQ(merged->functions[0].name, "::short_api::Reader::read");
}

TEST_F(ScannerTestFixture, ResolvesNamespaceAliasTargetInTheInnermostEnclosingScope)
{
    auto const declarations = parse::extractContext(
        SourceText{"namespace api { struct Reader { int read(); }; } "
                   "namespace outer { namespace api { struct Reader { int read(); }; } }"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const definition = parse::extractContext(
        SourceText{"namespace outer::inner { namespace short_api = api; int short_api::Reader::read() { return 1; } }"},
        "api.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(declarations.has_value()) << declarations.error();
    ASSERT_TRUE(definition.has_value()) << definition.error();
    auto const merged = ContextMerger::merge({*declarations, *definition});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    EXPECT_TRUE(merged->functions.empty());
    auto const outer = std::ranges::find(merged->memberFunctions, "::outer::api::Reader", &MemberFunction::className);
    ASSERT_NE(outer, merged->memberFunctions.end());
    EXPECT_EQ(outer->locations.size(), 2);
    auto const global = std::ranges::find(merged->memberFunctions, "::api::Reader", &MemberFunction::className);
    ASSERT_NE(global, merged->memberFunctions.end());
    EXPECT_EQ(global->locations.size(), 1);
}

TEST_F(ScannerTestFixture, DistributesMemberGroupDocsToDefinitionsWrittenThroughNamespaceAlias)
{
    auto const header = parse::extractContext(
        SourceText{"namespace api { struct Reader { int read(); int write(); }; }"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const implementation = parse::extractContext(
        SourceText{"namespace short_api = api;\n"
                   "/** @brief Group. */\n/** @{ */\n"
                   "int short_api::Reader::read() { return 1; }\n"
                   "int short_api::Reader::write() { return 1; }\n"
                   "/** @} */\n"},
        "api.cpp",
        DocumentationResolution::Deferred
    );
    ASSERT_TRUE(header.has_value()) << header.error();
    ASSERT_TRUE(implementation.has_value()) << implementation.error();
    ASSERT_TRUE(implementation->functions[0].memberGroupLocation.has_value());
    for (auto const& inputs : {
             std::vector<Context>{*header, *implementation},
             std::vector<Context>{*implementation, *header},
         }) {
        auto const merged = ContextMerger::merge(inputs, DistributeGroupDocs{true});
        ASSERT_TRUE(merged.has_value()) << merged.error();
        ASSERT_EQ(merged->memberFunctions.size(), 2);
        for (auto const& member : merged->memberFunctions) {
            EXPECT_EQ(member.className, "::api::Reader");
            ASSERT_TRUE(member.doc.has_value()) << member.name;
            EXPECT_EQ(member.doc->brief, "Group.");
        }
    }
}

TEST_F(ScannerTestFixture, InheritingConstructorsDoNotShadowTheBaseRecord)
{
    auto const context = scanCode(R"CPP(
        struct Base { Base(int); };
        template <typename T> struct Box { Box(T); };
        struct Derived : Base {
            using Base::Base;
            /** @see Base */ void use();
        };
        template <typename T> struct Boxed : Box<T> {
            using Box<T>::Box;
            /** @see Box */ void use();
        };
    )CPP");
    EXPECT_TRUE(context.scopeBindings.empty());
    for (auto const* owner : {"::Derived", "::Boxed"}) {
        auto const use = std::ranges::find_if(context.memberFunctions, [&](MemberFunction const& member) {
            return member.className == owner && member.name == "use";
        });
        ASSERT_NE(use, context.memberFunctions.end()) << owner;
        ASSERT_TRUE(use->doc.has_value());
        ASSERT_EQ(use->doc->seeAlso.size(), 1);
        EXPECT_TRUE(use->doc->seeAlso[0].targetLocation.has_value()) << use->doc->seeAlso[0].diagnostic.value_or("");
    }
}

TEST_F(ScannerTestFixture, BlockScopeBindingsDoNotLeakIntoTheEnclosingNamespace)
{
    auto const context = scanCode(R"CPP(
        namespace other { void swap(int); }
        namespace api {
            void swap(double);
            void f() { using other::swap; namespace o = other; }
            auto g = [] { using other::swap; };
            /** @see swap, o::swap */ void use();
        }
    )CPP");
    EXPECT_TRUE(context.scopeBindings.empty());
    auto const use = std::ranges::find(context.functions, "::api::use", &Function::name);
    ASSERT_NE(use, context.functions.end());
    ASSERT_TRUE(use->doc.has_value());
    ASSERT_EQ(use->doc->seeAlso.size(), 2);
    ASSERT_TRUE(use->doc->seeAlso[0].targetLocation.has_value()) << use->doc->seeAlso[0].diagnostic.value_or("");
    EXPECT_EQ(use->doc->seeAlso[0].targetLocation->start.line, 4);
    EXPECT_FALSE(use->doc->seeAlso[1].targetLocation.has_value());
}

TEST_F(ScannerTestFixture, PrefersBindingsFromTheReferencingFile)
{
    auto const api = parse::extractContext(
        SourceText{"namespace x::detail { void read(); } namespace y::detail { void read(); }"},
        "api.hpp",
        DocumentationResolution::Deferred
    );
    auto const first = parse::extractContext(
        SourceText{"namespace detail = x::detail;\n/** @see detail::read() */ void first();"},
        "first.cpp",
        DocumentationResolution::Deferred
    );
    auto const second = parse::extractContext(
        SourceText{"namespace detail = y::detail;\n/** @see detail::read() */ void second();"},
        "second.cpp",
        DocumentationResolution::Deferred
    );
    auto const header = parse::extractContext(
        SourceText{"/** @see detail::read() */ void third();"}, "third.hpp", DocumentationResolution::Deferred
    );
    ASSERT_TRUE(api.has_value()) << api.error();
    ASSERT_TRUE(first.has_value()) << first.error();
    ASSERT_TRUE(second.has_value()) << second.error();
    ASSERT_TRUE(header.has_value()) << header.error();
    auto const merged = ContextMerger::merge({*api, *first, *second, *header});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    auto const reference = [&](std::string_view name) {
        auto const function = std::ranges::find(merged->functions, name, &Function::name);
        EXPECT_NE(function, merged->functions.end()) << name;
        EXPECT_TRUE(function->doc.has_value()) << name;
        EXPECT_EQ(function->doc->seeAlso.size(), 1) << name;

        return function->doc->seeAlso.front();
    };
    auto const x = std::ranges::find(merged->functions, "::x::detail::read", &Function::name);
    auto const y = std::ranges::find(merged->functions, "::y::detail::read", &Function::name);
    ASSERT_NE(x, merged->functions.end());
    ASSERT_NE(y, merged->functions.end());

    auto const fromFirst = reference("::first");
    ASSERT_TRUE(fromFirst.targetLocation.has_value()) << fromFirst.diagnostic.value_or("");
    EXPECT_EQ(fromFirst.targetLocation->file, "api.hpp");
    EXPECT_EQ(fromFirst.targetLocation->start.byte, x->locations.front().start.byte);

    auto const fromSecond = reference("::second");
    ASSERT_TRUE(fromSecond.targetLocation.has_value()) << fromSecond.diagnostic.value_or("");
    EXPECT_EQ(fromSecond.targetLocation->file, "api.hpp");
    EXPECT_EQ(fromSecond.targetLocation->start.byte, y->locations.front().start.byte);

    auto const fromHeader = reference("::third");
    EXPECT_FALSE(fromHeader.targetLocation.has_value());
    ASSERT_TRUE(fromHeader.diagnostic.has_value());
    EXPECT_TRUE(fromHeader.diagnostic->starts_with("Ambiguous")) << *fromHeader.diagnostic;
}

TEST_F(ScannerTestFixture, InlineNamespaceLookupSeesBindingsDeclaredInside)
{
    auto const context = scanCode(R"CPP(
        namespace other { void read(int); }
        namespace api { inline namespace v1 { using other::read; } }
        /** @see api::read(int) */ void use();
    )CPP");
    auto const use = std::ranges::find(context.functions, "::use", &Function::name);
    ASSERT_NE(use, context.functions.end());
    ASSERT_TRUE(use->doc.has_value());
    ASSERT_EQ(use->doc->seeAlso.size(), 1);
    EXPECT_TRUE(use->doc->seeAlso[0].targetLocation.has_value()) << use->doc->seeAlso[0].diagnostic.value_or("");
}

TEST_F(ScannerTestFixture, ResolvesMembersOfInlineNamespacesThroughEnclosingNamespace)
{
    auto const context = scanCode(R"CPP(
        namespace api {
            inline namespace v1 { struct Widget {}; void read(int); }
            /** @see Widget, read(int) */ void use();
        }
        /** @see api::Widget, api::read(int) */ void outside();
    )CPP");
    ASSERT_EQ(context.scopeBindings.size(), 1);
    for (auto const& name : {"::api::use", "::outside"}) {
        auto const function = std::ranges::find(context.functions, name, &Function::name);
        ASSERT_NE(function, context.functions.end());
        ASSERT_TRUE(function->doc.has_value());
        ASSERT_EQ(function->doc->seeAlso.size(), 2);
        for (auto const& reference : function->doc->seeAlso)
            EXPECT_TRUE(reference.targetLocation.has_value()) << reference.diagnostic.value_or("");
    }
}

TEST_F(ScannerTestFixture, DoesNotGuessThroughInlineNamespaceWhenOwnerExists)
{
    auto const context = scanCode(R"CPP(
        namespace api {
            namespace nested {}
            inline namespace v1 { namespace nested { struct Hidden {}; } }
            /** @see nested::Hidden */ void use();
        }
    )CPP");
    auto const use = std::ranges::find(context.functions, "::api::use", &Function::name);
    ASSERT_NE(use, context.functions.end());
    ASSERT_TRUE(use->doc.has_value());
    ASSERT_EQ(use->doc->seeAlso.size(), 1);
    EXPECT_FALSE(use->doc->seeAlso[0].targetLocation.has_value());
    ASSERT_TRUE(use->doc->seeAlso[0].diagnostic.has_value());
    EXPECT_TRUE(use->doc->seeAlso[0].diagnostic->starts_with("Documentation reference not found"))
        << *use->doc->seeAlso[0].diagnostic;
}

TEST_F(ScannerTestFixture, BareRecordReferenceSelectsTheTypeFromItsOwnScope)
{
    auto const context = scanCode(R"CPP(namespace api {
/** @see Issue, Issue(), Issue(int), Issue::Issue(int) */
struct Issue {
    Issue(int);
    Issue();
    /** @see Issue */
    void explain();
};
})CPP");
    ASSERT_EQ(context.structs.size(), 1);
    auto const& doc = context.structs.front().doc;
    ASSERT_TRUE(doc.has_value());
    ASSERT_EQ(doc->seeAlso.size(), 4);
    for (auto const& [index, line] : {std::pair{0uz, 3uz}, {1uz, 5uz}, {2uz, 4uz}, {3uz, 4uz}}) {
        auto const& reference = doc->seeAlso[index];
        ASSERT_TRUE(reference.targetLocation.has_value()) << reference.diagnostic.value_or("");
        EXPECT_EQ(reference.targetLocation->start.line, line);
    }

    ASSERT_EQ(context.memberFunctions.size(), 3);
    auto const& memberDoc = context.memberFunctions.back().doc;
    ASSERT_TRUE(memberDoc.has_value());
    ASSERT_EQ(memberDoc->seeAlso.size(), 1);
    ASSERT_TRUE(memberDoc->seeAlso[0].targetLocation.has_value());
    EXPECT_EQ(memberDoc->seeAlso[0].targetLocation->start.line, 3);
}

TEST_F(ScannerTestFixture, LinksInlineReferencesAndSeeAlsoToScopedDeclarations)
{
    std::string const source = R"CPP(
namespace api {
    /**
     * @brief @ref Box "the box" with \ref read(int).
     *
     * \link read(double) the floating overload \endlink.
     * Literal `@ref Missing` is an example, and @ref Missing is a diagnostic.
     * @see Box, Mode::ready, read
     */
    void use();
}
)CPP";
    auto const docs = scanCode(source);
    auto const declarations = scanCode(R"CPP(
namespace api {
    struct Box {};
    enum class Mode { ready };
    void read(int);
    void read(double);
}
)CPP");
    auto const merged = ContextMerger::merge({docs, declarations});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_TRUE(merged->functions[0].doc.has_value());
    auto const& doc = *merged->functions[0].doc;
    ASSERT_EQ(doc.briefReferences.size(), 2);
    auto const& box = doc.briefReferences[0];
    EXPECT_EQ(box.target, "Box");
    EXPECT_EQ(box.label, "the box");
    ASSERT_TRUE(box.targetLocation.has_value());
    EXPECT_EQ(box.targetLocation->start.byte, merged->structs[0].locations[0].start.byte);
    EXPECT_EQ(
        source.substr(box.location.start.byte, box.location.end.byte - box.location.start.byte), "@ref Box \"the box\""
    );
    ASSERT_TRUE(doc.briefReferences[1].targetLocation.has_value());
    EXPECT_EQ(doc.briefReferences[1].targetLocation->start.byte, merged->functions[1].locations[0].start.byte);

    ASSERT_EQ(doc.descriptionReferences.size(), 2);
    auto const& floating = doc.descriptionReferences[0];
    EXPECT_EQ(floating.label, "the floating overload");
    ASSERT_TRUE(floating.targetLocation.has_value());
    EXPECT_EQ(floating.targetLocation->start.byte, merged->functions[2].locations[0].start.byte);
    auto const& missing = doc.descriptionReferences[1];
    ASSERT_TRUE(missing.diagnostic.has_value());
    EXPECT_GT(missing.location.start.byte, source.find("is an example"));

    ASSERT_EQ(doc.seeAlso.size(), 3);
    ASSERT_TRUE(doc.seeAlso[1].targetLocation.has_value());
    EXPECT_EQ(doc.seeAlso[1].targetLocation->start.byte, merged->enums[0].enumerators[0].locations[0].start.byte);
    auto const& seeLocation = doc.seeAlso[1].location;
    EXPECT_EQ(source.substr(seeLocation.start.byte, seeLocation.end.byte - seeLocation.start.byte), "Mode::ready");
    EXPECT_FALSE(doc.seeAlso[2].targetLocation.has_value());
    ASSERT_TRUE(doc.seeAlso[2].diagnostic.has_value());
    EXPECT_TRUE(doc.seeAlso[2].diagnostic->starts_with("Ambiguous"));
}

TEST_F(ScannerTestFixture, ResolvesDetachedDocsAndReportsAmbiguousOverloadSelectors)
{
    auto const docs = scanCode(R"CPP(
/** @class api::Record
 * @brief A record.
 */
/** @var int api::count
 * @brief A count.
 */
/** @enum api::Mode
 * @brief A mode.
 */
/** @def API_VERSION
 * @brief The version.
 */
/** @fn api::read(int value)
 * @brief Reads an integer.
 */
/** @fn int api::Record::value() const &
 * @brief Reads a const lvalue.
 */
/** @fn api::read
 * @brief Ambiguous overload.
 */
/** @fn invalid(
 * @brief Invalid selector.
 */
void unrelated();
)CPP");
    auto const declarations = scanCode(R"CPP(
#define API_VERSION 2
namespace api {
    struct Record { int value() const &; int value() &&; };
    int count;
    enum Mode { on };
    void read(int);
    void read(double);
}
)CPP");
    auto const merged = ContextMerger::merge({docs, declarations});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->structs.size(), 1);
    ASSERT_TRUE(merged->structs[0].doc.has_value());
    ASSERT_TRUE(merged->variables[0].doc.has_value());
    ASSERT_TRUE(merged->enums[0].doc.has_value());
    ASSERT_TRUE(merged->macros[0].doc.has_value());
    EXPECT_EQ(merged->structs[0].doc->brief, "A record.");
    EXPECT_EQ(merged->variables[0].doc->brief, "A count.");
    EXPECT_EQ(merged->enums[0].doc->brief, "A mode.");
    EXPECT_EQ(merged->macros[0].doc->brief, "The version.");

    ASSERT_EQ(merged->functions.size(), 3);
    EXPECT_FALSE(merged->functions[0].doc.has_value());
    ASSERT_TRUE(merged->functions[1].doc.has_value());
    EXPECT_EQ(merged->functions[1].doc->brief, "Reads an integer.");
    EXPECT_FALSE(merged->functions[2].doc.has_value());
    ASSERT_TRUE(merged->memberFunctions[0].doc.has_value());
    EXPECT_EQ(merged->memberFunctions[0].doc->brief, "Reads a const lvalue.");
    EXPECT_FALSE(merged->memberFunctions[1].doc.has_value());
    EXPECT_TRUE(merged->comments[4].is_assigned);
    EXPECT_FALSE(merged->comments[6].is_assigned);
    ASSERT_TRUE(merged->comments[6].attachmentDiagnostic.has_value());
    EXPECT_TRUE(merged->comments[6].attachmentDiagnostic->starts_with("Ambiguous"));
    ASSERT_TRUE(merged->comments[7].attachmentDiagnostic.has_value());
    EXPECT_TRUE(merged->comments[7].attachmentDiagnostic->starts_with("Unsupported"));
}

TEST_F(ScannerTestFixture, ResolvesExplicitConceptDocumentationAcrossFiles)
{
    auto const definitions = scanCode(R"(
        namespace api {
            template<class T> concept Addable = requires(T v) { v + v; };
        }
    )");
    auto const docs = scanCode(R"(
        /**
         * @concept api::Addable
         * @brief Supports addition.
         * Values of this type can be added.
         *
         * @tparam T Operand type.
         */
        void unrelated();
    )");
    ASSERT_EQ(docs.functions.size(), 1);
    EXPECT_FALSE(docs.functions[0].doc.has_value());
    ASSERT_EQ(docs.comments.size(), 1);
    EXPECT_FALSE(docs.comments[0].ownerLocation.has_value());

    auto const merged = ContextMerger::merge({docs, definitions});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->concepts.size(), 1);
    auto const& definition = merged->concepts[0];
    ASSERT_TRUE(definition.doc.has_value());
    EXPECT_EQ(definition.doc->brief, "Supports addition.");
    EXPECT_EQ(definition.doc->templateParams.at("T"), "Operand type.");
    ASSERT_TRUE(merged->comments[0].ownerLocation.has_value());
    EXPECT_EQ(merged->comments[0].ownerLocation->start.byte, definition.locations[0].start.byte);
}

TEST_F(FunctionCommandTest, KeepsConstrainedOverloadsDistinct)
{
    auto const ctx = scanCode(R"(
        template<class T> requires Small<T>
        auto read(T) -> int;
        template<class T>
        auto read(T) -> int requires Large<T>;
    )");
    auto const merged = ContextMerger::merge({ctx});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    ASSERT_EQ(merged->functions.size(), 2);
    EXPECT_EQ(merged->functions[0].returnType, "int");
    EXPECT_EQ(merged->functions[0].qualifiers.requiresClauses, std::vector<std::string>{"requires Small<T>"});
    EXPECT_EQ(merged->functions[1].qualifiers.requiresClauses, std::vector<std::string>{"requires Large<T>"});
}

TEST_F(FunctionCommandTest, ParsesFunctionInNamespace)
{
    auto const ctx = scanCode(R"(
        namespace ns {
            void testFunction() {
                int x = 5;
            }
        }
    )");

    ASSERT_EQ(ctx.functions.size(), 1);
    expectFunction(ctx, "::ns::testFunction");
}

TEST_F(FunctionCommandTest, ParsesTemplateFunctions)
{
    auto ctx = scanCode(R"(
        template<typename T>
        T maximum(T a, T b) {
            return (a > b) ? a : b;
        }
    )");

    ASSERT_EQ(ctx.functions.size(), 1);
    expectFunction(ctx, "maximum");

    auto const funcIt = std::ranges::find_if(ctx.functions, [](auto const& f) { return f.name.contains("maximum"); });
    ASSERT_NE(funcIt, ctx.functions.end());
    ASSERT_EQ(funcIt->templateParams.size(), 1);
    EXPECT_EQ(funcIt->templateParams[0].name, "T");
    EXPECT_EQ(funcIt->templateParams[0].kind, "type");
}

class MemberFunctionTest : public ScannerTestFixture {};

TEST_F(MemberFunctionTest, ParsesSimpleMemberFunction)
{
    auto const ctx = scanCode(R"(
        class TestClass {
        public:
            void testMethod() {
                int x = 5;
            }
        };
    )");

    ASSERT_EQ(ctx.memberFunctions.size(), 1);
    expectMemberFunction(ctx, "::TestClass", "testMethod");
}

TEST_F(MemberFunctionTest, ParsesMemberFunctionWithModifiers)
{
    auto const ctx = scanCode(R"(
        class TestClass {
        public:
            static int staticMethod() { return 5; }
            virtual void virtualMethod() {}
            void constMethod() const {}
            virtual void pureVirtual() = 0;
        };
    )");

    ASSERT_EQ(ctx.memberFunctions.size(), 4);
    expectMemberFunctionWithModifiers(ctx, "::TestClass", "staticMethod", true, false, false, false);
    expectMemberFunctionWithModifiers(ctx, "::TestClass", "virtualMethod", false, true, false, false);
    expectMemberFunctionWithModifiers(ctx, "::TestClass", "constMethod", false, false, true, false);
    expectMemberFunctionWithModifiers(ctx, "::TestClass", "pureVirtual", false, true, false, true);
}

TEST_F(MemberFunctionTest, ParsesConstructorAndDestructor)
{
    auto const ctx = scanCode(R"(
        class TestClass {
        public:
            TestClass() {}
            TestClass(int x) {}
            ~TestClass() {}
        };
    )");

    ASSERT_EQ(ctx.memberFunctions.size(), 3);
    expectConstructor(ctx, "::TestClass");
    expectDestructor(ctx, "::TestClass");

    // Verify there are two constructors (default and with int parameter)
    auto constructorCount = 0uz;
    for (auto const& func : ctx.memberFunctions) {
        if (func.isConstructor)
            constructorCount++;
    }

    EXPECT_EQ(constructorCount, 2);
}

TEST_F(MemberFunctionTest, ParsesMemberFunctionInNestedClass)
{
    auto const ctx = scanCode(R"(
        class Outer {
        public:
            class Inner {
            public:
                void innerMethod() {}
            };
            void outerMethod() {}
        };
    )");

    ASSERT_EQ(ctx.memberFunctions.size(), 2);
    expectMemberFunction(ctx, "::Outer", "outerMethod");
    expectMemberFunction(ctx, "::Outer::Inner", "innerMethod");
}

class TemplateDeclarationTest : public ScannerTestFixture {};

TEST_F(TemplateDeclarationTest, ParsesTemplateClass)
{
    auto ctx = scanCode(R"(
        template<typename T, class U = int>
        class TemplateClass {
        public:
            T value;
        };
    )");

    ASSERT_EQ(ctx.classes.size(), 1);
    expectClass(ctx, "::TemplateClass");

    auto const classIt = std::ranges::find_if(ctx.classes, [](auto const& c) { return c.name == "::TemplateClass"; });
    ASSERT_NE(classIt, ctx.classes.end());
    ASSERT_EQ(classIt->templateParams.size(), 2);
    EXPECT_EQ(classIt->templateParams[0].name, "T");
    EXPECT_EQ(classIt->templateParams[0].kind, "type");
    EXPECT_EQ(classIt->templateParams[1].name, "U");
}

TEST_F(TemplateDeclarationTest, ParsesTemplateMethodInClass)
{
    auto ctx = scanCode(R"(
        class Container {
        public:
            template<typename T>
            void store(T value) {}
        };
    )");

    ASSERT_EQ(ctx.memberFunctions.size(), 1);
    expectMemberFunction(ctx, "::Container", "store");

    auto const funcIt = std::ranges::find_if(ctx.memberFunctions, [](auto const& f) {
        return f.className == "::Container" && f.name == "store";
    });
    ASSERT_NE(funcIt, ctx.memberFunctions.end());
    ASSERT_EQ(funcIt->templateParams.size(), 1);
    EXPECT_EQ(funcIt->templateParams[0].name, "T");
    EXPECT_EQ(funcIt->templateParams[0].kind, "type");
}

class DocumentationTest : public ScannerTestFixture {};

TEST_F(DocumentationTest, KeepsTheDescriptionAfterABriefContinuedOnAnIndentedLine)
{
    auto const context = scanCode(R"CPP(
/**
 * @brief Lifts the error side: `expected<T, E>` becomes
 *        `expected<T, copack<E>>`
 *
 * The explicit entry into the graded world; an already-graded error side returns `*this`
 * unchanged.
 *
 * @return The graded `expected`
 */
int lift();
)CPP");
    ASSERT_EQ(context.functions.size(), 1);
    ASSERT_TRUE(context.functions[0].doc.has_value());
    auto const& doc = *context.functions[0].doc;
    ASSERT_TRUE(doc.brief.has_value());
    EXPECT_TRUE(doc.brief->starts_with("Lifts the error side"));
    EXPECT_TRUE(doc.brief->contains("`expected<T, copack<E>>`"));
    ASSERT_TRUE(doc.description.has_value());
    EXPECT_TRUE(doc.description->starts_with("The explicit entry into the graded world;"));
    EXPECT_TRUE(doc.description->contains("unchanged."));
}

TEST_F(DocumentationTest, KeepsTheDescriptionLinesAfterAWordOpenedByAnAsterisk)
{
    auto const context = scanCode(R"CPP(
/**
 * @brief Applies the pack.
 *
 * The elements are handed over in `*this`'s
 * cv-qualification and value category.
 *
 * @return The result
 */
int apply();
)CPP");
    ASSERT_EQ(context.functions.size(), 1);
    ASSERT_TRUE(context.functions[0].doc.has_value());
    auto const& doc = *context.functions[0].doc;
    ASSERT_TRUE(doc.description.has_value());
    EXPECT_TRUE(doc.description->starts_with("The elements are handed over in `*this`'s"));
    EXPECT_TRUE(doc.description->ends_with("cv-qualification and value category."));
    ASSERT_EQ(doc.tags.size(), 1);
    EXPECT_EQ(doc.tags[0].kind, "return");
}

TEST_F(DocumentationTest, StartsTheDescriptionAtTheProseAfterTheBriefAndNotInACommand)
{
    auto const context = scanCode(R"CPP(
/**
 * @brief A computation yielding a value or empty
 *
 * A polyfill for C++20 compilers: members are as
 * [optional.optional] specifies them, including iterator support (an
 * engaged optional is a range of one element) and hashing; lvalue references
 * are served by a specialization.
 */
struct optional;
/**
 * @brief Forwards a value
 *
 * @note Unlike the trait, this is not exact: prvalues are
 * returned as xvalue.
 *
 * @return The value
 */
int forward();
)CPP");
    ASSERT_EQ(context.structs.size(), 1);
    ASSERT_TRUE(context.structs[0].doc.has_value());
    auto const& polyfill = *context.structs[0].doc;
    ASSERT_TRUE(polyfill.description.has_value());
    EXPECT_TRUE(polyfill.description->starts_with("A polyfill for C++20 compilers: members are as"));
    EXPECT_TRUE(polyfill.description->ends_with("are served by a specialization."));

    ASSERT_EQ(context.functions.size(), 1);
    ASSERT_TRUE(context.functions[0].doc.has_value());
    auto const& forward = *context.functions[0].doc;
    EXPECT_FALSE(forward.description.has_value());
    auto const note = std::ranges::find(forward.tags, "note", &DocumentationTag::kind);
    ASSERT_NE(note, forward.tags.end());
    EXPECT_TRUE(note->description.contains("returned as xvalue."));
}

TEST_F(DocumentationTest, JavadocBriefEndsAtSentenceOrParagraphWithoutRequiringAPeriod)
{
    auto const context = scanCode(R"CPP(struct PerfLog {
    /**
     * Log start of RPC call.
     *
     * @param method RPC command
     */
    virtual void rpcStart(int method) = 0;
    /**
     * Log successful finish of RPC call
     *
     * @param method RPC command
     */
    virtual void rpcFinish(int method) = 0;
};
/** First paragraph
 *
 * Second paragraph has a period. More detail.
 */
void paragraphs();
/** Is it ready? More detail. */
bool question();
/** A one-line summary */
void summary();
)CPP");
    ASSERT_EQ(context.memberFunctions.size(), 2);
    ASSERT_TRUE(context.memberFunctions[0].doc.has_value());
    auto const& start = *context.memberFunctions[0].doc;
    ASSERT_TRUE(context.memberFunctions[1].doc.has_value());
    auto const& finish = *context.memberFunctions[1].doc;
    EXPECT_EQ(start.brief, "Log start of RPC call.");
    EXPECT_EQ(finish.brief, "Log successful finish of RPC call");
    EXPECT_FALSE(finish.description.has_value());
    ASSERT_TRUE(finish.locations.brief.has_value());
    EXPECT_EQ(finish.locations.brief->start.line, 9);
    EXPECT_EQ(finish.locations.brief->start.column, 8);
    EXPECT_EQ(finish.params.at("method"), "RPC command");
    ASSERT_EQ(context.functions.size(), 3);
    ASSERT_TRUE(context.functions[0].doc.has_value());
    EXPECT_EQ(context.functions[0].doc->brief, "First paragraph");
    EXPECT_EQ(context.functions[0].doc->description, "Second paragraph has a period. More detail.");
    ASSERT_TRUE(context.functions[1].doc.has_value());
    EXPECT_EQ(context.functions[1].doc->brief, "Is it ready?");
    EXPECT_EQ(context.functions[1].doc->description, "More detail.");
    ASSERT_TRUE(context.functions[2].doc.has_value());
    EXPECT_EQ(context.functions[2].doc->brief, "A one-line summary");
}

TEST_F(DocumentationTest, ParsesDocumentedClass)
{
    auto ctx = scanCode(R"(
        /**
         * @brief A test class
         *
         * Detailed description of the test class.
         */
        class DocumentedClass {
        public:
            int x;
        };
    )");

    ASSERT_EQ(ctx.classes.size(), 1);
    expectDocumented(ctx, "::DocumentedClass");

    auto const classIt = std::ranges::find_if(ctx.classes, [](auto const& c) { return c.name == "::DocumentedClass"; });
    ASSERT_TRUE(classIt->doc.has_value());
    EXPECT_TRUE(classIt->doc->brief.has_value());
    EXPECT_EQ(*classIt->doc->brief, "A test class");
    EXPECT_TRUE(classIt->doc->description.has_value());
}

TEST_F(DocumentationTest, ParsesDocumentedMemberFunction)
{
    auto ctx = scanCode(R"(
        class TestClass {
        public:
            /**
             * @brief A test method
             * @param x The input value
             * @return The calculated result
             */
            int testMethod(int x) { return x * 2; }
        };
    )");

    ASSERT_EQ(ctx.memberFunctions.size(), 1);
    expectDocumentedMemberFunction(ctx, "::TestClass", "testMethod");

    auto const funcIt = std::ranges::find_if(ctx.memberFunctions, [](auto const& f) {
        return f.className == "::TestClass" && f.name == "testMethod";
    });
    ASSERT_TRUE(funcIt->doc.has_value());
    EXPECT_TRUE(funcIt->doc->brief.has_value());
    EXPECT_EQ(*funcIt->doc->brief, "A test method");
    ASSERT_EQ(funcIt->doc->params.size(), 1);
    EXPECT_TRUE(funcIt->doc->params.contains("x"));
}

TEST_F(DocumentationTest, ParsesDocumentedFunction)
{
    auto ctx = scanCode(R"(
        /**
         * @brief A utility function
         * @param a First parameter
         * @param b Second parameter
         * @return The result
         */
        int utility(int a, int b) {
            return a + b;
        }
    )");

    ASSERT_EQ(ctx.functions.size(), 1);
    expectDocumentedFunction(ctx, "utility");

    auto const funcIt = std::ranges::find_if(ctx.functions, [](auto const& f) { return f.name.contains("utility"); });
    ASSERT_TRUE(funcIt->doc.has_value());
    EXPECT_TRUE(funcIt->doc->brief.has_value());
    EXPECT_EQ(*funcIt->doc->brief, "A utility function");
    ASSERT_EQ(funcIt->doc->params.size(), 2);
    EXPECT_TRUE(funcIt->doc->params.contains("a"));
    EXPECT_TRUE(funcIt->doc->params.contains("b"));
}

TEST_F(DocumentationTest, ParsesDocumentationWithExamples)
{
    auto ctx = scanCode(R"(
        /**
         * @brief Test function with example
         *
         * @code{.cpp}
         * int result = example_function(5, 10);
         * std::println("{}", result);
         * @endcode
         */
        int example_function(int a, int b) {
            return a * b;
        }
    )");

    ASSERT_EQ(ctx.functions.size(), 1);
    expectDocumentedFunction(ctx, "example_function");

    auto const funcIt =
        std::ranges::find_if(ctx.functions, [](auto const& f) { return f.name.contains("example_function"); });
    ASSERT_TRUE(funcIt->doc.has_value());
    ASSERT_EQ(funcIt->doc->examples.size(), 1);
    EXPECT_TRUE(funcIt->doc->examples[0].value_of().contains("int result = example_function"));
}

class ScannerIntegrationTest : public ScannerTestFixture {};

TEST_F(ScannerIntegrationTest, HandlesComplexCodeStructure)
{
    auto const ctx = scanCode(R"(
        namespace outer {
            /**
             * @brief Utility namespace
             */
            namespace util {
                /**
                 * @brief Helper class
                 */
                class Helper {
                public:
                    /**
                     * @brief Perform calculation
                     * @param value Input value
                     * @return Calculated result
                     */
                    static int calculate(int value);

                    class NestedHelper {
                    public:
                        void assist();
                    };
                };

                template<typename T>
                struct Container {
                    T data;

                    void store(T value) {
                        data = value;
                    }
                };
            }

            int globalFunction();
        }

        int outer::util::Helper::calculate(int value) {
            return value * 2;
        }

        void outer::util::Helper::NestedHelper::assist() {
            // Implementation
        }

        int outer::globalFunction() {
            return 42;
        }
    )");

    expectNamespace(ctx, "::outer");
    expectNamespace(ctx, "::outer::util");

    expectClass(ctx, "::outer::util::Helper");
    expectClass(ctx, "::outer::util::Helper::NestedHelper");

    expectStruct(ctx, "::outer::util::Container");

    expectMemberFunction(ctx, "::outer::util::Helper", "calculate");
    expectMemberFunction(ctx, "::outer::util::Helper::NestedHelper", "assist");
    expectMemberFunction(ctx, "::outer::util::Container", "store");

    expectFunction(ctx, "::outer::globalFunction");
}

TEST_F(ScannerIntegrationTest, HandlesMultipleDocumentations)
{
    auto const ctx = scanCode(R"(
        /**
         * @brief First class
         */
        class First {
        public:
            /**
             * @brief First method
             */
            void method1();
        };

        /**
         * @brief Second class
         */
        class Second {
        public:
            /**
             * @brief Second method
             */
            void method2();
        };

        /**
         * @brief Global function
         */
        void globalFunc() {}

        void First::method1() {}
        void Second::method2() {}
    )");

    expectDocumented(ctx, "::First");
    expectDocumented(ctx, "::Second");

    expectDocumentedMemberFunction(ctx, "::First", "method1");
    expectDocumentedMemberFunction(ctx, "::Second", "method2");

    expectDocumentedFunction(ctx, "globalFunc");
}

TEST_F(ScannerTestFixture, ScansEmptyAndMalformedSource)
{
    auto const empty = scanCode("");
    EXPECT_TRUE(empty.namespaces.empty());
    EXPECT_TRUE(empty.classes.empty());
    EXPECT_TRUE(empty.structs.empty());
    EXPECT_TRUE(empty.functions.empty());
    EXPECT_TRUE(empty.memberFunctions.empty());

    // Tree-sitter recovers from the missing semicolons; the scan must still succeed.
    auto const malformed = Scanner(SourceText{R"(
        class Broken {
            int missingSemicolon()
            {
                return 42
            }
        }
    )"})
                               .scan();
    ASSERT_TRUE(malformed.has_value());
    expectClass(*malformed, "::Broken");
}

TEST_F(NamespaceCommandTest, OmitsAnonymousNamespacesFromQualifiedNames)
{
    auto const ctx = scanCode(R"(
        namespace {
            namespace level1 {
                struct First {};
            }
        }
        namespace level11::level22 {
            class Second {};
        }
    )");

    ASSERT_EQ(ctx.structs.size(), 1);
    EXPECT_EQ(ctx.structs[0].name, "::level1::First");
    ASSERT_EQ(ctx.classes.size(), 1);
    EXPECT_EQ(ctx.classes[0].name, "::level11::level22::Second");
    expectNamespace(ctx, "::level1");
    expectNamespace(ctx, "::level11::level22");
}

TEST_F(FunctionCommandTest, AttachesOutOfClassDefinitionsToTheirClass)
{
    auto const ctx = scanCode(R"(
        class Calculator {
        public:
            int add(int a, int b) { return a + b; }
            double multiply(double x, double y);

        private:
            void reset();
        };

        double Calculator::multiply(double x, double y) { return x * y; }
        void Calculator::reset() {}
    )");

    auto const member = [&](std::string const& name) {
        return std::ranges::find_if(ctx.memberFunctions, [&](auto const& f) { return f.name == name; });
    };

    auto const add = member("add");
    ASSERT_NE(add, ctx.memberFunctions.end());
    EXPECT_EQ(add->className, "::Calculator");
    EXPECT_EQ(add->returnType, "int");
    EXPECT_EQ(add->parameters.size(), 2);

    auto const multiply = member("multiply");
    ASSERT_NE(multiply, ctx.memberFunctions.end());
    EXPECT_EQ(multiply->className, "::Calculator");
    EXPECT_EQ(multiply->returnType, "double");

    auto const reset = member("reset");
    ASSERT_NE(reset, ctx.memberFunctions.end());
    EXPECT_EQ(reset->className, "::Calculator");
    EXPECT_EQ(reset->returnType, "void");
}

TEST_F(ClassStructCommandTest, CapturesVirtualStaticConstAndOverrideModifiers)
{
    auto const ctx = scanCode(R"(
        class Shape {
        public:
            virtual void draw() const = 0;
            static Shape* create(const std::string& type);
        };

        class Circle : public Shape {
        public:
            void draw() const override;
        };
    )");

    expectMemberFunctionWithModifiers(ctx, "::Shape", "draw", false, true, true, true);
    expectMemberFunctionWithModifiers(ctx, "::Shape", "create", true, false, false, false);

    auto const circleDraw = std::ranges::find_if(ctx.memberFunctions, [](auto const& f) {
        return f.className == "::Circle" && f.name == "draw";
    });
    ASSERT_NE(circleDraw, ctx.memberFunctions.end());
    EXPECT_TRUE(circleDraw->isConst);
    EXPECT_TRUE(circleDraw->isOverride);
    EXPECT_FALSE(circleDraw->isPureVirtual);
}

TEST_F(CommentCommandTest, KeepsDocumentationOnItsOwnDeclaration)
{
    auto const ctx = scanCode(R"(
        /** @brief First documented function */
        void documented1();
        void undocumented1();
        /** @brief Second documented function */
        void documented2();
        void undocumented2();

        /** @brief Documented class */
        class Documented {
            void method();
        };

        class Undocumented {
            /**
             * @brief Documented method in undocumented class
             */
            void documentedMethod();
            void undocumentedMethod();
        };
    )");

    auto const function = [&](std::string const& name) {
        return std::ranges::find_if(ctx.functions, [&](auto const& f) { return f.name == name; });
    };
    auto const member = [&](std::string const& className, std::string const& name) {
        return std::ranges::find_if(ctx.memberFunctions, [&](auto const& f) {
            return f.className == className && f.name == name;
        });
    };

    ASSERT_EQ(ctx.functions.size(), 4);
    EXPECT_TRUE(function("::documented1")->doc.has_value());
    EXPECT_FALSE(function("::undocumented1")->doc.has_value());
    EXPECT_TRUE(function("::documented2")->doc.has_value());
    EXPECT_FALSE(function("::undocumented2")->doc.has_value());

    expectDocumented(ctx, "::Documented");
    EXPECT_FALSE(member("::Documented", "method")->doc.has_value());

    auto const undocumented =
        std::ranges::find_if(ctx.classes, [](auto const& c) { return c.name == "::Undocumented"; });
    ASSERT_NE(undocumented, ctx.classes.end());
    EXPECT_FALSE(undocumented->doc.has_value());

    auto const documentedMethod = member("::Undocumented", "documentedMethod");
    ASSERT_NE(documentedMethod, ctx.memberFunctions.end());
    ASSERT_TRUE(documentedMethod->doc.has_value());
    EXPECT_EQ(documentedMethod->doc->brief.value_or(""), "Documented method in undocumented class");
    EXPECT_FALSE(member("::Undocumented", "undocumentedMethod")->doc.has_value());
}

TEST_F(CommentCommandTest, StopsDocumentationTextAtTheClosingDelimiter)
{
    auto const ctx = scanCode(R"(
        /** @brief One-line brief */
        void oneLine();
        /** @brief Brief
         *
         * Details on the closing line */
        void closingLine();
        /** @brief Starred close **/
        void starredClose();
        /** @brief Returns a T* */
        void pointer();
    )");

    auto const doc = [&](std::string const& name) {
        auto const it = std::ranges::find_if(ctx.functions, [&](auto const& f) { return f.name == name; });
        EXPECT_NE(it, ctx.functions.end()) << name;
        EXPECT_TRUE(it->doc.has_value()) << name;

        return *it->doc;
    };

    EXPECT_EQ(doc("::oneLine").brief.value_or(""), "One-line brief");
    EXPECT_EQ(doc("::closingLine").brief.value_or(""), "Brief");
    EXPECT_EQ(doc("::closingLine").description.value_or(""), "Details on the closing line");
    EXPECT_EQ(doc("::starredClose").brief.value_or(""), "Starred close");
    EXPECT_EQ(doc("::pointer").brief.value_or(""), "Returns a T*");
}

TEST_F(CommentCommandTest, SkipsAPlainCommentBetweenDocumentationAndDeclaration)
{
    auto const ctx = scanCode(R"(
        struct Operation {
            /** @brief Wrap an operation.
             * @param value The operation to wrap.
             */
            /* implicit */ Operation(int value);
        };
    )");

    auto const constructor =
        std::ranges::find_if(ctx.memberFunctions, [](auto const& f) { return f.name == "Operation"; });
    ASSERT_NE(constructor, ctx.memberFunctions.end());
    ASSERT_TRUE(constructor->doc.has_value());
    EXPECT_EQ(constructor->doc->brief.value_or(""), "Wrap an operation.");
    EXPECT_EQ(constructor->doc->params.at("value"), "The operation to wrap.");
}

TEST_F(CommentCommandTest, ReadsTemplateParameterDocsForFunctionTemplates)
{
    auto const ctx = scanCode(R"(
        /**
         * @brief Generic swap function
         *
         * @tparam T Type of values to swap
         * @param a First value
         * @param b Second value
         */
        template<typename T>
        void swap(T& a, T& b);

        /**
         * @brief Find minimum value
         * @param arr Array of values
         * @tparam T Value type that supports comparison
         * @tparam N Array size
         * @return Reference to minimum element
         */
        template<typename T, size_t N>
        const T& min(const T (&arr)[N]);
    )");

    auto const function = [&](std::string const& name) {
        auto const it = std::ranges::find_if(ctx.functions, [&](auto const& f) { return f.name == name; });
        EXPECT_NE(it, ctx.functions.end()) << name;

        return it;
    };

    auto const swap = function("::swap");
    ASSERT_TRUE(swap->doc.has_value());
    EXPECT_EQ(swap->doc->templateParams.size(), 1);
    EXPECT_EQ(swap->doc->templateParams.at("T"), "Type of values to swap");

    auto const min = function("::min");
    ASSERT_TRUE(min->doc.has_value());
    ASSERT_EQ(min->parameters.size(), 1);
    EXPECT_EQ(min->parameters[0].name, "arr");
    EXPECT_EQ(min->doc->templateParams.size(), 2);
    EXPECT_EQ(min->doc->templateParams.at("T"), "Value type that supports comparison");
    EXPECT_EQ(min->doc->templateParams.at("N"), "Array size");
}

TEST_F(CommentCommandTest, ReadsParameterDirectionsAndTemplateParameterShapes)
{
    auto const ctx = scanCode(R"(
        /**
         * @brief Short description
         *
         * Longer detailed description
         *
         * @param[in] input Input parameter
         * @param[out] output Output parameter
         * @param[in,out] inout Parameter modified in-place
         * @tparam T Template parameter
         * @return Return value description
         * @todo Future work
         * @see OtherClass
         *
         * @code{.cpp}
         * T* result = complexFunction(input, output, inout);
         * @endcode
         */
        template<typename T, class U = int, std::size_t Sz>
        T* complexFunction(const T* input, T* output, U& inout);
    )");

    ASSERT_EQ(ctx.functions.size(), 1);
    auto const& function = ctx.functions[0];
    ASSERT_TRUE(function.doc.has_value());
    auto const& doc = *function.doc;

    EXPECT_EQ(doc.brief.value_or(""), "Short description");
    EXPECT_EQ(doc.description.value_or(""), "Longer detailed description");
    EXPECT_EQ(doc.params.at("input"), "Input parameter");
    EXPECT_EQ(doc.params.at("output"), "Output parameter");
    EXPECT_EQ(doc.params.at("inout"), "Parameter modified in-place");
    EXPECT_EQ(doc.parameterDirections.at("input"), "in");
    EXPECT_EQ(doc.parameterDirections.at("output"), "out");
    EXPECT_EQ(doc.parameterDirections.at("inout"), "in,out");
    EXPECT_EQ(doc.templateParams.at("T"), "Template parameter");

    ASSERT_EQ(doc.tags.size(), 2);
    EXPECT_EQ(doc.tags[0].kind, "return");
    EXPECT_EQ(doc.tags[0].description, "Return value description");
    EXPECT_EQ(doc.tags[1].kind, "todo");
    EXPECT_EQ(doc.tags[1].description, "Future work");
    ASSERT_EQ(doc.seeAlso.size(), 1);
    EXPECT_EQ(doc.seeAlso[0].target, "OtherClass");
    ASSERT_EQ(doc.examples.size(), 1);
    EXPECT_TRUE(doc.examples[0].value_of().contains("T* result = complexFunction"));

    EXPECT_EQ(function.returnType, "T*");
    ASSERT_EQ(function.parameters.size(), 3);
    EXPECT_EQ(function.parameters[0].type, "T const*");
    EXPECT_EQ(function.parameters[1].type, "T*");
    EXPECT_EQ(function.parameters[2].type, "U&");

    ASSERT_EQ(function.templateParams.size(), 3);
    EXPECT_EQ(function.templateParams[0].name, "T");
    EXPECT_EQ(function.templateParams[0].qualifier, "typename");
    EXPECT_EQ(function.templateParams[0].kind, "type");
    EXPECT_EQ(function.templateParams[1].name, "U");
    EXPECT_EQ(function.templateParams[1].qualifier, "class");
    EXPECT_EQ(function.templateParams[1].defaultValue, "int");
    EXPECT_EQ(function.templateParams[2].name, "Sz");
    EXPECT_EQ(function.templateParams[2].type, "std::size_t");
    EXPECT_EQ(function.templateParams[2].kind, "non-type");
}

TEST_F(ScannerTestFixture, RecordsIncludeDirectivesFromEveryBranch)
{
    auto const ctx = parse::extractContext(
        SourceText{R"CPP(#include "a/b.hpp"
#include <vector>
#include CONFIG_H
#if FEATURE
#  include "feature.h"
#endif
namespace n {
#include "inner.inc"
}
auto const text = R"(#include "quoted.h")";
)CPP"},
        "src/main.cpp"
    );
    ASSERT_TRUE(ctx.has_value()) << ctx.error();
    ASSERT_EQ(ctx->files.size(), 1);
    EXPECT_EQ(ctx->files[0].name, "src/main.cpp");

    auto const& includes = ctx->files[0].includes;
    ASSERT_EQ(includes.size(), 4);
    EXPECT_EQ(includes[0].path, "a/b.hpp");
    EXPECT_FALSE(includes[0].isSystem);
    EXPECT_EQ(includes[1].path, "vector");
    EXPECT_TRUE(includes[1].isSystem);
    EXPECT_EQ(includes[2].path, "feature.h");
    EXPECT_EQ(includes[2].location.start.line, 5);
    EXPECT_EQ(includes[3].path, "inner.inc");
    EXPECT_EQ(includes[3].location.file, "src/main.cpp");
    EXPECT_FALSE(includes[0].resolved.has_value());

    auto const unnamed = parse::extractContext(SourceText{"#include <vector>\n"}, "");
    ASSERT_TRUE(unnamed.has_value()) << unnamed.error();
    EXPECT_TRUE(unnamed->files.empty());
}

}  // namespace vibe::testing
