"""Check local links and fragments in a generated Vibe site."""

import sys
import json
import re
from collections import Counter
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urldefrag


class Links(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = set()
        self.targets = []

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if "id" in attrs:
            self.ids.add(attrs["id"])
        if tag in ("a", "link", "img", "script"):
            target = attrs.get("href", attrs.get("src"))
            if target:
                self.targets.append(target)


def main(root, expect_call_contexts=False, expect_inheritance_details=False, expect_constructor_links=False, expect_usage_details=False, expect_test_callers=False):
    pages = {}
    for file in root.rglob("*.html"):
        parser = Links()
        parser.feed(file.read_text(errors="replace"))
        pages[file.resolve()] = parser

    missing = Counter()
    for file, page in pages.items():
        for link in page.targets:
            if link.startswith(("https:", "http:", "mailto:", "data:", "javascript:")):
                continue
            path, fragment = urldefrag(unquote(link))
            target = (file.parent / path).resolve() if path else file
            if not target.is_file():
                missing[(str(file.relative_to(root.resolve())), link, "file")] += 1
            elif fragment and (target not in pages or fragment not in pages[target].ids):
                missing[(str(file.relative_to(root.resolve())), link, "fragment")] += 1

    search_index = root / "search-index.js"
    if search_index.exists():
        for match in re.finditer(r'url:("(?:\\.|[^"\\])*")', search_index.read_text()):
            link = json.loads(match.group(1))
            path, fragment = urldefrag(link)
            target = (root / path).resolve()
            if not target.is_file():
                missing[("search-index.js", link, "file")] += 1
            elif fragment and (target not in pages or fragment not in pages[target].ids):
                missing[("search-index.js", link, "fragment")] += 1

    graph_data = root / "function-paths-data.js"
    if graph_data.exists():
        graph_text = graph_data.read_text()
        sites = re.findall(
            r'url:("(?:\\.|[^"\\])*"),conditional:(true|false),inLoop:(true|false)',
            graph_text,
        )
        if expect_constructor_links and not (
            re.search(r'source:"function:[0-9a-z_-]+",target:"member:::Maker:[0-9a-z_-]+"', graph_text)
            and re.search(r'source:"member:::Maker:[0-9a-z_-]+",target:"function:[0-9a-z_-]+"', graph_text)
        ):
            missing[("function-paths-data.js", "constructor caller and callee", "data")] += 1
        if expect_test_callers:
            test_nodes = re.findall(
                r'id:"(function:[0-9a-z_-]+)",label:"RouteGraph\.(FirstCaller|SecondCaller)",name:"[^"]+",url:"([^"]+)"',
                graph_text,
            )
            if (
                {name for _, name, _ in test_nodes} != {"FirstCaller", "SecondCaller"}
                or len({url for _, _, url in test_nodes}) != 2
                or any(not url.startswith("sources/") for _, _, url in test_nodes)
                or any(not re.search(rf'source:"{node}",target:"function:[0-9a-z_-]+"', graph_text) for node, _, _ in test_nodes)
            ):
                missing[("function-paths-data.js", "distinct test callers and source links", "data")] += 1
        if expect_call_contexts and (
            len(sites) < 3
            or not any(conditional == "true" for _, conditional, _ in sites)
            or not any(loop == "true" for _, _, loop in sites)
            or not any(conditional == "false" for _, conditional, _ in sites)
        ):
            missing[("function-paths-data.js", "call-site contexts", "data")] += 1
        for encoded, _, _ in sites:
            link = json.loads(encoded)
            if not link:
                continue
            path, fragment = urldefrag(link)
            target = (root / path).resolve()
            if not target.is_file():
                missing[("function-paths-data.js", link, "file")] += 1
            elif fragment and (target not in pages or fragment not in pages[target].ids):
                missing[("function-paths-data.js", link, "fragment")] += 1

    inheritance_data = root / "relationships-data.js"
    if inheritance_data.exists():
        links = re.findall(
            r'isVirtual:(true|false),type:("(?:\\.|[^"\\])*"),url:("(?:\\.|[^"\\])*")',
            inheritance_data.read_text(),
        )
        if expect_inheritance_details and not any(
            virtual == "true" and json.loads(spelling) and json.loads(encoded)
            for virtual, spelling, encoded in links
        ):
            missing[("relationships-data.js", "virtual inheritance details", "data")] += 1
        for _, _, encoded in links:
            link = json.loads(encoded)
            if not link:
                continue
            path, fragment = urldefrag(link)
            target = (root / path).resolve()
            if not target.is_file():
                missing[("relationships-data.js", link, "file")] += 1
            elif fragment and (target not in pages or fragment not in pages[target].ids):
                missing[("relationships-data.js", link, "fragment")] += 1

    usage_data = root / "usage-data.js"
    if usage_data.exists():
        usage_text = usage_data.read_text()
        if expect_usage_details and not re.search(
            r'source:"::Holder",target:"::Api",reasons:\[\{text:"Field .*?".*?\{text:"Parameter .*?"',
            usage_text,
        ):
            missing[("usage-data.js", "field and parameter reasons", "data")] += 1
        for encoded in re.findall(r'reasons:\[.*?\]\}\},', usage_text):
            for match in re.finditer(r'url:("(?:\\.|[^"\\])*")', encoded):
                link = json.loads(match.group(1))
                if not link:
                    continue
                path, fragment = urldefrag(link)
                target = (root / path).resolve()
                if not target.is_file():
                    missing[("usage-data.js", link, "file")] += 1
                elif fragment and (target not in pages or fragment not in pages[target].ids):
                    missing[("usage-data.js", link, "fragment")] += 1

    for (file, link, reason), count in missing.most_common():
        print(f"{file}: {reason} missing: {link} ({count})")
    print(f"Checked {len(pages)} HTML pages; {sum(missing.values())} broken local links")
    return bool(missing)


if __name__ == "__main__":
    sys.exit(
        main(
            Path(sys.argv[1] if len(sys.argv) > 1 else "output/showroom"),
            "--expect-call-contexts" in sys.argv[2:],
            "--expect-inheritance-details" in sys.argv[2:],
            "--expect-constructor-links" in sys.argv[2:],
            "--expect-usage-details" in sys.argv[2:],
            "--expect-test-callers" in sys.argv[2:],
        )
    )
