# Publishing with Znai

[Znai](https://testingisdocumenting.org/znai/) builds documentation sites from
Markdown. Its `:include-doxygen-doc:` family of directives pulls API signatures and
descriptions from Doxygen's XML output. The `xml-doc` spell writes that XML
from Vibe's own parse, so a Znai site can be built without running Doxygen.

The XML follows Doxygen's conventions closely enough for Znai to select overloads
by their parameter types. Doxygen spells types in its own way, for example
`Type< Arg > const &` with links on documented names, and Znai's selectors depend
on that spelling.

## Requirements

- A built `vibe` (see the [README](../README.md)).
- Znai. Its distribution is a zip on Maven Central; unpack it and put its `dist/`
  directory on `PATH`:

  ```sh
  curl -LO https://repo.maven.apache.org/maven2/org/testingisdocumenting/znai/znai-dist/1.91/znai-dist-1.91-znai.zip
  unzip znai-dist-1.91-znai.zip -d znai && export PATH="$PWD/znai/dist:$PATH"
  ```

- A Java runtime for Znai. JDK 21 works; under Nix, prefix Znai commands with
  `nix shell nixpkgs#jdk21 -c`.

## Workflow

### 1. Generate the XML

```sh
./build/vibe cast xml-doc paths=path/to/include output=build/doc-lookup/xml
```

| Argument     | Meaning                                                   | Default         |
| ------------ | --------------------------------------------------------- | --------------- |
| `paths`      | `:`-separated source directories or files                 | `src`           |
| `output`     | Directory for `index.xml` and the compound files          | `output/xml`    |
| `predefined` | `;`-separated macros to expand, as Doxygen's `PREDEFINED` | none            |
| `strip`      | `:`-separated path prefixes removed from locations        | the input paths |

To run it from the documented project instead, for example in its build scripts,
name the Vibe checkout before `cast`. The paths stay relative to the current
directory:

```sh
../vibe/build/vibe ../vibe cast xml-doc paths=include output=build/doc-lookup/xml
```

If the project's Doxygen configuration predefines macros that shape declarations,
pass the same definitions so the XML carries what readers should see. A macro
with parameters substitutes them; `...` is available as `__VA_ARGS__`:

```sh
./build/vibe cast xml-doc paths=include output=build/doc-lookup/xml \
    'predefined=DEDUCED_RETURN(x)=decltype(auto);API_EXPORT='
```

### 2. Point Znai at it

Znai finds the XML through `doxygen.json` in the documentation source directory.
Its `indexPath` is resolved against each Znai lookup path:

```json
{
  "indexPath": "xml/index.xml"
}
```

With that setting, the lookup path is the directory that contains `xml/`, not
`xml/` itself.

### 3. Build the site

```sh
znai --source docs --deploy build/site --doc-id '""' --lookup-paths build/doc-lookup
```

`--doc-id` prefixes every internal URL; `""` deploys the site at the root of
`build/site`. To serve it locally:

```sh
cd build/site && python3 -m http.server 8000
```

Znai stops at the first directive it cannot satisfy. The error names the member
and lists the overloads the XML offers, for example
`can't find member fn::pack::append with args: <...> available args: ...`.

## Writing selectors

A page selects an overload by its parameter types:

```markdown
:include-doxygen-doc: fn::pack::operator== { args: "pack const &" }
```

Znai joins the parts of each parameter type with spaces, one part per linked name
and one per run of plain text. It compares the result with commas and spaces
normalized. A selector is therefore written in Doxygen's spelling:

- template arguments are spaced inside the brackets: `::std::in_place_type_t< T >`;
- a name that links to a documented record is followed by a space:
  `copack < Tx... > const &`;
- qualifiers follow the type: `T const &`.

The spell links a name when it resolves, from the member's scope, to a documented
class, struct, union, or member type alias. It leaves alias templates, concepts,
namespaces, and template parameters unlinked, as Doxygen does. Names brought in by
a using-declaration are not linked.

## Example: libfn

[libfn](https://github.com/libfn/functional) publishes its reference with Znai.
Its CMake build stages the headers with the inline ABI namespace removed and lays
out the Znai source tree. Its `export_docs` target regenerates the XML with
Doxygen, so run Znai directly instead. From a libfn checkout next to Vibe:

```sh
# Stage the headers and the Znai source tree. Configuring requires Doxygen and
# Znai to be installed, but these targets run neither.
cmake -S . -B build-docs -G Ninja -DLIBFN_DOCS=ON -DLIBFN_TESTS=ON
ninja -C build-docs docs_stage_include docs_stage_source

# Generate the XML with the macro libfn's Doxygen configuration predefines.
../vibe/build/vibe ../vibe cast xml-doc paths=build-docs/docs_include \
    output=build-docs/vibe/xml 'predefined=DEDUCED_RETURN(x)=decltype(auto)'

# Check the XML against the pages, then build the site.
python3 scripts/doxygen_signatures.py check --xml build-docs/vibe/xml --docs docs/reference
python3 scripts/check_docs_coverage.py --xml build-docs/vibe/xml --docs docs
znai --source build-docs/docs_source --deploy build-docs/site --doc-id '""' \
    --lookup-paths build-docs/vibe
python3 scripts/fix_site_urls.py build-docs/site
```

Znai builds the whole site, every overload selector on the pages resolves, and the
coverage check passes. The signature check still reports listings that record what
Doxygen 1.12 left out of its XML: `constexpr` on variables and some operators,
initializers such as `= {}`, and some trailing return types. The XML carries these,
so the listings are the part to update.
