(() => {
  const root = new URL(".", document.currentScript.src);
  for (const link of document.querySelectorAll("[data-relationship-link]")) {
    link.href = new URL(
      `relationships.html#${encodeURIComponent(link.dataset.recordName)}`,
      root,
    ).href;
  }
  for (const link of document.querySelectorAll("[data-usage-link]")) {
    link.href = new URL(
      `usage.html#${encodeURIComponent(link.dataset.recordName)}`,
      root,
    ).href;
  }
  for (const link of document.querySelectorAll("[data-function-path-link]")) {
    link.href = new URL(
      `function-paths.html#${encodeURIComponent(link.dataset.functionId)}`,
      root,
    ).href;
  }
  for (const link of document.querySelectorAll("[data-namespace-map-link]")) {
    link.href = new URL(
      `namespace-map.html#${encodeURIComponent(link.dataset.namespaceName)}`,
      root,
    ).href;
  }
})();

(() => {
  const nav = document.querySelector("nav");
  const entries = window.VIBE_SEARCH_INDEX;
  if (!nav || !Array.isArray(entries)) return;

  const root = new URL(".", document.currentScript.src);
  const indexLink = document.createElement("a");
  indexLink.href = new URL("indexes.html", root).href;
  indexLink.textContent = "A–Z";
  nav.append(indexLink);
  const topicsLink = document.createElement("a");
  topicsLink.href = new URL("topics.html", root).href;
  topicsLink.textContent = "Topics";
  nav.append(topicsLink);
  for (const [label, page] of [
    ["Class use", "usage.html"],
    ["Call paths", "function-paths.html"],
  ]) {
    const link = document.createElement("a");
    link.href = new URL(page, root).href;
    link.textContent = label;
    nav.append(link);
  }
  const search = document.createElement("div");
  search.className = "site-search";
  search.setAttribute("role", "search");
  const input = document.createElement("input");
  input.type = "search";
  input.placeholder = "Search documentation";
  input.setAttribute("aria-label", "Search documentation");
  input.setAttribute("autocomplete", "off");
  input.setAttribute("aria-expanded", "false");
  const results = document.createElement("div");
  results.className = "search-results";
  results.hidden = true;
  search.append(input, results);
  nav.append(search);

  const indexed = entries.map((entry) => ({
    ...entry,
    query: entry.name.toLocaleLowerCase(),
    short: entry.short.toLocaleLowerCase(),
  }));
  let matches = [];
  let selected = -1;

  function close() {
    results.hidden = true;
    input.setAttribute("aria-expanded", "false");
    matches = [];
    selected = -1;
  }

  function select(index) {
    selected = index;
    for (const [position, link] of results.querySelectorAll("a").entries()) {
      link.classList.toggle("selected", position === index);
      if (position === index) link.scrollIntoView({ block: "nearest" });
    }
  }

  function update() {
    const query = input.value.trim().toLocaleLowerCase();
    results.replaceChildren();
    if (!query) {
      close();
      return;
    }
    matches = indexed
      .filter((entry) => entry.query.includes(query))
      .sort((a, b) => {
        const score = (entry) =>
          entry.short === query
            ? 0
            : entry.short.startsWith(query)
              ? 1
              : entry.query.startsWith(query)
                ? 2
                : 3;
        return score(a) - score(b) || a.name.localeCompare(b.name);
      })
      .slice(0, 30);
    if (!matches.length) {
      const empty = document.createElement("p");
      empty.className = "search-empty";
      empty.textContent = "No matching documentation";
      results.append(empty);
    }
    for (const entry of matches) {
      const link = document.createElement("a");
      link.href = new URL(entry.url, root).href;
      const content = document.createElement("span");
      content.className = "search-result-main";
      const name = document.createElement("span");
      name.textContent = entry.name;
      content.append(name);
      if (entry.detail) {
        const detail = document.createElement("small");
        detail.textContent = entry.detail;
        content.append(detail);
      }
      link.append(content, window.vibeKindIcon(entry.kind));
      results.append(link);
    }
    results.hidden = false;
    input.setAttribute("aria-expanded", "true");
    selected = -1;
  }

  input.addEventListener("input", update);
  input.addEventListener("keydown", (event) => {
    if (event.key === "Escape") {
      close();
      input.blur();
    } else if (event.key === "ArrowDown" && matches.length) {
      event.preventDefault();
      select((selected + 1) % matches.length);
    } else if (event.key === "ArrowUp" && matches.length) {
      event.preventDefault();
      select((selected - 1 + matches.length) % matches.length);
    } else if (event.key === "Enter" && matches.length) {
      event.preventDefault();
      window.location.href = new URL(
        matches[selected < 0 ? 0 : selected].url,
        root,
      ).href;
    }
  });
  document.addEventListener("pointerdown", (event) => {
    if (!search.contains(event.target)) close();
  });
  document.addEventListener("keydown", (event) => {
    if (
      event.key === "/" &&
      document.activeElement !== input &&
      !["INPUT", "TEXTAREA"].includes(document.activeElement?.tagName)
    ) {
      event.preventDefault();
      input.focus();
    }
  });
})();

