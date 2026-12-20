#include "context/callable_identity.hpp"
#include "context/context_merger.hpp"
#include "context/detail/include_file_index.hpp"
#include "context/detail/record_owners.hpp"
#include "context/symbol_resolver.hpp"
#include "context/type_identity.hpp"
#include "core/types.hpp"
#include "parse/source_processing.hpp"
#include "render/serialization.hpp"  // IWYU pragma: keep

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::testing {

class ContextMergerTest : public ::testing::Test {
protected:
    static SourceRange
    range(std::size_t start, std::size_t end)
    {
        return {.start = {.byte = start}, .end = {.byte = end}};
    }

    static Document
    createDoc(std::string const& brief)
    {
        Document doc;
        doc.brief = brief;

        return doc;
    }

    static TemplateParameter
    createTemplateParam(std::string const& name, std::string const& kind = "type")
    {
        TemplateParameter p;
        p.name = name;
        p.kind = kind;

        return p;
    }

    static Parameter
    createParam(std::string const& name, std::string const& type)
    {
        Parameter p;
        p.name = name;
        p.type = type;

        return p;
    }
};

TEST_F(ContextMergerTest, MergeEmptyVector)
{
    std::vector<Context> const contexts;
    Context const merged = ContextMerger::merge(contexts).value();

    EXPECT_TRUE(merged.namespaces.empty());
    EXPECT_TRUE(merged.classes.empty());
    EXPECT_TRUE(merged.structs.empty());
    EXPECT_TRUE(merged.functions.empty());
    EXPECT_TRUE(merged.memberFunctions.empty());
    EXPECT_TRUE(merged.comments.empty());
}

TEST_F(ContextMergerTest, KeepsDocumentedParameterNamesWhenDefinitionOmitsThem)
{
    Context declaration;
    declaration.functions.push_back({
        .name = "::example",
        .parameters = {createParam("first", "int"), createParam("second", "int")},
        .doc = createDoc("Documented declaration"),
    });
    Context definition;
    definition.functions.push_back({
        .name = "::example",
        .parameters = {createParam("", "int"), createParam("", "int")},
    });

    for (auto const& inputs : {
             std::vector<Context>{declaration, definition},
             std::vector<Context>{definition, declaration},
         }) {
        auto const merged = ContextMerger::merge(inputs).value();
        ASSERT_EQ(merged.functions.size(), 1);
        ASSERT_EQ(merged.functions.front().parameters.size(), 2);
        EXPECT_EQ(merged.functions.front().parameters[0].name, "first");
        EXPECT_EQ(merged.functions.front().parameters[1].name, "second");
    }
}

TEST_F(ContextMergerTest, UsesMergedCallableIdentityForOverloadLookupInEitherOrder)
{
    Context declarations;
    declarations.functions.push_back({
        .locations = {range(10, 20)},
        .name = "::api::read",
        .parameters = {createParam("value", "int")},
    });
    declarations.functions.push_back({
        .locations = {range(30, 40)},
        .name = "::api::read",
        .parameters = {createParam("value", "double")},
    });
    Context definitions;
    definitions.functions.push_back({
        .locations = {range(50, 60)},
        .name = "::api::read",
        .parameters = {createParam("", "int")},
    });

    for (auto const& inputs : {
             std::vector<Context>{declarations, definitions},
             std::vector<Context>{definitions, declarations},
         }) {
        auto merged = ContextMerger::merge(inputs).value();
        ASSERT_EQ(merged.functions.size(), 2);
        auto const index = symbol_resolution::buildTargetIndex(merged, true, {});
        auto const match = symbol_resolution::findSymbol(
            index, symbol_resolution::SymbolSelector{"read(int)"}, ScopeName{"::api"}, SourceFile{""}, false
        );
        ASSERT_EQ(match.resolution, symbol_resolution::Resolution::Found);
        ASSERT_NE(match.candidate, nullptr);
        EXPECT_EQ(match.candidate->locations->size(), 2);
        EXPECT_EQ(match.candidate->identityKey, merged.functions[0].identityKey);
        inja::json const serialized = merged.functions[0];
        EXPECT_EQ(serialized.at("identityKey"), match.candidate->identityKey);
        EXPECT_EQ(serialized.at("writtenNames").size(), merged.functions[0].locations.size());
    }
}

TEST_F(ContextMergerTest, MergeSingleContext)
{
    Context ctx1;
    ctx1.namespaces.push_back({
        .locations = {range(0, 10)},
        .name = "::ns1",
        .doc = createDoc("Doc for ns1"),
    });
    ctx1.classes.push_back({
        .locations = {range(11, 20)},
        .name = "::MyClass",
        .templateParams = {},
        .doc = createDoc("Doc for MyClass"),
    });
    ctx1.comments.push_back(
        Comment{
            .location = range(1, 10),
            .text = "Comment 1",
            .is_assigned = false,
        }
    );

    std::vector<Context> const contexts = {ctx1};
    Context merged = ContextMerger::merge(contexts).value();

    EXPECT_EQ(merged.namespaces.size(), 1);
    EXPECT_EQ(merged.classes.size(), 1);
    EXPECT_EQ(merged.comments.size(), 1);
    EXPECT_EQ(merged.namespaces[0].name, "::ns1");
    EXPECT_EQ(merged.classes[0].name, "::MyClass");
    EXPECT_EQ(merged.comments[0].text, "Comment 1");
    EXPECT_EQ(merged.comments[0].location.start.byte, 1);
    EXPECT_EQ(merged.comments[0].is_assigned, false);
}

TEST_F(ContextMergerTest, MergeDistinctContexts)
{
    Context ctx1;
    ctx1.namespaces.push_back({.locations = {range(0, 10)}, .name = "::ns1"});
    ctx1.classes.push_back({.locations = {range(11, 20)}, .name = "::ClassA"});

    Context ctx2;
    ctx2.structs.push_back({.locations = {range(30, 40)}, .name = "::StructB"});
    ctx2.functions.push_back({
        .locations = {range(41, 50)},
        .name = "::func1",
        .returnType = "void",
        .parameters = {},
        .templateParams = {},
    });
    ctx2.comments.push_back({.location = range(1, 10), .text = "Comment 1", .is_assigned = false});

    std::vector<Context> const contexts = {ctx1, ctx2};
    Context merged = ContextMerger::merge(contexts).value();

    EXPECT_EQ(merged.namespaces.size(), 1);
    EXPECT_EQ(merged.classes.size(), 1);
    EXPECT_EQ(merged.structs.size(), 1);
    EXPECT_EQ(merged.functions.size(), 1);
    EXPECT_EQ(merged.comments.size(), 1);

    EXPECT_EQ(merged.namespaces[0].name, "::ns1");
    EXPECT_EQ(merged.classes[0].name, "::ClassA");
    EXPECT_EQ(merged.structs[0].name, "::StructB");
    EXPECT_EQ(merged.functions[0].name, "::func1");
    EXPECT_EQ(merged.comments[0].text, "Comment 1");
}

TEST_F(ContextMergerTest, MergeNamespaces)
{
    Context ctx1;
    ctx1.namespaces.push_back({.locations = {range(0, 10)}, .name = "::ns1"});
    ctx1.namespaces
        .push_back({.locations = {range(20, 30)}, .name = "::ns2", .doc = createDoc("Doc for ns2 from ctx1")});

    Context ctx2;
    ctx2.namespaces
        .push_back({.locations = {range(5, 15)}, .name = "::ns1", .doc = createDoc("Doc for ns1 from ctx2")});
    ctx2.namespaces.push_back({.locations = {range(40, 50)}, .name = "::ns3"});

    std::vector<Context> const contexts = {ctx1, ctx2};
    Context merged = ContextMerger::merge(contexts).value();

    ASSERT_EQ(merged.namespaces.size(), 3);

    auto const ns1 = std::ranges::find_if(merged.namespaces, [](auto const& ns) { return ns.name == "::ns1"; });
    ASSERT_NE(ns1, merged.namespaces.end());
    EXPECT_TRUE(ns1->doc.has_value());
    EXPECT_EQ(ns1->doc->brief, "Doc for ns1 from ctx2");
    ASSERT_EQ(ns1->locations.size(), 2);
    EXPECT_EQ(ns1->locations[0].start.byte, 0);
    EXPECT_EQ(ns1->locations[0].end.byte, 10);
    EXPECT_EQ(ns1->locations[1].start.byte, 5);
    EXPECT_EQ(ns1->locations[1].end.byte, 15);

    auto const ns2 = std::ranges::find_if(merged.namespaces, [](auto const& ns) { return ns.name == "::ns2"; });
    ASSERT_NE(ns2, merged.namespaces.end());
    EXPECT_TRUE(ns2->doc.has_value());
    EXPECT_EQ(ns2->doc->brief, "Doc for ns2 from ctx1");
    EXPECT_EQ(ns2->locations.front().start.byte, 20);
    EXPECT_EQ(ns2->locations.front().end.byte, 30);

    auto const ns3 = std::ranges::find_if(merged.namespaces, [](auto const& ns) { return ns.name == "::ns3"; });
    ASSERT_NE(ns3, merged.namespaces.end());
    EXPECT_FALSE(ns3->doc.has_value());
    EXPECT_EQ(ns3->locations.front().start.byte, 40);
    EXPECT_EQ(ns3->locations.front().end.byte, 50);
}

TEST_F(ContextMergerTest, MergeClasses)
{
    Context ctx1;
    ctx1.classes.push_back({.locations = {range(0, 10)}, .name = "::ClassA"});
    ctx1.classes.push_back({
        .locations = {range(20, 30)},
        .name = "::ClassB",
        .templateParams = {createTemplateParam("T1")},
        .doc = createDoc("Doc B ctx1"),
    });

    Context ctx2;
    ctx2.classes.push_back({
        .locations = {range(5, 15)},
        .name = "::ClassA",
        .templateParams = {createTemplateParam("T")},
        .doc = createDoc("Doc A ctx2"),
    });
    ctx2.classes.push_back({.locations = {range(40, 50)}, .name = "::ClassC"});

    std::vector<Context> const contexts = {ctx1, ctx2};
    Context merged = ContextMerger::merge(contexts).value();

    ASSERT_EQ(merged.classes.size(), 3);

    auto const classA = std::ranges::find_if(merged.classes, [](auto const& c) { return c.name == "::ClassA"; });
    ASSERT_NE(classA, merged.classes.end());
    EXPECT_TRUE(classA->doc.has_value());
    EXPECT_EQ(classA->doc->brief, "Doc A ctx2");
    ASSERT_EQ(classA->templateParams.size(), 1);
    EXPECT_EQ(classA->templateParams[0].name, "T");
    ASSERT_EQ(classA->locations.size(), 2);
    EXPECT_EQ(classA->locations[0].start.byte, 0);
    EXPECT_EQ(classA->locations[0].end.byte, 10);
    EXPECT_EQ(classA->locations[1].start.byte, 5);
    EXPECT_EQ(classA->locations[1].end.byte, 15);

    auto const classB = std::ranges::find_if(merged.classes, [](auto const& c) { return c.name == "::ClassB"; });
    ASSERT_NE(classB, merged.classes.end());
    EXPECT_TRUE(classB->doc.has_value());
    EXPECT_EQ(classB->doc->brief, "Doc B ctx1");
    ASSERT_EQ(classB->templateParams.size(), 1);
    EXPECT_EQ(classB->templateParams[0].name, "T1");
    EXPECT_EQ(classB->locations.front().start.byte, 20);
    EXPECT_EQ(classB->locations.front().end.byte, 30);

    auto const classC = std::ranges::find_if(merged.classes, [](auto const& c) { return c.name == "::ClassC"; });
    ASSERT_NE(classC, merged.classes.end());
    EXPECT_FALSE(classC->doc.has_value());
    EXPECT_TRUE(classC->templateParams.empty());
    EXPECT_EQ(classC->locations.front().start.byte, 40);
    EXPECT_EQ(classC->locations.front().end.byte, 50);
}

TEST_F(ContextMergerTest, MergeStructs)
{
    Context ctx1;
    ctx1.structs.push_back({.locations = {range(0, 10)}, .name = "::StructA"});
    ctx1.structs.push_back({
        .locations = {range(20, 30)},
        .name = "::StructB",
        .templateParams = {createTemplateParam("T1")},
        .doc = createDoc("Doc B ctx1"),
    });

    Context ctx2;
    ctx2.structs.push_back({
        .locations = {range(5, 15)},
        .name = "::StructA",
        .templateParams = {createTemplateParam("T")},
        .doc = createDoc("Doc A ctx2"),
    });
    ctx2.structs.push_back({.locations = {range(40, 50)}, .name = "::StructC"});

    std::vector<Context> const contexts = {ctx1, ctx2};
    Context merged = ContextMerger::merge(contexts).value();

    ASSERT_EQ(merged.structs.size(), 3);

    auto const structA = std::ranges::find_if(merged.structs, [](auto const& s) { return s.name == "::StructA"; });
    ASSERT_NE(structA, merged.structs.end());
    EXPECT_TRUE(structA->doc.has_value());
    EXPECT_EQ(structA->doc->brief, "Doc A ctx2");
    ASSERT_EQ(structA->templateParams.size(), 1);
    EXPECT_EQ(structA->templateParams[0].name, "T");
    ASSERT_EQ(structA->locations.size(), 2);
    EXPECT_EQ(structA->locations[0].start.byte, 0);
    EXPECT_EQ(structA->locations[0].end.byte, 10);
    EXPECT_EQ(structA->locations[1].start.byte, 5);
    EXPECT_EQ(structA->locations[1].end.byte, 15);

    auto const structB = std::ranges::find_if(merged.structs, [](auto const& s) { return s.name == "::StructB"; });
    ASSERT_NE(structB, merged.structs.end());
    EXPECT_TRUE(structB->doc.has_value());
    EXPECT_EQ(structB->doc->brief, "Doc B ctx1");
    ASSERT_EQ(structB->templateParams.size(), 1);
    EXPECT_EQ(structB->templateParams[0].name, "T1");
    EXPECT_EQ(structB->locations.front().start.byte, 20);
    EXPECT_EQ(structB->locations.front().end.byte, 30);

    auto const structC = std::ranges::find_if(merged.structs, [](auto const& s) { return s.name == "::StructC"; });
    ASSERT_NE(structC, merged.structs.end());
    EXPECT_FALSE(structC->doc.has_value());
    EXPECT_TRUE(structC->templateParams.empty());
    EXPECT_EQ(structC->locations.front().start.byte, 40);
    EXPECT_EQ(structC->locations.front().end.byte, 50);
}

TEST_F(ContextMergerTest, MergeFunctions)
{
    Context ctx1;
    ctx1.functions.push_back({
        .locations = {range(0, 10)},
        .name = "::funcA",
        .returnType = "",  // No return type
        .parameters = {createParam("a", "int")},
        .templateParams = {},
    });
    ctx1.functions.push_back({
        .locations = {range(20, 30)},
        .name = "::funcB",
        .returnType = "void",
        .parameters = {createParam("b", "float")},
        .templateParams = {createTemplateParam("T1")},
        .doc = createDoc("Doc B ctx1"),
    });
    ctx1.functions.push_back({
        .locations = {range(40, 50)},
        .name = "::funcC",
        .returnType = "void",
        .parameters = {},  // Overload 1
        .templateParams = {},
    });

    Context ctx2;
    ctx2.functions.push_back({
        .locations = {range(5, 15)},
        .name = "::funcA",
        .returnType = "int",  // Has return type
        .parameters = {createParam("a", "int")},
        .templateParams = {createTemplateParam("T")},
        .doc = createDoc("Doc A ctx2"),
    });
    ctx2.functions.push_back({
        .locations = {range(60, 70)},
        .name = "::funcD",
        .returnType = "double",
        .parameters = {},
        .templateParams = {},
    });
    ctx2.functions.push_back({
        .locations = {range(80, 90)},
        .name = "::funcC",
        .returnType = "void",
        .parameters = {createParam("x", "int")},  // Overload 2
        .templateParams = {},
    });

    std::vector<Context> const contexts = {ctx1, ctx2};
    Context merged = ContextMerger::merge(contexts).value();

    ASSERT_EQ(merged.functions.size(), 5);  // funcA, funcB, funcC(), funcC(int), funcD

    auto const funcA = std::ranges::find_if(merged.functions, [](auto const& f) {
        return f.name == "::funcA" && f.parameters.size() == 1 && f.parameters[0].type == "int";
    });
    ASSERT_NE(funcA, merged.functions.end());
    EXPECT_TRUE(funcA->doc.has_value());
    EXPECT_EQ(funcA->doc->brief, "Doc A ctx2");
    ASSERT_EQ(funcA->templateParams.size(), 1);
    EXPECT_EQ(funcA->templateParams[0].name, "T");
    EXPECT_EQ(funcA->returnType, "int");
    ASSERT_EQ(funcA->locations.size(), 2);
    EXPECT_EQ(funcA->locations[0].start.byte, 0);
    EXPECT_EQ(funcA->locations[0].end.byte, 10);
    EXPECT_EQ(funcA->locations[1].start.byte, 5);
    EXPECT_EQ(funcA->locations[1].end.byte, 15);

    auto const funcB = std::ranges::find_if(merged.functions, [](auto const& f) { return f.name == "::funcB"; });
    ASSERT_NE(funcB, merged.functions.end());
    EXPECT_TRUE(funcB->doc.has_value());
    EXPECT_EQ(funcB->doc->brief, "Doc B ctx1");
    ASSERT_EQ(funcB->templateParams.size(), 1);
    EXPECT_EQ(funcB->templateParams[0].name, "T1");
    EXPECT_EQ(funcB->returnType, "void");
    EXPECT_EQ(funcB->locations.front().start.byte, 20);
    EXPECT_EQ(funcB->locations.front().end.byte, 30);

    auto const funcC1 = std::ranges::find_if(merged.functions, [](auto const& f) {
        return f.name == "::funcC" && f.parameters.empty();
    });
    ASSERT_NE(funcC1, merged.functions.end());
    EXPECT_FALSE(funcC1->doc.has_value());
    EXPECT_TRUE(funcC1->templateParams.empty());
    EXPECT_EQ(funcC1->returnType, "void");
    EXPECT_EQ(funcC1->locations.front().start.byte, 40);
    EXPECT_EQ(funcC1->locations.front().end.byte, 50);

    auto const funcC2 = std::ranges::find_if(merged.functions, [](auto const& f) {
        return f.name == "::funcC" && f.parameters.size() == 1 && f.parameters[0].type == "int";
    });
    ASSERT_NE(funcC2, merged.functions.end());
    EXPECT_FALSE(funcC2->doc.has_value());
    EXPECT_TRUE(funcC2->templateParams.empty());
    EXPECT_EQ(funcC2->returnType, "void");
    EXPECT_EQ(funcC2->locations.front().start.byte, 80);
    EXPECT_EQ(funcC2->locations.front().end.byte, 90);

    auto const funcD = std::ranges::find_if(merged.functions, [](auto const& f) { return f.name == "::funcD"; });
    ASSERT_NE(funcD, merged.functions.end());
    EXPECT_FALSE(funcD->doc.has_value());
    EXPECT_TRUE(funcD->templateParams.empty());
    EXPECT_EQ(funcD->returnType, "double");
    EXPECT_EQ(funcD->locations.front().start.byte, 60);
    EXPECT_EQ(funcD->locations.front().end.byte, 70);
}

TEST_F(ContextMergerTest, MergesDeclarationAndDefinitionInEitherInputOrder)
{
    Context declaration;
    declaration.functions.push_back({
        .locations = {range(0, 12)},
        .name = "::calculate",
        .parameters = {createParam("value", "int")},
        .doc = createDoc("Calculates a result"),
    });
    Context definition;
    definition.functions.push_back({
        .locations = {range(50, 80)},
        .name = "::calculate",
        .returnType = "int",
        .parameters = {createParam("input", "int")},
    });

    for (auto const& inputs : {
             std::vector<Context>{declaration, definition},
             std::vector<Context>{definition, declaration},
         }) {
        auto const merged = ContextMerger::merge(inputs).value();
        ASSERT_EQ(merged.functions.size(), 1);
        EXPECT_EQ(merged.functions.front().returnType, "int");
        ASSERT_TRUE(merged.functions.front().doc.has_value());
        EXPECT_EQ(merged.functions.front().doc->brief, "Calculates a result");
        EXPECT_EQ(merged.functions.front().locations.size(), 2);
    }
}

TEST_F(ContextMergerTest, DistinguishesNestedTemplateParameterShapes)
{
    TemplateParameter first{.kind = "template", .templateParams = {{.kind = "type"}}};
    TemplateParameter second{
        .kind = "template",
        .templateParams = {{.kind = "non-type", .type = "int"}},
    };
    EXPECT_FALSE(callable_identity::hasSameTemplateShape({first}, {second}));

    Context source;
    Function typeTemplate{.name = "::make", .templateParams = {first}};
    typeTemplate.qualifiers.isTemplate = true;
    Function valueTemplate{.name = "::make", .templateParams = {second}};
    valueTemplate.qualifiers.isTemplate = true;
    source.functions = {typeTemplate, valueTemplate};
    auto const merged = ContextMerger::merge({source}).value();
    EXPECT_EQ(merged.functions.size(), 2);
}

TEST_F(ContextMergerTest, MergeMemberFunctions)
{
    Context ctx1;
    MemberFunction const mfA1{
        .locations = {range(0, 10)},
        .name = "methodA",
        .className = "::MyClass",
        .returnType = "",  // No return type
        .parameters = {createParam("a", "int")},
        .templateParams = {},
        .isConstructor = false,
        .isDestructor = false,
        .isStatic = false,
        .isConst = false,
        .isVirtual = false,
        .isOverride = false,
        .isPureVirtual = false,
        .doc = std::nullopt,
    };
    MemberFunction const mfB1{
        .locations = {range(20, 30)},
        .name = "methodB",
        .className = "::MyClass",
        .returnType = "void",
        .parameters = {},
        .templateParams = {createTemplateParam("T1")},
        .isConstructor = false,
        .isDestructor = false,
        .isStatic = true,  // isStatic=true
        .isConst = false,
        .isVirtual = false,
        .isOverride = false,
        .isPureVirtual = false,
        .doc = createDoc("Doc B ctx1"),
    };
    MemberFunction const mfC1{
        .locations = {range(40, 50)},
        .name = "methodC",
        .className = "::MyClass",
        .returnType = "void",
        .parameters = {},
        .templateParams = {},
        .isConstructor = false,
        .isDestructor = false,
        .isStatic = false,
        .isConst = true,  // isConst=true
        .isVirtual = false,
        .isOverride = false,
        .isPureVirtual = false,
        .doc = std::nullopt,
    };
    ctx1.memberFunctions.push_back(mfA1);
    ctx1.memberFunctions.push_back(mfB1);
    ctx1.memberFunctions.push_back(mfC1);

    Context ctx2;
    MemberFunction const mfA2{
        .locations = {range(5, 15)},
        .name = "methodA",
        .className = "::MyClass",
        .returnType = "int",  // Has return type
        .parameters = {createParam("a", "int")},
        .templateParams = {createTemplateParam("T")},
        .isConstructor = false,
        .isDestructor = false,
        .isStatic = false,
        .isConst = false,
        .isVirtual = true,  // isVirtual=true
        .isOverride = false,
        .isPureVirtual = false,
        .doc = createDoc("Doc A ctx2"),
    };
    MemberFunction const mfD1{
        .locations = {range(60, 70)},
        .name = "methodA",
        .className = "::OtherClass",  // Same name, diff class
        .returnType = "void",
        .parameters = {createParam("a", "int")},
        .templateParams = {},
    };
    MemberFunction const mfC2{
        .locations = {range(80, 90)},
        .name = "methodC",
        .className = "::MyClass",
        .returnType = "void",
        .parameters = {createParam("x", "int")},  // Overload, not const
        .templateParams = {},
    };
    ctx2.memberFunctions.push_back(mfA2);
    ctx2.memberFunctions.push_back(mfD1);
    ctx2.memberFunctions.push_back(mfC2);

    std::vector<Context> const contexts = {ctx1, ctx2};
    Context merged = ContextMerger::merge(contexts).value();

    ASSERT_EQ(merged.memberFunctions.size(), 5);  // A, B, C const, C non-const, D

    auto const mfA = std::ranges::find_if(merged.memberFunctions, [](auto const& f) {
        return f.className == "::MyClass" && f.name == "methodA";
    });
    ASSERT_NE(mfA, merged.memberFunctions.end());
    EXPECT_TRUE(mfA->doc.has_value());
    EXPECT_EQ(mfA->doc->brief, "Doc A ctx2");
    ASSERT_EQ(mfA->templateParams.size(), 1);
    EXPECT_EQ(mfA->templateParams[0].name, "T");
    EXPECT_EQ(mfA->returnType, "int");
    EXPECT_FALSE(mfA->isStatic);
    EXPECT_TRUE(mfA->isVirtual);
    EXPECT_FALSE(mfA->isConst);
    ASSERT_EQ(mfA->locations.size(), 2);
    EXPECT_EQ(mfA->locations[0].start.byte, 0);
    EXPECT_EQ(mfA->locations[0].end.byte, 10);
    EXPECT_EQ(mfA->locations[1].start.byte, 5);
    EXPECT_EQ(mfA->locations[1].end.byte, 15);

    auto const mfB = std::ranges::find_if(merged.memberFunctions, [](auto const& f) {
        return f.className == "::MyClass" && f.name == "methodB";
    });
    ASSERT_NE(mfB, merged.memberFunctions.end());
    EXPECT_TRUE(mfB->doc.has_value());
    EXPECT_EQ(mfB->doc->brief, "Doc B ctx1");
    ASSERT_EQ(mfB->templateParams.size(), 1);
    EXPECT_EQ(mfB->templateParams[0].name, "T1");
    EXPECT_EQ(mfB->returnType, "void");
    EXPECT_TRUE(mfB->isStatic);  // Flag from ctx1
    EXPECT_FALSE(mfB->isVirtual);
    EXPECT_FALSE(mfB->isConst);
    EXPECT_EQ(mfB->locations.front().start.byte, 20);
    EXPECT_EQ(mfB->locations.front().end.byte, 30);

    auto const mfCConst = std::ranges::find_if(merged.memberFunctions, [](auto const& f) {
        return f.className == "::MyClass" && f.name == "methodC" && f.isConst;
    });
    ASSERT_NE(mfCConst, merged.memberFunctions.end());
    EXPECT_FALSE(mfCConst->doc.has_value());
    EXPECT_TRUE(mfCConst->templateParams.empty());
    EXPECT_EQ(mfCConst->returnType, "void");
    EXPECT_FALSE(mfCConst->isStatic);
    EXPECT_FALSE(mfCConst->isVirtual);
    EXPECT_TRUE(mfCConst->isConst);  // Flag from ctx1
    EXPECT_EQ(mfCConst->locations.front().start.byte, 40);
    EXPECT_EQ(mfCConst->locations.front().end.byte, 50);

    auto const mfCNonconst = std::ranges::find_if(merged.memberFunctions, [](auto const& f) {
        return f.className == "::MyClass" && f.name == "methodC" && !f.isConst;
    });
    ASSERT_NE(mfCNonconst, merged.memberFunctions.end());
    EXPECT_FALSE(mfCNonconst->doc.has_value());
    EXPECT_TRUE(mfCNonconst->templateParams.empty());
    EXPECT_EQ(mfCNonconst->returnType, "void");
    EXPECT_FALSE(mfCNonconst->isStatic);
    EXPECT_FALSE(mfCNonconst->isVirtual);
    EXPECT_FALSE(mfCNonconst->isConst);  // From ctx2
    EXPECT_EQ(mfCNonconst->locations.front().start.byte, 80);
    EXPECT_EQ(mfCNonconst->locations.front().end.byte, 90);

    auto const mfD = std::ranges::find_if(merged.memberFunctions, [](auto const& f) {
        return f.className == "::OtherClass" && f.name == "methodA";
    });
    ASSERT_NE(mfD, merged.memberFunctions.end());
    EXPECT_FALSE(mfD->doc.has_value());
    EXPECT_TRUE(mfD->templateParams.empty());
    EXPECT_EQ(mfD->returnType, "void");
    EXPECT_FALSE(mfD->isStatic);
    EXPECT_FALSE(mfD->isVirtual);
    EXPECT_FALSE(mfD->isConst);
    EXPECT_EQ(mfD->locations.front().start.byte, 60);
    EXPECT_EQ(mfD->locations.front().end.byte, 70);
}

TEST_F(ContextMergerTest, MergeMemberFunctionFlags)
{
    Context ctx1;
    MemberFunction const mf1{
        .locations = {range(0, 10)},
        .name = "method",
        .className = "::MyClass",
        .returnType = "void",
        .parameters = {},
        .templateParams = {},
        .isStatic = true,  // static
        .doc = std::nullopt,
    };
    ctx1.memberFunctions.push_back(mf1);

    Context ctx2;
    MemberFunction const mf2{
        .locations = {range(5, 15)},
        .name = "method",
        .className = "::MyClass",
        .returnType = "void",
        .parameters = {},
        .templateParams = {},
        .isVirtual = true,  // virtual
        .doc = std::nullopt,
    };
    ctx2.memberFunctions.push_back(mf2);

    Context ctx3;
    MemberFunction const mf3{
        .locations = {range(8, 18)},
        .name = "method",
        .className = "::MyClass",
        .returnType = "void",
        .parameters = {},
        .templateParams = {},
        .isConst = true,  // const
        .doc = std::nullopt,
    };
    ctx3.memberFunctions.push_back(mf3);

    Context ctx4;
    MemberFunction const mf4{
        .locations = {range(12, 22)},
        .name = "method",
        .className = "::MyClass",
        .returnType = "void",
        .parameters = {},
        .templateParams = {},
        .isOverride = true,  // override
        .doc = std::nullopt,
    };
    ctx4.memberFunctions.push_back(mf4);

    Context ctx5;
    MemberFunction const mf5{
        .locations = {range(15, 25)},
        .name = "method",
        .className = "::MyClass",
        .returnType = "void",
        .parameters = {},
        .templateParams = {},
        .isPureVirtual = true,  // pure virtual
        .doc = std::nullopt,
    };
    ctx5.memberFunctions.push_back(mf5);

    std::vector<Context> contexts = {ctx1, ctx2, ctx3, ctx4, ctx5};
    Context merged = ContextMerger::merge(contexts).value();

    // Exclude const version for now to test merging of non-const flags
    contexts = {ctx1, ctx2, ctx4, ctx5};
    merged = ContextMerger::merge(contexts).value();
    ASSERT_EQ(merged.memberFunctions.size(), 1);

    auto method = merged.memberFunctions[0];
    EXPECT_TRUE(method.isStatic);       // Merged from ctx1
    EXPECT_TRUE(method.isVirtual);      // Merged from ctx2
    EXPECT_FALSE(method.isConst);       // Not present in these contexts
    EXPECT_TRUE(method.isOverride);     // Merged from ctx4
    EXPECT_TRUE(method.isPureVirtual);  // Merged from ctx5
    ASSERT_EQ(method.locations.size(), 4);
    EXPECT_EQ(method.locations[0].start.byte, 0);
    EXPECT_EQ(method.locations[0].end.byte, 10);
    EXPECT_EQ(method.locations[1].start.byte, 5);
    EXPECT_EQ(method.locations[1].end.byte, 15);
    EXPECT_EQ(method.locations[2].start.byte, 12);
    EXPECT_EQ(method.locations[2].end.byte, 22);
    EXPECT_EQ(method.locations[3].start.byte, 15);
    EXPECT_EQ(method.locations[3].end.byte, 25);

    // Now add the const version back
    contexts = {ctx1, ctx2, ctx3, ctx4, ctx5};
    merged = ContextMerger::merge(contexts).value();
    ASSERT_EQ(merged.memberFunctions.size(), 2);  // Non-const and const versions

    auto const methodNonconst = std::ranges::find_if(merged.memberFunctions, [](auto const& f) { return !f.isConst; });
    ASSERT_NE(methodNonconst, merged.memberFunctions.end());
    EXPECT_TRUE(methodNonconst->isStatic);
    EXPECT_TRUE(methodNonconst->isVirtual);
    EXPECT_FALSE(methodNonconst->isConst);
    EXPECT_TRUE(methodNonconst->isOverride);
    EXPECT_TRUE(methodNonconst->isPureVirtual);
    EXPECT_EQ(methodNonconst->locations.front().start.byte, 0);
    EXPECT_EQ(methodNonconst->locations.front().end.byte, 10);

    auto const methodConst = std::ranges::find_if(merged.memberFunctions, [](auto const& f) { return f.isConst; });
    ASSERT_NE(methodConst, merged.memberFunctions.end());
    EXPECT_FALSE(methodConst->isStatic);  // Flags are not merged across const/non-const signatures
    EXPECT_FALSE(methodConst->isVirtual);
    EXPECT_TRUE(methodConst->isConst);  // From ctx3
    EXPECT_FALSE(methodConst->isOverride);
    EXPECT_FALSE(methodConst->isPureVirtual);
    EXPECT_EQ(methodConst->locations.front().start.byte, 8);
    EXPECT_EQ(methodConst->locations.front().end.byte, 18);
}

TEST_F(ContextMergerTest, MergeComments)
{
    Context ctx1;
    ctx1.comments.push_back({.location = range(1, 10), .text = "Comment 1", .is_assigned = false});
    ctx1.comments.push_back({.location = range(5, 15), .text = "Comment 2", .is_assigned = true});

    Context ctx2;
    ctx2.comments.push_back({.location = range(10, 20), .text = "Comment 3", .is_assigned = false});

    std::vector<Context> const contexts = {ctx1, ctx2};
    Context merged = ContextMerger::merge(contexts).value();

    ASSERT_EQ(merged.comments.size(), 3);
    EXPECT_EQ(merged.comments[0].text, "Comment 1");
    EXPECT_EQ(merged.comments[1].text, "Comment 2");
    EXPECT_EQ(merged.comments[2].text, "Comment 3");
}

TEST_F(ContextMergerTest, MergeMultipleContexts)
{
    Context ctx1;
    ctx1.namespaces.push_back({.locations = {range(0, 10)}, .name = "::ns1"});
    ctx1.classes.push_back({.locations = {range(11, 20)}, .name = "::ClassA"});

    Context ctx2;
    ctx2.namespaces.push_back({.locations = {range(5, 15)}, .name = "::ns1", .doc = createDoc("Doc ns1 ctx2")});
    ctx2.structs.push_back({.locations = {range(30, 40)}, .name = "::StructB"});

    Context ctx3;
    ctx3.classes.push_back({.locations = {range(15, 25)}, .name = "::ClassA", .doc = createDoc("Doc ClassA ctx3")});
    ctx3.functions.push_back({.locations = {range(50, 60)}, .name = "::func1", .returnType = "void"});

    std::vector<Context> const contexts = {ctx1, ctx2, ctx3};
    Context merged = ContextMerger::merge(contexts).value();

    ASSERT_EQ(merged.namespaces.size(), 1);
    ASSERT_EQ(merged.classes.size(), 1);
    ASSERT_EQ(merged.structs.size(), 1);
    ASSERT_EQ(merged.functions.size(), 1);

    auto ns1 = merged.namespaces[0];
    EXPECT_EQ(ns1.name, "::ns1");
    EXPECT_TRUE(ns1.doc.has_value());
    EXPECT_EQ(ns1.doc->brief.value(), "Doc ns1 ctx2");  // Doc from ctx2 merged over empty doc from ctx1
    ASSERT_EQ(ns1.locations.size(), 2);
    EXPECT_EQ(ns1.locations[0].start.byte, 0);
    EXPECT_EQ(ns1.locations[0].end.byte, 10);
    EXPECT_EQ(ns1.locations[1].start.byte, 5);
    EXPECT_EQ(ns1.locations[1].end.byte, 15);

    auto classA = merged.classes[0];
    EXPECT_EQ(classA.name, "::ClassA");
    EXPECT_TRUE(classA.doc.has_value());
    EXPECT_EQ(classA.doc->brief.value(), "Doc ClassA ctx3");  // Doc from ctx3 merged over empty doc from ctx1
    ASSERT_EQ(classA.locations.size(), 2);
    EXPECT_EQ(classA.locations[0].start.byte, 11);
    EXPECT_EQ(classA.locations[0].end.byte, 20);
    EXPECT_EQ(classA.locations[1].start.byte, 15);
    EXPECT_EQ(classA.locations[1].end.byte, 25);

    EXPECT_EQ(merged.structs[0].name, "::StructB");
    EXPECT_EQ(merged.functions[0].name, "::func1");
}

namespace {

Context
scanned(std::string_view source, std::string const& path)
{
    auto context = parse::extractContext(SourceText{std::string(source)}, path, DocumentationResolution::Deferred);
    EXPECT_TRUE(context.has_value()) << context.error();

    return context.value_or(Context{});
}

std::vector<Function const*>
functionsNamed(Context const& context, std::string_view name)
{
    std::vector<Function const*> result;
    for (auto const& function : context.functions) {
        if (function.name == name)
            result.push_back(&function);
    }

    return result;
}

}  // namespace

TEST_F(ContextMergerTest, ScanOrderDoesNotChangeTheMergedModel)
{
    auto const header = scanned(
        R"CPP(
namespace api {
/** @brief A widget. */
struct Widget {
    struct Part {};
    friend bool operator==(Part const&, Part const&);
};
/**
 * @brief Reads a value.
 * @param value The value
 * @param strict Whether to reject unknown input
 * @return The value
 */
int read(int value, bool strict = false);
}
)CPP",
        "/root/api/widget.hpp"
    );
    auto const source = scanned(
        R"CPP(
namespace api {
int read(int value, bool strict) { return strict ? 0 : value; }
bool operator==(Widget::Part const&, Widget::Part const&) { return true; }
}
)CPP",
        "/root/api/widget.cpp"
    );
    auto const other =
        scanned("namespace api { /** @brief Another widget. */ struct Gadget {}; }", "/root/api/gadget.hpp");

    std::vector<Context> inputs = {header, source, other};
    std::ranges::sort(inputs, {}, &Context::sourcePath);
    std::optional<std::string> first;
    do {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        inja::json const json = *merged;
        if (first.has_value()) {
            EXPECT_EQ(json.dump(), *first);
        } else {
            first = json.dump();
        }

        auto const reads = functionsNamed(*merged, "::api::read");
        ASSERT_EQ(reads.size(), 1);
        ASSERT_EQ(reads[0]->parameters.size(), 2);
        EXPECT_EQ(reads[0]->parameters[1].defaultValue, "false");
    } while (std::ranges::next_permutation(inputs, {}, &Context::sourcePath).found);
}

