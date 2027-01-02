# Third-party notices

Vibe includes these third-party source files. Their full license texts travel with the source and the installed spells:

| Component           | Included file                                                                           | License text                                              |
| ------------------- | --------------------------------------------------------------------------------------- | --------------------------------------------------------- |
| Cytoscape.js 3.35.0 | `spells/templates/html_site/vendor/cytoscape-3.35.0.min.js`                             | `spells/templates/html_site/vendor/cytoscape-license.txt` |
| PrismJS 1.30.0      | `spells/templates/html_site/vendor/prism-cpp.min.js` and `prism-extra-languages.min.js` | `spells/templates/html_site/vendor/prism-license.txt`     |
| GitHub gemoji data  | `src/util/emoji_aliases.inc`                                                            | `src/util/gemoji-LICENSE`                                 |

## Pinned source dependencies

These sources are selected directly by `flake.nix` or `flake.lock`. Their upstream license texts are copied into `third_party/licenses/`, which CMake installs alongside this file. The C++ and Doxygen grammars and patched Tree-sitter runtime are compiled into Vibe. The C grammar is used to generate the C++ parser; the header-only libraries are used while compiling Vibe.

| Component                   | Pinned source                                                                                                                                         | License                        | Included text                                      |
| --------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------ | -------------------------------------------------- |
| strong_type v16             | [rollbear/strong_type](https://github.com/rollbear/strong_type/tree/v16)                                                                              | BSL-1.0                        | `third_party/licenses/strong_type-LICENSE`         |
| stdexec d82c170             | [NVIDIA/stdexec](https://github.com/NVIDIA/stdexec/tree/d82c1708ccd531a1053f263f78d1d56df4e30587)                                                     | Apache-2.0 WITH LLVM-exception | `third_party/licenses/stdexec-LICENSE.txt`         |
| libfn cc68914               | [libfn/functional](https://github.com/libfn/functional/tree/cc6891496068188dd3fe4400608bcc51770c566a)                                                 | ISC                            | `third_party/licenses/libfn-LICENSE.md`            |
| Tree-sitter C++ c009222     | [tree-sitter/tree-sitter-cpp](https://github.com/tree-sitter/tree-sitter-cpp/tree/c009222808634c1014f82438d4883753516a2c24)                           | MIT                            | `third_party/licenses/tree-sitter-cpp-LICENSE`     |
| Tree-sitter C v0.24.1       | [tree-sitter/tree-sitter-c](https://github.com/tree-sitter/tree-sitter-c/tree/v0.24.1)                                                                | MIT                            | `third_party/licenses/tree-sitter-c-LICENSE`       |
| Tree-sitter Doxygen 6069b18 | [tree-sitter-grammars/tree-sitter-doxygen](https://github.com/tree-sitter-grammars/tree-sitter-doxygen/tree/6069b1815b139080d6c562b5ff9ae2296cbc6602) | MIT                            | `third_party/licenses/tree-sitter-doxygen-LICENSE` |

The Tree-sitter C++ grammar carries Vibe's local patches in `nix/patches/tree-sitter-cpp/`. The runtime uses a local change to `MAX_VERSION_COUNT` in `flake.nix`.

## Other direct Nix dependencies

These versions and license identifiers come from the `nixpkgs` package metadata at the revision pinned by `flake.lock`. The table records direct build inputs; the container image's full runtime contents are listed under [Container image](#container-image).

| Component                   | Version | License      |
| --------------------------- | ------- | ------------ |
| Tree-sitter runtime and CLI | 0.27.1  | MIT          |
| argparse                    | 3.2     | MIT          |
| cmark                       | 0.31.2  | BSD-2-Clause |
| ftxui                       | 7.0.3   | MIT          |
| inja                        | 3.5.0   | MIT          |
| Lua                         | 5.4.9   | MIT          |
| nlohmann_json               | 3.12.0  | MIT          |
| sol2                        | 3.5.0   | MIT          |
| spdlog                      | 1.17.0  | MIT          |
| GoogleTest (tests only)     | 1.18.0  | BSD-3-Clause |

The C++ standard library comes from the toolchain: libstdc++ from GCC 16.2 on Linux (GPL-3.0-or-later with the GCC Runtime Library Exception) and libc++ from LLVM 23.1.5 on macOS (Apache-2.0 WITH LLVM-exception).

## Container image

`godexsoft/vibe:dev` contains Vibe, GNU coreutils, and bash as `/bin/sh`, which spells need for `io.popen` and `os.execute`. Its Nix store holds these runtime packages, with license identifiers from `nixpkgs` metadata:

| Package                         | Version | License                                                 |
| ------------------------------- | ------- | ------------------------------------------------------- |
| vibe                            | 0.2.0   | MIT                                                     |
| cmark                           | 0.31.2  | BSD-2-Clause                                            |
| Lua                             | 5.4.9   | MIT                                                     |
| spdlog                          | 1.17.0  | MIT                                                     |
| glibc                           | 2.44    | LGPL-2.0-or-later                                       |
| GCC runtime (libstdc++, libgcc) | 16.2.0  | GPL-3.0-or-later with the GCC Runtime Library Exception |
| GNU coreutils                   | 9.12    | GPL-3.0-or-later                                        |
| bash                            | 5.3p20  | GPL-3.0-or-later                                        |
| readline                        | 8.3p3   | GPL-3.0-or-later                                        |
| ncurses                         | 6.6     | MIT                                                     |
| acl                             | 2.4.0   | GPL-2.0-or-later                                        |
| attr                            | 2.6.0   | GPL-2.0-or-later                                        |
| GMP                             | 6.3.0   | LGPL-3.0-or-later AND GPL-2.0-or-later                  |
| libidn2                         | 2.3.8   | LGPL-3.0-or-later, GPL-2.0-or-later, GPL-3.0-or-later   |
| libunistring                    | 1.4.2   | LGPL-3.0-or-later                                       |

coreutils, bash, and readline are GPL-3.0-or-later programs, so distributing the image distributes them under that license's source and notice terms.

## Mutation testing tools

The `mutation` development shell builds Mull from source. It is not part of the Vibe package or the container image. `nix/mull/CMakeLists.txt` and the `Cargo.toml` files under `nix/mull/cargo/` replace upstream's Bazel build, and `nix/mull/cargo/Cargo.lock` is upstream's lockfile extended with those crates.

| Component      | Pinned source                                                                                               | License    | Included text                         |
| -------------- | ----------------------------------------------------------------------------------------------------------- | ---------- | ------------------------------------- |
| Mull 0.39.1    | [mull-project/mull](https://github.com/mull-project/mull/tree/0.39.1)                                       | Apache-2.0 | `third_party/licenses/mull-LICENSE`   |
| libirm dfaf966 | [mull-project/libirm](https://github.com/mull-project/libirm/tree/dfaf9660867bad1814b0cae8e38f251a106fe858) | Apache-2.0 | `third_party/licenses/libirm-LICENSE` |

Mull's plugin also links LLVM and Clang 23.1.5 (Apache-2.0 WITH LLVM-exception), libgit2 1.9.7 (GPL-2.0-only WITH GCC-exception-2.0), SQLite 3.54.0 (blessing), and zlib 1.4 (Zlib), and its Rust parts use the crates in `Cargo.lock`.