(() => {
  const main = document.querySelector("main");
  const heading = main?.querySelector("h1");
  if (!heading) return;
  const entries = window.VIBE_SEARCH_INDEX || [];
  const root = new URL(".", document.currentScript.src);
  const path = decodeURIComponent(
    location.pathname.slice(root.pathname.length),
  );
  function shortName(name) {
    let depth = 0;
    let separator = -1;
    for (let index = 0; index < name.length - 1; ++index) {
      if (name[index] === "<") ++depth;
      else if (name[index] === ">") --depth;
      else if (depth === 0 && name.slice(index, index + 2) === "::") {
        separator = index++;
      }
    }
    return separator < 0 ? name : name.slice(separator + 2);
  }
  if (path !== "index.html") {
    const categories = {
      classes: "Classes",
      namespaces: "Namespaces",
      concepts: "Concepts",
      pages: "Pages",
      files: "Files",
      functions: "Functions",
      variables: "Variables",
      aliases: "Type aliases",
      enums: "Enumerations",
      macros: "Macros",
      modules: "Modules",
      topics: "Topics",
    };
    const categoryByKind = {
      class: "classes",
      struct: "classes",
      union: "classes",
      namespace: "namespaces",
      concept: "concepts",
      page: "pages",
      file: "files",
      topic: "topics",
      function: "functions",
      variable: "variables",
      alias: "aliases",
      enum: "enums",
      macro: "macros",
      module: "modules",
    };
    const entry = entries.find((item) => item.url === path);
    const category =
      path === "indexes.html"
        ? "indexes"
        : path.startsWith("sources/")
          ? "files"
          : categoryByKind[entry?.kind] ||
            path.split("-")[0].replace(/\.html$/, "");
    const crumbs = [["Home", "index.html"]];
    if (categories[category])
      crumbs.push([categories[category], `${category}.html`]);
    else if (category === "indexes")
      crumbs.push(["A–Z indexes", "indexes.html"]);

    const name = entry?.name || heading.textContent.trim();
    if (["classes", "namespaces", "concepts"].includes(category) && entry) {
      let depth = 0;
      const scopes = [];
      for (let index = 0; index < name.length - 1; ++index) {
        if (name[index] === "<") ++depth;
        else if (name[index] === ">") --depth;
        else if (depth === 0 && name.slice(index, index + 2) === "::") {
          if (index > 0) scopes.push(name.slice(0, index));
          ++index;
        }
      }
      for (const scope of scopes) {
        const parent = entries.find(
          (item) =>
            item.name === scope &&
            ["namespace", "class", "struct", "union"].includes(item.kind),
        );
        if (parent) crumbs.push([shortName(scope), parent.url]);
      }
    }
    if (path.startsWith("sources/")) {
      const file = entries.find(
        (item) => item.kind === "file" && item.name === name,
      );
      if (file) crumbs.push([name, file.url]);
      crumbs.push(["Source", null]);
    } else if (path.endsWith("-index.html")) {
      crumbs.push(["A–Z", null]);
    } else if (
      [
        "usage.html",
        "function-paths.html",
        "relationships.html",
        "namespace-map.html",
      ].includes(path)
    ) {
      crumbs.push([name, null]);
    } else if (path !== `${category}.html` && path !== "indexes.html") {
      crumbs.push([shortName(name), null]);
    }
    const trail = document.createElement("div");
    trail.className = "breadcrumbs";
    trail.setAttribute("role", "navigation");
    trail.setAttribute("aria-label", "Breadcrumb");
    crumbs.forEach(([label, url], index) => {
      if (index) trail.append(document.createTextNode(" / "));
      const item = document.createElement(url ? "a" : "span");
      item.textContent = label;
      if (url) item.href = new URL(url, root).href;
      else item.setAttribute("aria-current", "page");
      trail.append(item);
    });
    main.insertBefore(trail, heading);
  }

  const sections = [
    ...main.querySelectorAll(
      ':scope > .entity-section[id], h2, h3, h4, .entity-section[id^="function-"], .member-item[id^="member-"]',
    ),
  ].flatMap((node) => {
    if (node.matches("h2, h3, h4")) {
      if (
        node.closest(
          'article[data-access], .entity-section[id^="function-"], .member-item',
        )
      ) {
        return [];
      }
      return [
        {
          anchor: node,
          label: node.textContent.trim(),
          level: node.tagName.toLowerCase(),
        },
      ];
    }
    if (node.parentElement === main && !node.id.startsWith("function-")) {
      const kind =
        node.querySelector(".entity-type")?.textContent.trim() ||
        node.id.split("-")[0];
      return [
        {
          anchor: node,
          label: kind[0].toUpperCase() + kind.slice(1),
          level: "h2",
        },
      ];
    }
    const signature =
      node.querySelector(".function-signature-text") ||
      node.querySelector(".function-signature") ||
      node.querySelector(".entity-content > p code");
    if (!signature) return [];
    const anchor = node.parentElement?.id.startsWith("function-")
      ? node.parentElement
      : node;
    return [
      {
        anchor,
        label: signature.textContent.replace(/\s+/g, " ").trim(),
        level: node.classList.contains("member-item") ? "h5" : "h3",
      },
    ];
  });
  if (sections.length < 2) return;
  const toc = document.createElement("details");
  toc.className = "page-toc";
  toc.open = sections.length <= 8;
  const summary = document.createElement("summary");
  summary.textContent = "On this page";
  const list = document.createElement("ul");
  sections.forEach(({ anchor, label, level }, index) => {
    let id = anchor.id || anchor.querySelector("[id]")?.id;
    if (!id) {
      id = `site-section-${index + 1}`;
      for (let suffix = 2; document.getElementById(id); ++suffix) {
        id = `site-section-${index + 1}-${suffix}`;
      }
      anchor.id = id;
    }
    const item = document.createElement("li");
    item.className = `toc-level-${level}`;
    const link = document.createElement("a");
    link.href = `#${encodeURIComponent(id)}`;
    link.textContent = label;
    item.append(link);
    list.append(item);
  });
  toc.append(summary, list);
  const toolbar = heading.nextElementSibling;
  if (toolbar?.classList.contains("entity-page-toolbar")) toolbar.after(toc);
  else heading.after(toc);
})();

