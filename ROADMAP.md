# Roadmap

Vibe aims to be the tool a C++ project reaches for when it wants linters and documentation
that fit its own rules: small Lua spells over a model of the code, instead of compiler plugins
or a fixed documentation generator. This page sketches where it is going. It is a direction,
not a schedule.

## Where Vibe is today

- Tree-sitter parsing of modern C++ into a model of namespaces, records, functions, enums,
  aliases, variables, concepts, macros, modules, files, and authored pages, with source ranges,
  documentation, inheritance, and call graphs.
- Symbol identity that does not depend on scan order: declarations, definitions, overloads,
  friends, and template specializations merge into the same symbols for any file order, and
  ambiguous references and duplicate documentation are reported rather than guessed.
- Doxygen-style comments in all common forms, with references, copied documentation, member
  groups, snippets, images, and Markdown pages.
- A Lua API for spells, including direct access to syntax trees and Tree-sitter queries.
- Bundled spells for linting, documentation audits, API change tracking, architecture rules, an
  HTML reference site, Doxygen-compatible XML, and context for coding agents.
- Flow-sensitive checks for use after move and unchecked `std::optional` access.
- A Nix package and a container image. CI runs clang-tidy, sanitizers, and coverage on
  pull requests; mutation testing (about 86% of mutants killed) runs nightly on the default branch.

## Next

- **Replacing Doxygen.** Cover the remaining commands and configuration that real projects use,
  report anything unsupported, and prove the switch on real projects with their documentation
  jobs running on Vibe alone.
- **Spell authoring.** Make spells easier to write, test, and share, and keep the Lua API and the
  context schema stable for them.

### Project API stability gate

Before removing the experimental label from `vibe.project`, fix the public method and result-field
contract, including unknown and ambiguous results and handle lifetimes. Keep regression coverage for
rule changes, policy changes, parallel queries, and foreign nodes. Exercise the documented queries on
representative C++ projects and preserve unknown answers when source-level analysis lacks evidence.
Changes to the stable contract then require compatibility notes in the changelog.

## First public release

Done:

- A README and guides written for someone trying Vibe for the first time.
- A Nix package prepared for `nix run` / `nix profile install`, and a published container image.

Remaining:

- A stable versioned release with a changelog.
- Published documentation and a reference site built by Vibe itself.

## After 0.1.0

- **Prebuilt binaries.** Publish Linux and macOS downloads alongside Nix and Docker packages.
- **Build-aware analysis.** Read the target translation unit's compilation database entry, including
  include paths and `-D` definitions, and evaluate common conditional directives and simple macro
  expansions. Preserve explicit unknown results for unsupported preprocessing and C++ semantics.
  Project include discovery already reads include roots from a compilation database; this work would
  apply build settings to the semantic model itself.

The bundled spells are project-neutral, and Vibe's own checks live in `.spells/`. The
pre-commit hooks, contribution guide, security policy, and source notices are in place.
