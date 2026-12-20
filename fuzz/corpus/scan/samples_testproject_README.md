# Vibe documentation sample

This small C++20 library is a showcase for the documentation Vibe can read and
publish. Open the [API tour](tour.md) to follow the examples, or browse the
generated class, namespace, function, and file listings.

![A value flowing through the sample API](assets/flow.svg)

The source is intentionally compact so each declaration and its comment can be
read together. It builds without external dependencies.

Build and run the sample from the repository root. Enter `nix develop .#clang`
first if you are using the repository's Nix toolchain:

```sh
cmake -S samples/testproject -B output/testproject-build -GNinja
cmake --build output/testproject-build
output/testproject-build/sample_demo
```

## Feature map

| Documentation feature                                                  | Example                                                                         |
| ---------------------------------------------------------------------- | ------------------------------------------------------------------------------- |
| Brief, detailed, brief-only, and undocumented descriptors              | `sample::Counter`, `sample::showcase::BriefOnly`, `Pair`, `undocumented`        |
| Parameters, returns, conditions, exceptions, notes, warnings, versions | `sample::Counter::addOrThrow`, `sample::require_positive`                       |
| Code blocks, references, anchors, copied documentation                 | `sample::Counter`, `sample::Readable::value`, `sample::require_positive_legacy` |
| Template parameters, constraints, alias templates, specializations     | `sample::showcase::Arithmetic`, `Pointer`, `ValueType`                          |
| Nested namespaces, classes, structs, unions, anonymous unions          | `sample::showcase::nested`, `Widget`, `Pair`, `Payload`, `Packet`               |
| Inheritance, friends, public/protected/private members, bit-fields     | `sample::showcase::Sized`, `Widget`, `Inspector`                                |
| Branching class hierarchies and abstract nodes                         | `sample::flow::Step`, `Adjustment`, `Plan`, `FixedPlan<N>`                      |
| Call graphs through workflows and counter operations                   | `sample::flow::runDemonstration`, `checkedApply`                                |
| Constrained parameter packs and fold expressions                       | `sample::flow::applySequence`                                                   |
| Non-type template arguments, requires folds, deduced returns           | `sample::meta::projectAndSum`, `ValueProjection`                                |
| Member groups, ref-qualified overloads, declarations and definitions   | `sample::showcase::Widget::value`, `sample::showcase::combine`                  |
| Scoped and unscoped enums, enumerators, aliases, typedefs, variables   | `include/showcase.hpp`                                                          |
| Object and function macros                                             | `SAMPLE_DEFAULT_LIMIT`, `SAMPLE_CLAMP`                                          |
| Modules and exported declarations                                      | `modules/showcase.cpp`                                                          |
| C++26 reflection, splicing, and expansion statements                   | `include/reflection_preview.hpp`                                                |
| Topic groups, authored pages, sections, snippets, includes, images     | `sample_showcase`, `guide.hpp`, `tour.md`, this README                          |
| GitHub-style Note, Tip, Important, Warning, and Caution alerts         | `tour.md`                                                                       |

The sample covers representative supported behavior. Vibe's broader
compatibility work is tracked in the repository roadmap.
The reflection preview header is scanned for documentation but is excluded
from the C++20 build until a suitable C++26 toolchain is available.

## Generate the site

Run from the Vibe repository root:

```sh
./build/vibe cast html-doc paths=samples/testproject root=samples/testproject \
  root_namespace=::sample readme=samples/testproject/README.md output=output/showroom
python3 tools/check_html_site.py output/showroom
```

The generated site starts at `output/showroom/index.html`.

## Check documented C++ examples

From the repository root, generate a compilation database and cast the checker:

```sh
cmake -S samples/testproject -B output/testproject-build -GNinja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
./build/vibe cast check-examples paths=samples/testproject/include:samples/testproject/src \
  compile_commands=output/testproject-build/compile_commands.json \
  output=output/testproject-examples
```

The checker compiles the marked examples into object files without linking or
running them. The sample covers a statement block, a complete `main`, and a
statement block in a source file that already defines `main`. The expected
summary includes `Checked 6 C++ example(s); 0 failed`.