TEST_F(ContextMergerTest, HiddenFriendsUseTheirRecordsNestedTypes)
{
    auto const header = scanned(
        R"CPP(
namespace views {
struct First { struct Iterator {}; friend bool operator==(Iterator const&, Iterator const&); };
struct Second { struct Iterator {}; friend bool operator==(Iterator const&, Iterator const&); };
}
)CPP",
        "/root/views.hpp"
    );
    auto const source = scanned(
        "namespace views { bool operator==(First::Iterator const&, First::Iterator const&) { return true; } }",
        "/root/views.cpp"
    );

    auto const merged = ContextMerger::merge({header, source});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    auto const comparisons = functionsNamed(*merged, "::views::operator==");
    ASSERT_EQ(comparisons.size(), 2);
    auto const locations = comparisons[0]->locations.size() + comparisons[1]->locations.size();
    EXPECT_EQ(locations, 3);
    EXPECT_TRUE(std::ranges::any_of(comparisons, [](Function const* function) {
        return function->locations.size() == 2 && function->identityKey.contains("::views::First::Iterator");
    }));
}

TEST_F(ContextMergerTest, SpecializationsThatDifferOnlyInReturnTypeStaySeparate)
{
    auto const header = scanned(
        R"CPP(
#include <optional>
#include <string>
namespace codec {
struct Account {};
struct Seed {};
template <class T> std::optional<T> parse(std::string const& text);
template <> std::optional<Account> parse(std::string const& text);
template <> std::optional<Seed> parse(std::string const& text);
}
)CPP",
        "/root/codec.hpp"
    );

    auto const merged = ContextMerger::merge({header});
    ASSERT_TRUE(merged.has_value()) << merged.error();
    EXPECT_EQ(functionsNamed(*merged, "::codec::parse").size(), 3);
}

