#include "parse/detail/scope_manager.hpp"

#include <gtest/gtest.h>

namespace vibe::testing {

using detail::ScopeManager;

class ScopeManagerTest : public ::testing::Test {
protected:
    ScopeManager manager_;
};

TEST_F(ScopeManagerTest, PushAndPopScope)
{
    manager_.pushScope(ScopeManager::ScopeType::Namespace, "test", 0, 100);

    EXPECT_EQ(manager_.scopes().size(), 1);

    auto const& scopes = manager_.scopes();
    EXPECT_EQ(scopes[0].type, ScopeManager::ScopeType::Namespace);
    EXPECT_EQ(scopes[0].name, "test");
    EXPECT_EQ(scopes[0].start, 0);
    EXPECT_EQ(scopes[0].end, 100);

    manager_.popScope();
    EXPECT_TRUE(manager_.scopes().empty());
}

TEST_F(ScopeManagerTest, ExitScopesIfNeeded)
{
    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns1", 0, 50);
    manager_.pushScope(ScopeManager::ScopeType::Class, "Class1", 10, 40);
    manager_.pushScope(ScopeManager::ScopeType::Struct, "Struct1", 15, 30);

    EXPECT_EQ(manager_.scopes().size(), 3);

    // Current position before any scope ends
    manager_.exitScopesIfNeeded(20);
    EXPECT_EQ(manager_.scopes().size(), 3);

    // Position after innermost scope ends
    manager_.exitScopesIfNeeded(35);
    EXPECT_EQ(manager_.scopes().size(), 2);

    // Position after second scope ends
    manager_.exitScopesIfNeeded(45);
    EXPECT_EQ(manager_.scopes().size(), 1);

    // Position after all scopes end
    manager_.exitScopesIfNeeded(60);
    EXPECT_TRUE(manager_.scopes().empty());
}

TEST_F(ScopeManagerTest, GetQualifiedName)
{
    EXPECT_EQ(manager_.getQualifiedName("Test"), "::Test");

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns1", 0, 100);
    EXPECT_EQ(manager_.getQualifiedName("Test"), "::ns1");

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns2", 10, 90);
    EXPECT_EQ(manager_.getQualifiedName("Test"), "::ns1::ns2");

    manager_.pushScope(ScopeManager::ScopeType::Class, "Class1", 20, 80);
    EXPECT_EQ(manager_.getQualifiedName("Test"), "::ns1::ns2::Class1");

    manager_.pushScope(ScopeManager::ScopeType::Class, "Inner", 30, 70);
    EXPECT_EQ(manager_.getQualifiedName("Test"), "::ns1::ns2::Class1::Inner");
}

TEST_F(ScopeManagerTest, GetCurrentNamespace)
{
    EXPECT_EQ(manager_.getCurrentNamespace(), "");

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns1", 0, 100);
    EXPECT_EQ(manager_.getCurrentNamespace(), "ns1");

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns2", 10, 90);
    EXPECT_EQ(manager_.getCurrentNamespace(), "ns1::ns2");

    manager_.pushScope(ScopeManager::ScopeType::Class, "Class1", 40, 50);
    EXPECT_EQ(manager_.getCurrentNamespace(), "ns1::ns2");

    manager_.popScope();

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns3", 30, 60);
    EXPECT_EQ(manager_.getCurrentNamespace(), "ns1::ns2::ns3");

    manager_.popScope();
    EXPECT_EQ(manager_.getCurrentNamespace(), "ns1::ns2");

    manager_.popScope();
    EXPECT_EQ(manager_.getCurrentNamespace(), "ns1");
}

TEST_F(ScopeManagerTest, GetQualifiedCurrentNamespace)
{
    EXPECT_EQ(manager_.getQualifiedCurrentNamespace(), "");

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns1", 0, 100);
    EXPECT_EQ(manager_.getQualifiedCurrentNamespace(), "::ns1");

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns2", 10, 90);
    EXPECT_EQ(manager_.getQualifiedCurrentNamespace(), "::ns1::ns2");
}

TEST_F(ScopeManagerTest, GetCurrentClass)
{
    EXPECT_FALSE(manager_.getCurrentClass().has_value());

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns1", 0, 100);
    EXPECT_FALSE(manager_.getCurrentClass().has_value());

    manager_.pushScope(ScopeManager::ScopeType::Class, "Class1", 10, 90);
    ASSERT_TRUE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(*manager_.getCurrentClass(), "Class1");

    manager_.pushScope(ScopeManager::ScopeType::Class, "Inner", 20, 80);
    ASSERT_TRUE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(*manager_.getCurrentClass(), "Inner");

    manager_.popScope();
    ASSERT_TRUE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(*manager_.getCurrentClass(), "Class1");
}

TEST_F(ScopeManagerTest, IsInsideClassOrStruct)
{
    EXPECT_FALSE(manager_.isInsideClassOrStruct());

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns1", 0, 100);
    EXPECT_FALSE(manager_.isInsideClassOrStruct());

    manager_.pushScope(ScopeManager::ScopeType::Class, "Class1", 10, 90);
    EXPECT_TRUE(manager_.isInsideClassOrStruct());

    manager_.popScope();
    manager_.pushScope(ScopeManager::ScopeType::Struct, "Struct1", 10, 90);
    EXPECT_TRUE(manager_.isInsideClassOrStruct());

    manager_.popScope();
    manager_.pushScope(ScopeManager::ScopeType::Enum, "Enum1", 10, 90);
    EXPECT_FALSE(manager_.isInsideClassOrStruct());
}

class ComplexScopeTest : public ScopeManagerTest {};

TEST_F(ComplexScopeTest, ComplexNestedScopes)
{
    // Build a complex scope hierarchy
    // namespace outer { namespace inner { class Base { struct Nested {}; }; } }

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "outer", 0, 500);
    manager_.pushScope(ScopeManager::ScopeType::Namespace, "inner", 50, 450);
    manager_.pushScope(ScopeManager::ScopeType::Class, "Base", 100, 400);
    manager_.pushScope(ScopeManager::ScopeType::Struct, "Nested", 150, 350);

