# Contributing to Vibe

Thanks for helping improve Vibe. Open an issue before a large change so we can agree on its scope.

## Development setup

The supported development environment is the Nix flake. From the repository root:

```sh
nix develop
cmake -B build -GNinja -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

See the [README](README.md#development) for compiler variants and the other development checks. Run `pre-commit install` once, then `pre-commit run --all-files` before opening a pull request.

## Tests and fixtures

Add a focused test for behavior changes. C++ tests live in `tests/`; Lua spell tests and their fixture inputs live there too. Keep fixture source small and put expected diagnostics next to the relevant line using the existing `// expect:` convention. When changing generated HTML or agent context, run the corresponding CTest suites, which also check the generated output.

When changing the doc comment extractor or the scanners, run the fuzz targets for a few minutes; see [`fuzz/README.md`](fuzz/README.md). A crash input becomes a regression test under `fuzz/regressions/`.

## Pull requests

Explain the behavior changed, why it matters, and how you checked it. Include any user-facing documentation changes. Keep project-specific conventions in `.spells/`; bundled spells should work on a C++ project without editing their source.

Lua local variables and functions use camelBack names. Keep existing spell arguments and serialized field names stable unless the change explicitly updates their interface.

## Releases

Push a `vX.Y.Z` tag to build and publish the multi-architecture Docker image as
`godexsoft/vibe:X.Y.Z` and `latest`, create a GitHub Release with notes from
conventional commits, and deploy the documentation site. Pushes to `main`
update the `dev` Docker image.

Beta (`vX.Y.Z-bN`) and release candidate (`vX.Y.Z-rcN`) tags create draft
GitHub Releases with release notes. They do not publish Docker images or update
the documentation site.

For a tagged Nix install to report the release version, opt into GitHub tag
lookup during evaluation:

```sh
VIBE_LOOKUP_RELEASE_TAG=1 nix run --impure github:godexsoft/vibe/v0.1.0 -- --version
```

The flake matches release tags to its commit through the GitHub tags API. A
plain, pure `nix run` remains revision-versioned. The lookup needs network
access and can be limited by GitHub's unauthenticated API rate limit.