(() => {
  const main = document.querySelector("main");
  if (!main) return;
  const entries = [...main.querySelectorAll("[data-access]")];
  const isNonPublic = (entry) =>
    ["private", "protected"].includes(entry.dataset.access);
  if (!entries.some(isNonPublic)) return;

  const filter = document.createElement("div");
  filter.className = "access-filter";
  filter.setAttribute("role", "group");
  filter.setAttribute("aria-label", "Member visibility");
  const buttons = [
    ["Public only", false],
    ["All members", true],
  ].map(([label, showAll]) => {
    const button = document.createElement("button");
    button.type = "button";
    button.textContent = label;
    button.addEventListener("click", () => update(showAll));
    filter.append(button);
    return button;
  });
  const toolbar = main.querySelector(".entity-page-toolbar");
  if (toolbar) toolbar.prepend(filter);
  else main.querySelector("h1")?.after(filter);

  function update(showAll) {
    for (const entry of entries) entry.hidden = !showAll && isNonPublic(entry);
    for (const table of main.querySelectorAll("[data-access-table]")) {
      table.hidden = ![...table.querySelectorAll("tbody tr[data-access]")].some(
        (row) => !row.hidden,
      );
    }
    for (const heading of main.querySelectorAll(".member-group-heading")) {
      let next = heading.nextElementSibling;
      let visible = false;
      const boundary = heading.classList.contains("member-category-heading")
        ? "member-category-heading"
        : "member-group-heading";
      while (next && !next.classList.contains(boundary)) {
        visible ||= next.hasAttribute("data-access") && !next.hidden;
        next = next.nextElementSibling;
      }
      heading.hidden = !visible;
    }
    for (const list of main.querySelectorAll("[data-access-list]")) {
      list.hidden = ![...list.children].some((child) => !child.hidden);
    }
    for (const heading of main.querySelectorAll("[data-access-heading]")) {
      if (heading.classList.contains("declaration-heading")) {
        let sibling = heading.nextElementSibling;
        let visible = false;
        while (sibling && !sibling.classList.contains("declaration-heading")) {
          visible ||=
            sibling.matches("article[data-access], [data-access-table]") &&
            !sibling.hidden;
          sibling = sibling.nextElementSibling;
        }
        heading.hidden = !visible;
      } else if (heading.tagName === "H4") {
        heading.hidden = heading.nextElementSibling?.hidden ?? false;
      } else {
        let sibling = heading.nextElementSibling;
        let visible = false;
        while (sibling && sibling.tagName !== "H2") {
          visible ||=
            sibling.matches("article[data-access], [data-access-table]") &&
            !sibling.hidden;
          sibling = sibling.nextElementSibling;
        }
        heading.hidden = !visible;
      }
    }
    for (const link of main.querySelectorAll(".page-toc a")) {
      const target = document.getElementById(
        decodeURIComponent(link.hash.slice(1)),
      );
      link.parentElement.hidden =
        target?.hidden || Boolean(target?.closest("[hidden]"));
    }
    buttons[0].setAttribute("aria-pressed", String(!showAll));
    buttons[1].setAttribute("aria-pressed", String(showAll));
  }

  function revealHashTarget() {
    if (!location.hash) return;
    let id;
    try {
      id = decodeURIComponent(location.hash.slice(1));
    } catch {
      return;
    }
    const target = document.getElementById(id);
    if (
      target?.hidden ||
      (target?.closest("[data-access]") &&
        isNonPublic(target.closest("[data-access]")))
    ) {
      update(true);
    }
  }

  update(false);
  revealHashTarget();
  window.addEventListener("hashchange", revealHashTarget);
})();

