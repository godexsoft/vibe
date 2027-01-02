# Cross-file context

This layer makes independently scanned files useful as a project model. [The cross-file Doxygen topic](../core/topics.hpp) is `vibe_context`.

`context_merger.*` combines per-file `Context` objects, joins declarations with definitions, and resolves member functions and record relationships. `callable_identity.hpp` and `type_identity.*` give signatures and types stable identities for matching. `specializations.*` handles template specialization relationships. `include_resolver.*` matches `#include` paths to scanned files. `scope_lookup.*` applies namespace aliases, using declarations and directives, inline namespaces, and source positions when expanding a written name. `symbol_resolver.*` and `documentation_resolver.*` find the target of documentation references, including copy directives. `declaration_comparison.*` tells whether two contexts declare and document the same. `declaration_digests.*` tells whether the declarations that the text of one file can refer to are the same.

Resolution must account for ambiguity and visibility; a matching spelling alone is insufficient. The merged model is consumed by documentation spells, renderers, and the analysis `Project`. Changes to lookup should be checked against both documentation reference resolution and code analysis, which share these identity and scope rules.
