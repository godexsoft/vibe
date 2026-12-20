(() => {
  const graph = window.VIBE_USAGE;
  const container = document.getElementById("usage-graph");
  if (!graph || !container || !window.cytoscape) return;

  const root = new URL(".", document.currentScript.src);
  const maxNodes = 200;
  const maxEdges = 500;
  const search = document.getElementById("usage-search");
  const usesDepth = document.getElementById("usage-uses-depth");
  const usedByDepth = document.getElementById("usage-used-by-depth");
  const documentation = document.getElementById("usage-documentation");
  const summary = document.getElementById("usage-summary");
  const selection = document.getElementById("usage-selection");
  const details = document.getElementById("usage-details");
  const nodes = new Map(graph.nodes.map((node) => [node.data.id, node]));
  const uses = new Map(graph.nodes.map((node) => [node.data.id, new Set()]));
  const usedBy = new Map(graph.nodes.map((node) => [node.data.id, new Set()]));
  const degree = new Map(graph.nodes.map((node) => [node.data.id, 0]));
  for (const edge of graph.edges) {
    uses.get(edge.data.source)?.add(edge.data.target);
    usedBy.get(edge.data.target)?.add(edge.data.source);
    degree.set(edge.data.source, (degree.get(edge.data.source) || 0) + 1);
    degree.set(edge.data.target, (degree.get(edge.data.target) || 0) + 1);
  }
  window.createGraphSearch(
    search,
    graph.nodes.map((node) => node.data),
    (entry) => select(entry.id),
  );
  if (graph.nodes.length > 500) {
    usesDepth.value = "1";
    usedByDepth.value = "1";
  }

  let focus = decodeURIComponent(location.hash.slice(1));
  if (!nodes.has(focus)) {
    const introDegree = graph.nodes.length > 500 ? 4 : 6;
    const approachable = graph.nodes.filter(
      (node) =>
        degree.get(node.data.id) > 0 &&
        degree.get(node.data.id) <= introDegree &&
        !node.data.name.toLowerCase().includes("test"),
    );
    focus = (approachable.length ? approachable : graph.nodes).reduce(
      (best, node) =>
        !best || degree.get(node.data.id) > degree.get(best.data.id)
          ? node
          : best,
      null,
    )?.data.id;
  }
  let cy;

  function visibleIds() {
    const seen = new Set([focus]);
    const searches = [
      {
        direction: uses,
        depth: Number(usesDepth.value),
        frontier: [focus],
        visited: new Set([focus]),
      },
      {
        direction: usedBy,
        depth: Number(usedByDepth.value),
        frontier: [focus],
        visited: new Set([focus]),
      },
    ];
    for (
      let hop = 0;
      hop < Math.max(...searches.map((search) => search.depth));
      ++hop
    ) {
      for (const search of searches) {
        if (hop >= search.depth) continue;
        const next = [];
        for (const id of search.frontier) {
          for (const neighbour of search.direction.get(id) || []) {
            if (search.visited.has(neighbour)) continue;
            search.visited.add(neighbour);
            if (!seen.has(neighbour)) {
              if (seen.size === maxNodes) return { ids: seen, limited: true };
              seen.add(neighbour);
            }
            next.push(neighbour);
          }
        }
        search.frontier = next;
      }
    }
    return { ids: seen, limited: false };
  }

  function render() {
    details.textContent =
      "Select an arrow to inspect why one class uses another.";
    if (!focus) {
      summary.textContent = "No classes were found.";
      return;
    }
    const visible = visibleIds();
    const displayedEdges = [];
    let limited = visible.limited;
    for (const edge of graph.edges) {
      if (
        !visible.ids.has(edge.data.source) ||
        !visible.ids.has(edge.data.target)
      )
        continue;
      if (displayedEdges.length === maxEdges) {
        limited = true;
        break;
      }
      displayedEdges.push(edge);
    }
    const renderedIds = new Set([focus]);
    for (const edge of displayedEdges) {
      renderedIds.add(edge.data.source);
      renderedIds.add(edge.data.target);
    }
    const displayedNodes = graph.nodes.filter((node) =>
      renderedIds.has(node.data.id),
    );
    cy?.destroy();
    cy = cytoscape({
      container,
      elements: [...displayedNodes, ...displayedEdges],
      style: [
        {
          selector: "node",
          style: {
            label: "data(label)",
            shape: "round-rectangle",
            width: (node) =>
              Math.min(206, Math.max(96, node.data("label").length * 7.3 + 24)),
            height: 40,
            padding: 5,
            "background-color": "#193b49",
            "border-color": "#61dafb",
            "border-width": 2,
            color: "#f5f7fa",
            "font-family": "system-ui, sans-serif",
            "font-size": 12,
            "font-weight": 600,
            "text-halign": "center",
            "text-valign": "center",
            "text-wrap": "ellipsis",
            "text-max-width": 185,
          },
        },
        {
          selector: "node[kind = 'struct']",
          style: {
            shape: "cut-rectangle",
            "background-color": "#123d38",
            "border-color": "#03dac6",
          },
        },
        {
          selector: "node[kind = 'union']",
          style: {
            shape: "round-hexagon",
            "background-color": "#3d2e56",
            "border-color": "#bb86fc",
            padding: 12,
          },
        },
        { selector: "node[?abstract]", style: { "border-style": "dashed" } },
        {
          selector: "node.focused",
          style: {
            "outline-color": "#ffcf6b",
            "outline-width": 4,
            "outline-offset": 3,
            "border-width": 3,
          },
        },
        {
          selector: "edge",
          style: {
            width: 2.5,
            "line-color": "#03dac6",
            "target-arrow-color": "#03dac6",
            "target-arrow-shape": "triangle",
            "arrow-scale": 1.2,
            "curve-style": "bezier",
            opacity: 0.9,
          },
        },
        {
          selector: "edge[access = 'protected']",
          style: {
            "line-color": "#ffb74d",
            "target-arrow-color": "#ffb74d",
          },
        },
        {
          selector: "edge[access = 'private']",
          style: {
            "line-color": "#ff7a90",
            "target-arrow-color": "#ff7a90",
            "line-style": "dashed",
          },
        },
      ],
      layout: {
        name: "breadthfirst",
        directed: true,
        padding: 48,
        spacingFactor: 1.1,
        nodeDimensionsIncludeLabels: true,
        animate: false,
      },
      minZoom: 0.05,
      maxZoom: 4,
    });
    cy.$id(focus).addClass("focused");
    if (cy.zoom() > 1.15) {
      cy.zoom(1.15);
      cy.center();
    }
    cy.on("tap", "node", (event) => select(event.target.id()));
    cy.on("tap", "edge", (event) => {
      const edge = event.target.data();
      details.replaceChildren();
      const heading = document.createElement("strong");
      heading.textContent = `${edge.source} → ${edge.target}`;
      details.append(heading);
      const list = document.createElement("ul");
      for (const reason of edge.reasons || []) {
        const item = document.createElement("li");
        if (reason.url) {
          const link = document.createElement("a");
          link.href = new URL(reason.url, root).href;
          link.textContent = reason.text;
          item.append(link);
        } else {
          item.textContent = reason.text;
        }
        list.append(item);
      }
      details.append(list);
    });
    search.value = nodes.get(focus).data.name;
    documentation.href = nodes.get(focus).data.url;
    selection.textContent = `${nodes.get(focus).data.kind} · ${nodes.get(focus).data.name}`;
    summary.textContent = `${displayedNodes.length} of ${graph.nodes.length} classes; ${displayedEdges.length} usage links${limited ? "; view limited for performance" : ""}`;
  }

  function select(id) {
    if (!nodes.has(id)) return;
    focus = id;
    location.hash = encodeURIComponent(id);
    render();
  }

  usesDepth.addEventListener("change", render);
  usedByDepth.addEventListener("change", render);
  window.addEventListener("hashchange", () => {
    const id = decodeURIComponent(location.hash.slice(1));
    if (nodes.has(id) && id !== focus) select(id);
  });
  render();
})();
