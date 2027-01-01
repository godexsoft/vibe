# New C++ syntax in Vibe

Vibe uses the tree-sitter-cpp revision pinned in [`flake.nix`](../flake.nix).
The table records small `vibe.cpp.parse` probes against that revision on
2026-11-29. An error means tree-sitter recovered from the syntax; Vibe may
still show the source file, but its symbol and relationship data cannot be
trusted for that construct. A successful parse does not imply that Vibe
models the construct. This is a parser and documentation check, not a check of
compiler support.

| Feature                         | Probe                                               | Parser result | Documentation consequence                                                                                                                                    |
| ------------------------------- | --------------------------------------------------- | ------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| C++26 contracts                 | `int f(int x) pre(x > 0);` and `post(r: r > 0)`     | Error         | Preconditions and postconditions cannot be extracted.                                                                                                        |
| C++26 contract assertion        | `contract_assert(x > 0);`                           | No error      | Parsed as an ordinary call, so its contract meaning is not captured.                                                                                         |
| C++26 reflection                | `^^int` and `[:reflected:]`                         | No error      | The HTML site links directly spelled record reflections to their users and summarizes type and expression splices; generated declarations are not evaluated. |
| C++26 pack indexing             | `Ts...[0]`                                          | Error         | Pack indexed types cannot be represented reliably.                                                                                                           |
| C++26 binding packs             | `auto [first, ...rest] = value;` inside a template  | Error         | Pack bindings cannot be indexed.                                                                                                                             |
| C++26 expansion statements      | `template for (auto elem : {xs...})`                | No error      | The HTML site summarizes the input, binding, calls, and splices in the body; expanded declarations and call counts are not evaluated.                        |
| Proposed C++29 pattern matching | `match (x) { case 0 => return; case _ => return; }` | Error         | Match arms and their references cannot be indexed.                                                                                                           |

The C++26 spellings come from the adopted proposals for [contracts](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2025/p2900r14.pdf),
[reflection](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2025/p2996r13.html),
[pack indexing](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2023/p2662r3.pdf),
[binding packs](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2024/p1061r10.html), and
[expansion statements](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2025/p1306r5.html).
The `match` example comes from a [C++29 proposal](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/p2688r6.html),
whose syntax may change before C++29 is finalized.

Contracts should be tackled first: update or extend the tree-sitter grammar,
then add contract nodes to Vibe's function and statement model, and finally
render them separately from `@throws` tags and ordinary function calls.
