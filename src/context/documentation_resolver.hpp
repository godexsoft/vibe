#pragma once

#include <string_view>

namespace vibe {

struct Context;

/**
 * @brief Calls a visitor with every document in a context and the scope its references resolve in.
 *
 * @tparam ContextType Context or Context const
 * @tparam Visitor A callable taking a Document and a std::string_view scope
 * @param context The context to visit
 * @param visit The visitor
 */
template <typename ContextType, typename Visitor>
void
visitDocumentation(ContextType& context, Visitor visit)
{
    static constexpr auto kScopeSeparator = "::";

    auto visitEntity = [&](auto& entity, std::string_view scope) {
        if (entity.doc.has_value())
            visit(*entity.doc, scope);
    };
    auto const visitEntities = [&](auto& entities, bool ownScope = false) {
        for (auto& entity : entities) {
            std::string_view const name(entity.name);
            auto const delimiter = name.rfind(kScopeSeparator);
            std::string_view scope;
            if (ownScope) {
                scope = name;
            } else if (delimiter != std::string_view::npos) {
                scope = name.substr(0, delimiter);
            }

            visitEntity(entity, scope);
        }
    };
    auto const visitRecords = [&](auto& records) {
        for (auto& record : records) {
            visitEntity(record, record.name);
            for (auto& relationship : record.record.friends)
                visitEntity(relationship, record.name);
        }
    };

    visitEntities(context.namespaces, true);
    visitRecords(context.classes);
    visitRecords(context.structs);
    visitRecords(context.unions);
    visitEntities(context.concepts);
    visitEntities(context.typeAliases);
    visitEntities(context.variables);
    visitEntities(context.functions);
    visitEntities(context.files);
    visitEntities(context.macros);
    visitEntities(context.modules);

    // Some visitors modify page documentation.
    // NOLINTNEXTLINE(misc-const-correctness)
    for (auto& page : context.pages)
        visit(page.doc, page.scope);

    for (auto& member : context.memberFunctions)
        visitEntity(member, member.className);

    for (auto& definition : context.enums) {
        visitEntity(definition, definition.name);
        for (auto& enumerator : definition.enumerators)
            visitEntity(enumerator, definition.name);
    }
}

/**
 * @brief Attaches explicit documentation and resolves references, copies, includes, and subpages.
 *
 * Unresolved items keep a diagnostic. Resolution can run again after contexts are merged.
 *
 * @param context The context to resolve
 */
void
resolveDocumentation(Context& context);

}  // namespace vibe