TEST_F(ContextMergerTest, DuplicateDocumentationPrefersTheHeaderAndIsReported)
{
    auto const header = scanned("/** @brief From the header. */\nvoid run();\n", "/root/lib/run.hpp");
    auto const source = scanned("/** @brief From the source. */\nvoid run() {}\n", "/root/lib/run.cpp");

    for (auto const& inputs : {std::vector{header, source}, std::vector{source, header}}) {
        auto const merged = ContextMerger::merge(inputs);
        ASSERT_TRUE(merged.has_value()) << merged.error();
        auto const runs = functionsNamed(*merged, "::run");
        ASSERT_EQ(runs.size(), 1);
        ASSERT_TRUE(runs[0]->doc.has_value());
        EXPECT_EQ(runs[0]->doc->brief, "From the header.");
        ASSERT_EQ(runs[0]->doc->duplicateLocations.size(), 1);
        EXPECT_EQ(runs[0]->doc->duplicateLocations[0].file, "/root/lib/run.cpp");

        inja::json const json = *merged;
        auto const& diagnostics = json.at("documentationDiagnostics");
        ASSERT_EQ(diagnostics.size(), 1);
        EXPECT_TRUE(diagnostics[0].at("message").get<std::string>().starts_with("Duplicate documentation"));
        EXPECT_EQ(diagnostics[0].at("location").at("file"), "/root/lib/run.cpp");
    }
}

