# tree-sitter-cpp patches

`flake.nix` applies these patches, in order, to the pinned tree-sitter-cpp
(`c009222`, upstream `master` as of 2026-09-17) and regenerates the parser. Each patch
changes `grammar.js` and adds a corpus test in `test/corpus/vibe-*.txt`; the Nix build
runs `tree-sitter test` over upstream's corpus and these tests. Every prefix of the series
generates and passes its tests, so the patches can be applied or proposed one at a time.

With these patches and the runtime change below, Vibe's `src` and `tests` and a large
external C++ project (2,013 files) parse without an error or missing node.

## C++ that upstream does not parse

| Patch | Construct                                                                                        | Upstream   |
| ----- | ------------------------------------------------------------------------------------------------ | ---------- |
| 0001  | `void f(T x = {})`                                                                               | issue #381 |
| 0002  | `enum E { A [[deprecated]] = 1 };`                                                               | PR #354    |
| 0003  | `template class X<int>;`                                                                         |            |
| 0004  | `void f() = delete;` outside a class; `friend auto operator==(…) = default;`                     |            |
| 0005  | `using typename B::Key;`, `using Ts::operator()...;`, `using A::f, B::f;`                        |            |
| 0006  | `int x : 1 {0};` (the width must be a literal or parenthesized)                                  |            |
| 0007  | `[cb{std::move(c)}] {}`                                                                          |            |
| 0008  | `if (int x = {g()})`                                                                             |            |
| 0009  | `[](int p) __attribute__((…)) {}`                                                                |            |
| 0010  | `typename T::value_type{}`, `decltype(v){}`                                                      |            |
| 0011  | `auto const& c(g.config());`, `T* const p(make());`; `T& x(g.c());` used to become an expression |            |
| 0012  | `S{.a{1, 2}}`                                                                                    | PR #369    |
| 0013  | `[[nodiscard]] friend bool f(A);`                                                                |            |
| 0014  | `using F = R (C::*)(int);`, `int C::*`                                                           |            |
| 0019  | `[&] __attribute__((…)) {}`                                                                      |            |
| 0020  | `if (x) [[maybe_unused]] auto p = f();`                                                          |            |
| 0022  | `operator()(a, b);`, `typename T::category()`, `x.operator T()`, `f(T const* = nullptr)`         |            |
| 0023  | `[[nodiscard]] constexpr auto friend operator==(…)`                                              |            |

## Preprocessor use

A grammar cannot expand macros, so these patches accept the common shapes of macro use
instead of reporting errors:

| Patch | Construct                                                                                                                               |
| ----- | --------------------------------------------------------------------------------------------------------------------------------------- |
| 0015  | `#define X A(1) /* note */ \` continued on the next line; upstream ended the macro at the comment and parsed the rest as code, silently |
| 0016  | `#include`, `#define`, `#undef`, `#pragma` between the elements of braced lists and enum bodies (X-macro headers)                       |
| 0017  | `NAME(args)` without `;` at namespace, class, block and enum scope (X-macro lists, statement macros)                                    |
| 0018  | gmock's `MOCK_METHOD(void, f, (Path const&), (const, override))`                                                                        |
| 0021  | `#if`/`#else`/`#endif` inside an expression or list, read as if both branches were present                                              |
| 0024  | `(0 +\n#include "count.macro"\n)`, an include whose text is the operand                                                                 |
| 0025  | `[[noreturn]] NO_SANITIZE inline void f()`, a macro between an attribute and a storage class                                            |
| 0026  | `#ifndef NDEBUG\n if (x)\n#endif\n {…}`, a block whose `#endif` falls inside a statement                                                |

These favour a parse over an error. The macro rules only apply where nothing else parses
(negative dynamic precedence), and structured `#if` blocks keep their shape wherever they
are valid.

Patch 0011 changes one upstream expectation: inside a function, `c * d(5);` is now a
declaration of a pointer `d`, following the C++ rule that what can be a declaration is
one. Patch 0004 corrects upstream's tree for a defaulted friend. Patch 0027 removes
upstream conflicts the earlier patches made unnecessary.

## Runtime

Nested qualified templates closed with `>>`, such as
`std::pair<std::vector<std::shared_ptr<T>>, int>`, fail with the stock runtime (issue
#192): every `<` forks the parser, and with the default limit of 6 simultaneous parse
versions the correct one is pruned. `flake.nix` builds the tree-sitter C runtime
(`tree_sitter_runtime`) with a limit of 16, which parses these at the same speed.

Known parses that are not errors but are still wrong: `S::S() = default;` at namespace
scope is an assignment expression, and `[[attr]] Type static f()` reads `Type` as a macro.

## Changing a patch

```sh
git clone https://github.com/tree-sitter/tree-sitter-cpp && cd tree-sitter-cpp
git checkout c009222808634c1014f82438d4883753516a2c24
git clone --depth 1 --branch v0.24.1 https://github.com/tree-sitter/tree-sitter-c ../tree-sitter-c
mkdir -p node_modules && ln -s ../../tree-sitter-c node_modules/tree-sitter-c
git am /path/to/vibe/nix/patches/tree-sitter-cpp/*.patch
# edit grammar.js, add a test to test/corpus/vibe-<topic>.txt, then:
tree-sitter generate --js-runtime native && tree-sitter test
git commit -- grammar.js test/corpus
git format-patch c009222..HEAD --zero-commit --no-signature --no-stat -o /path/to/vibe/nix/patches/tree-sitter-cpp -- grammar.js test/corpus
```

Commit only `grammar.js` and `test/corpus`; the build regenerates `src/`. The `tree-sitter`
CLI parses with the stock runtime, so it still reports the `>>` errors above; check real
code with a parser linked against the patched runtime. Record a test's expected tree from
`tree-sitter parse` output; `tree-sitter test --update` rewrites the formatting of every
corpus file. After the patches change, an existing CMake build directory keeps the old
grammar until you run `cmake -U 'TREE_SITTER*' <build-dir>` in the updated dev shell.
Drop a patch once upstream has an equivalent fix.