    EXPECT_EQ(manager_.scopes().size(), 4);

    ASSERT_TRUE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(*manager_.getCurrentClass(), "Nested");

    EXPECT_EQ(manager_.getCurrentNamespace(), "outer::inner");

    EXPECT_EQ(manager_.getQualifiedCurrentNamespace(), "::outer::inner");

    EXPECT_EQ(manager_.getQualifiedName("Method"), "::outer::inner::Base::Nested");

    manager_.exitScopesIfNeeded(375);  // After Nested ends
    EXPECT_EQ(manager_.scopes().size(), 3);
    ASSERT_TRUE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(*manager_.getCurrentClass(), "Base");

    manager_.exitScopesIfNeeded(425);  // After Base ends
    EXPECT_EQ(manager_.scopes().size(), 2);
    EXPECT_FALSE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(manager_.getCurrentNamespace(), "outer::inner");

    manager_.exitScopesIfNeeded(475);  // After inner namespace ends
    EXPECT_EQ(manager_.scopes().size(), 1);
    EXPECT_EQ(manager_.getCurrentNamespace(), "outer");

    manager_.exitScopesIfNeeded(525);  // After outer namespace ends
    EXPECT_TRUE(manager_.scopes().empty());
    EXPECT_EQ(manager_.getCurrentNamespace(), "");
}

TEST_F(ComplexScopeTest, ConsecutiveScopesOfSameType)
{
    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns1", 0, 100);
    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns2", 10, 90);
    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns3", 20, 80);

    EXPECT_EQ(manager_.getCurrentNamespace(), "ns1::ns2::ns3");

    manager_.pushScope(ScopeManager::ScopeType::Class, "Outer", 30, 70);
    manager_.pushScope(ScopeManager::ScopeType::Class, "Middle", 40, 60);
    manager_.pushScope(ScopeManager::ScopeType::Class, "Inner", 45, 55);

    EXPECT_EQ(manager_.getQualifiedName("Method"), "::ns1::ns2::ns3::Outer::Middle::Inner");
    ASSERT_TRUE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(*manager_.getCurrentClass(), "Inner");

    // Exit inner class
    manager_.exitScopesIfNeeded(57);
    ASSERT_TRUE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(*manager_.getCurrentClass(), "Middle");

    // Exit to namespace level
    manager_.exitScopesIfNeeded(75);
    EXPECT_FALSE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(manager_.getCurrentNamespace(), "ns1::ns2::ns3");
}

TEST_F(ComplexScopeTest, MixedScopeTypes)
{
    // namespace ns1 { class A { enum E {}; struct B {}; } }

    manager_.pushScope(ScopeManager::ScopeType::Namespace, "ns1", 0, 100);
    manager_.pushScope(ScopeManager::ScopeType::Class, "A", 10, 90);
    manager_.pushScope(ScopeManager::ScopeType::Enum, "E", 20, 30);

    // Inside enum
    EXPECT_TRUE(manager_.isInsideClassOrStruct());
    ASSERT_TRUE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(*manager_.getCurrentClass(), "A");  // Enum doesn't count as a "class"

    // Exit enum, enter struct
    manager_.exitScopesIfNeeded(35);
    manager_.pushScope(ScopeManager::ScopeType::Struct, "B", 40, 80);

    EXPECT_TRUE(manager_.isInsideClassOrStruct());
    ASSERT_TRUE(manager_.getCurrentClass().has_value());
    EXPECT_EQ(*manager_.getCurrentClass(), "B");

    EXPECT_EQ(manager_.getQualifiedName("Method"), "::ns1::A::B");

    // Exit all scopes at once
    manager_.exitScopesIfNeeded(110);
    EXPECT_TRUE(manager_.scopes().empty());
}

class ScopeManagerEdgeCaseTest : public ScopeManagerTest {};

TEST_F(ScopeManagerEdgeCaseTest, EmptyScopeOperations)
{
    // Pop on empty stack should be safe
    manager_.popScope();
    EXPECT_TRUE(manager_.scopes().empty());

    EXPECT_FALSE(manager_.getCurrentClass().has_value());

    EXPECT_EQ(manager_.getCurrentNamespace(), "");

    EXPECT_EQ(manager_.getQualifiedCurrentNamespace(), "");
}

TEST_F(ScopeManagerEdgeCaseTest, ZeroLengthScopes)
{
    manager_.pushScope(ScopeManager::ScopeType::Namespace, "empty", 10, 10);

    EXPECT_EQ(manager_.scopes().size(), 1);

    // Exit at exact position
    manager_.exitScopesIfNeeded(10);
    EXPECT_TRUE(manager_.scopes().empty());
}

}  // namespace vibe::testing