TEST_F(ContextMergerTest, ResolvesIncludesToScannedFiles)
{
    auto const merged = ContextMerger::merge({
        scanned(
            R"CPP(#include "util.hpp"
#include <lib/api.hpp>
#include "../shared/common.hpp"
#include "config.hpp"
#include "tie.hpp"
#include <vector>
)CPP",
            "/root/app/main.cpp"
        ),
        scanned("int util;", "/root/app/util.hpp"),
        scanned("int api;", "/root/include/lib/api.hpp"),
        scanned("int common;", "/root/shared/common.hpp"),
        scanned("int near;", "/root/app/detail/config.hpp"),
        scanned("int far;", "/root/other/config.hpp"),
        scanned("int first;", "/root/x/tie.hpp"),
        scanned("int second;", "/root/y/tie.hpp"),
    });
    ASSERT_TRUE(merged.has_value()) << merged.error();

    auto const main = std::ranges::find(merged->files, std::string("/root/app/main.cpp"), &FileInfo::name);
    ASSERT_NE(main, merged->files.end());
    auto const resolved =
        main->includes | std::views::transform(&IncludeDirective::resolved) | std::ranges::to<std::vector>();
    std::vector<std::optional<std::string>> const expected{
        "/root/app/util.hpp",
        "/root/include/lib/api.hpp",
        "/root/shared/common.hpp",
        "/root/app/detail/config.hpp",
        std::nullopt,
        std::nullopt,
    };
    EXPECT_EQ(resolved, expected);
}

