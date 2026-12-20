# Fuzz targets

Coverage-guided fuzzing for the parsers Vibe wrote itself. Tree-sitter, cmark, and nlohmann/json are fuzzed
upstream; these targets cover how Vibe reads their output and its own scanners.

| Target        | What it feeds                                                                           | Dictionary          |
| ------------- | --------------------------------------------------------------------------------------- | ------------------- |
| `doc_comment` | Comment text to the doc comment extractor, raw or wrapped as `/** */`, `///`, or `///<` | `dict/doxygen.dict` |
| `scan`        | A source file to `extractContext` under two names, then `ContextMerger::merge`          | `dict/cpp.dict`     |

A first input byte below the number of forms or file kinds selects one; any other input is used whole, so real
comments and source files work as seeds unchanged.

## Run

Fuzzing needs the clang shell:

```sh
cmake -B build-fuzz -GNinja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DENABLE_FUZZING=On
cmake --build build-fuzz --target vibe_fuzz_doc_comment vibe_fuzz_scan
mkdir -p build-fuzz/corpus/scan build-fuzz/artifacts/scan
./build-fuzz/vibe_fuzz_scan build-fuzz/corpus/scan fuzz/corpus/scan -dict=fuzz/dict/cpp.dict \
    -max_total_time=600 -artifact_prefix=build-fuzz/artifacts/scan/
```

The first directory collects new inputs; the seed directory stays unchanged. The build enables ASan and UBSan, and
an uncaught exception counts as a crash.

## CI

`.github/workflows/fuzz.yml` fuzzes each target for five minutes every Monday, or for a chosen time when started by
hand. It runs on Linux, where ASan also checks for leaks. The grown corpus carries over between runs in the Actions
cache, not in the repository, and crash inputs are uploaded as `fuzz-crash-<target>` artifacts.

## Regressions

Every build, including GCC and builds without `ENABLE_FUZZING`, replays `corpus/<target>` and
`regressions/<target>` through `ctest` (`fuzz_replay_<target>`). Without libFuzzer, each target links
`replay_main.cpp`, which runs saved inputs once. When fuzzing finds a crash, minimize it with
`-minimize_crash=1 -runs=10000 <artifact>`, fix the bug, and commit the minimized input under
`regressions/<target>/`.
