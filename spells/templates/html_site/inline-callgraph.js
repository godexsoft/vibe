(() => {
  const graph = window.VIBE_FUNCTION_PATHS;
  const widgets = document.querySelectorAll("[data-callgraph]");
  if (!graph || !window.cytoscape || !widgets.length) return;

  const root = new URL(".", document.currentScript.src);
  const nodes = new Map(graph.nodes.map((node) => [node.data.id, node]));
  const edgesBySource = new Map();
  for (const edge of graph.edges) {
    const source = edge.data.source;
    if (!edgesBySource.has(source)) edgesBySource.set(source, []);
    edgesBySource.get(source).push(edge);
  }

  for (const widget of widgets) {
    const focus = widget.dataset.functionId;
    const summary = widget.querySelector(".inline-callgraph-summary");
    const canvas = widget.querySelector(".inline-callgraph-canvas");
    const details = widget.querySelector(".inline-callgraph-sites");
    const depth = widget.querySelector(".inline-callgraph-depth");
    const pathLink = widget.querySelector("[data-function-path-link]");
    pathLink.href = new URL(
      `function-paths.html#${encodeURIComponent(focus)}`,
      root,
    ).href;
    if (!nodes.has(focus)) {
      summary.textContent =
        "This function is not available in the call-path data.";
      canvas.hidden = true;
      continue;
    }

    let cy;
    function render() {
      details.textContent = "Select an arrow to inspect its call sites.";
      const visible = new Set([focus]);
      let frontier = [focus];
      for (let hop = 0; hop < Number(depth.value); ++hop) {
        const next = [];
        for (const id of frontier) {
          for (const edge of edgesBySource.get(id) || []) {
            if (!visible.has(edge.data.target)) {
              visible.add(edge.data.target);
              next.push(edge.data.target);
            }
          }
        }
        frontier = next;
      }
      const displayedNodes = [...visible].map((id) => nodes.get(id));
      const displayedEdges = [...visible].flatMap((id) =>
        (edgesBySource.get(id) || []).filter((edge) =>
          visible.has(edge.data.target),
        ),
      );
      cy?.destroy();
      cy = cytoscape({
        container: canvas,
        elements: [...displayedNodes, ...displayedEdges],
        style: [
          {
            selector: "node",
            style: {
              label: "data(label)",
              shape: "round-rectangle",
              width: (node) =>
                Math.min(
                  206,
                  Math.max(96, node.data("label").length * 7.3 + 24),
                ),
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
            selector: "node.focused",
            style: {
              "outline-color": "#ffcf6b",
              "outline-width": 4,
              "outline-offset": 3,
              "border-width": 3,
            },
          },
          {
            selector: "node[?unresolved]",
            style: {
              "background-color": "#34383f",
              "border-color": "#a7abb4",
              "border-style": "dashed",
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
            selector: "edge[?possible]",
            style: {
              "line-style": "dashed",
              "line-color": "#ffcf6b",
              "target-arrow-color": "#ffcf6b",
            },
          },
          {
            selector: "edge[?allConditional]",
            style: {
              "line-style": "dotted",
              "line-color": "#79b8ff",
              "target-arrow-color": "#79b8ff",
            },
          },
          {
            selector: "edge[?hasLoop]",
            style: {
              width: 4,
              "line-color": "#bb86fc",
              "target-arrow-color": "#bb86fc",
            },
          },
        ],
        layout: {
          name: "breadthfirst",
          directed: true,
          padding: 28,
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
      cy.on("tap", "node", (event) => {
        const url = nodes.get(event.target.id())?.data.url;
        if (url) location.href = new URL(url, root).href;
      });
      cy.on("tap", "edge", (event) => {
        window.renderCallgraphDetails(
          details,
          { data: event.target.data() },
          nodes,
          root,
        );
      });
      const unresolved = displayedNodes.filter(
        (node) => node.data.unresolved,
      ).length;
      const possible = displayedEdges.filter(
        (edge) => edge.data.possible,
      ).length;
      summary.textContent = `${displayedNodes.length} nodes; ${displayedEdges.length} calls; ${possible} possible virtual calls; ${unresolved} unresolved`;
    }
    depth.addEventListener("change", render);
    render();
  }
})();