TEST(IncludeFileIndexTest, ResolvesNearestSuffixWithoutGuessingAtTies)
{
    std::vector<FileInfo> const files{
        {.name = "/root/a/detail/config.hpp"},
        {.name = "/root/b/detail/config.hpp"},
        {.name = "/root/x/tie.hpp"},
        {.name = "/root/y/tie.hpp"},
        {.name = "/root/a/detail/config.hpp"},
    };
    includes::detail::FileIndex const index(files);
    EXPECT_EQ(index.exact("/root/a/detail/config.hpp"), 0);
    EXPECT_EQ(index.closest("detail/config.hpp", "/root/a/main.cpp"), 0);
    EXPECT_EQ(index.closest("tie.hpp", "/root/app/main.cpp"), std::nullopt);
    EXPECT_EQ(index.closest("missing.hpp", "/root/a/main.cpp"), std::nullopt);
}

TEST(RecordOwnersTest, ResolvesOnlyScannedOwners)
{
    Context const context;
    type_identity::TypeNormalizer const types(context);
    detail::RecordNames const records{"::api::Box"};
    detail::RecordOwners const owners(records, types);
    EXPECT_EQ(owners.recordOf("::api::Box", {}), "::api::Box");
    EXPECT_EQ(owners.recordOf("::api::Missing", {}), std::nullopt);
}

}  // namespace vibe::testing