(() => {
  for (const table of document.querySelectorAll(".hierarchy-table")) {
    const rows = [...table.tBodies[0].rows];
    const branches = rows
      .map((row) => row.querySelector(".tree-toggle"))
      .filter(Boolean);
    if (!branches.length) continue;

    const refresh = () => {
      const collapsed = [];
      for (const row of rows) {
        const depth = Number(row.dataset.depth);
        while (collapsed.length && collapsed.at(-1) >= depth) collapsed.pop();
        row.hidden = collapsed.length > 0;
        const toggle = row.querySelector(".tree-toggle");
        if (toggle?.getAttribute("aria-expanded") === "false") {
          collapsed.push(depth);
        }
      }
    };

    const toolbar = document.createElement("div");
    toolbar.className = "hierarchy-controls";
    for (const [label, expanded] of [
      ["Expand all", "true"],
      ["Collapse all", "false"],
    ]) {
      const button = document.createElement("button");
      button.type = "button";
      button.textContent = label;
      button.addEventListener("click", () => {
        for (const branch of branches) {
          branch.setAttribute("aria-expanded", expanded);
          branch.querySelector("span").textContent =
            expanded === "true" ? "▾" : "▸";
          const name =
            branch.parentElement.querySelector("a")?.textContent?.trim() ||
            "item";
          branch.setAttribute(
            "aria-label",
            `${expanded === "true" ? "Collapse" : "Expand"} ${name}`,
          );
        }
        refresh();
      });
      toolbar.append(button);
    }
    table.before(toolbar);

    for (const branch of branches) {
      branch.addEventListener("click", () => {
        const expanded = branch.getAttribute("aria-expanded") !== "true";
        branch.setAttribute("aria-expanded", String(expanded));
        branch.querySelector("span").textContent = expanded ? "▾" : "▸";
        const name =
          branch.parentElement.querySelector("a")?.textContent?.trim() ||
          "item";
        branch.setAttribute(
          "aria-label",
          `${expanded ? "Collapse" : "Expand"} ${name}`,
        );
        refresh();
      });
    }
    table.classList.add("hierarchy-ready");
  }
})();

(() => {
  const nav = document.querySelector("nav");
  if (!nav) return;

  function updateClearance() {
    const stickyTop = Number.parseFloat(getComputedStyle(nav).top) || 0;
    const clearance = Math.ceil(
      nav.getBoundingClientRect().height + stickyTop + 16,
    );
    document.documentElement.style.setProperty(
      "--site-nav-clearance",
      `${clearance}px`,
    );
  }

  function alignHashTarget() {
    if (!location.hash) return;
    let id;
    try {
      id = decodeURIComponent(location.hash.slice(1));
    } catch {
      return;
    }
    document.getElementById(id)?.scrollIntoView({ block: "start" });
  }

  updateClearance();
  if (window.ResizeObserver) new ResizeObserver(updateClearance).observe(nav);
  else window.addEventListener("resize", updateClearance);
  window.addEventListener("load", () => requestAnimationFrame(alignHashTarget));
  window.addEventListener("hashchange", () =>
    requestAnimationFrame(alignHashTarget),
  );
})();
