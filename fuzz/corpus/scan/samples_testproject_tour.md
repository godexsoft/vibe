# API tour

This page demonstrates standalone Markdown pages and ordinary local links.

The [sample API](include/sample.hpp) defines a documented namespace, a concept,
an enum with documented values, a type alias, a macro, free functions, and a
class with documented members. The [implementation](src/sample.cpp) provides
source locations for declarations and definitions.

## GitHub-style alerts

> [!NOTE] Note
> The source links point to the scanned declarations and definitions.

> [!TIP]
> Open the hierarchy to find nested types. The search box also finds fields.
>
> The keyboard can reach every link in the hierarchy.

> [!IMPORTANT]
>
> Public members are shown by default. Use the visibility control to see all members.

> [!WARNING]
> A generated site reflects the source files included in the scan:
>
> - Add each public header to the input path.
> - Include its implementation if source links should show definitions.

> [!CAUTION]
> The module fixture is for documentation and is not linked into the demo program.

> An ordinary blockquote remains an ordinary blockquote.

The [showcase header](include/showcase.hpp) adds short and long record
descriptions, nested namespaces, templates and specializations, access levels,
unions, member groups, and ref-qualified overloads. The [module fixture](modules/showcase.cpp)
exercises the module listing. Its C++20 module syntax is scanned for the site;
the executable builds from the ordinary library sources.

## Explore the workflow

The [workflow API](include/flow.hpp) adds two branching class hierarchies.
`Step` branches through `Adjustment` to `Increase` and `Amplify`, while `Reset`
is a direct child. `Plan` branches into a class template, `FixedPlan<N>`, and
the runtime `DynamicPlan`. Open their class pages and follow the hierarchy link
to compare the branches and abstract nodes.

The [workflow implementation](src/flow.cpp) connects those types to the counter
API. Open the call graphs on `flow::checkedApply` and
`flow::runDemonstration`; the latter also exercises a constrained function
template with a parameter pack and fold expression.

The [tuple algorithm](include/meta.hpp) goes further: `meta::projectAndSum`
accepts a heterogeneous tuple only when a projection can convert every element
to a counter value. Its size limit is a non-type template argument, and its
`auto` return type contains both the projected array and a fold-computed sum.

The [C++26 preview](include/reflection_preview.hpp) shows `reflection::visitMembers`
using `^^T`, type and expression splices, and `template for` to visit reflected
data members. `reflection::visitTuple` shows an expansion over a tuple without
reflection. `reflection::pairInfo` reflects a concrete record, so the generated
`showcase::Pair` page links back to it under **Reflected by**. These declarations
appear in the generated docs but are excluded from the C++20 sample build.

## Explore exceptions

`Counter::addOrThrow` turns the counter's two rejection statuses into
`std::invalid_argument` and `std::out_of_range`. Its class page shows both
documented exceptions together, with descriptions and source links. The
example in [the API header](include/sample.hpp) is compiled by the example
checker without being run.

## Cross references

See [the project overview](README.md) and the [example program](src/sample.cpp).

## Documentation features

The comments in `include/sample.hpp` demonstrate briefs, detailed descriptions,
parameters, template parameters, returns, notes, warnings, preconditions,
postconditions, deprecation, examples, source snippets, references, anchors,
and copied documentation. `guide.hpp` contains authored `@page` pages and
sections. The generated API pages also show inheritance, nested types, fields,
enumerators, and source links.
