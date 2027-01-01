# Output and templates

This layer presents a resolved `Context` to output producers. [The rendering Doxygen topic](../core/topics.hpp) is `vibe_render`; `vibe_templates` covers the template engine.

`serialization.*` converts model entities to JSON and defines keys shared with output consumers. `context_schema.hpp` and `json_value.hpp` support that representation. `template_engine.*` wraps Inja, registers Vibe callbacks, and can cache parsed template files. `finding.hpp` is what a spell found in a source file, `fixit.hpp` the edits it proposes, and `finding_report.*` decides how both look, as text or as JSON. `html_escape.*` handles HTML output, while `errors.hpp` describes rendering failures. HTML and LLM layouts live under `spells/templates/`; `spells/xml-doc.lua` writes XML directly.

Serialization is an API boundary: when a model field changes, update its JSON shape deliberately and check the Lua bindings and templates that read it. Keep document generation policy in spells and templates; this directory supplies the common conversion and rendering tools.
