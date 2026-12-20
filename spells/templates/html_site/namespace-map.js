(() => {
  const graph = window.VIBE_NAMESPACE_MAP;
  const container = document.getElementById("namespace-graph");
  if (!graph || !container || !window.cytoscape) return;

  const search = document.getElementById("namespace-search");
  const nested = document.getElementById("namespace-nested");
  const functions = document.getElementById("namespace-functions");
  const variables = document.getElementById("namespace-variables");
  const entitySearch = document.getElementById("namespace-entity-search");
  const summary = document.getElementById("namespace-summary");
  const selection = document.getElementById("namespace-selection");
  const groupControls = document.getElementById("namespace-group-controls");
  const groupBack = document.getElementById("namespace-group-back");
  const groupPrevious = document.getElementById("namespace-group-previous");
  const groupNext = document.getElementById("namespace-group-next");
  const groupPageLabel = document.getElementById("namespace-group-page");
  const namespaces = graph.nodes.filter(
    (node) => node.data.kind === "namespace",
  );
  const namespaceNames = new Set(namespaces.map((node) => node.data.name));
  const nodeById = new Map(graph.nodes.map((node) => [node.data.id, node]));
  const members = new Map(namespaces.map((node) => [node.data.name, 0]));
  for (const node of graph.nodes) {
    if (node.data.kind !== "namespace")
      members.set(
        node.data.namespace,
        (members.get(node.data.namespace) || 0) + 1,
      );
  }
  let active = decodeURIComponent(location.hash.slice(1));
  if (!namespaceNames.has(active)) {
    const approachable = namespaces.filter((node) => {
      const count = members.get(node.data.name) || 0;
      return (
        count >= 3 &&
        count <= 25 &&
        !node.data.name.toLowerCase().includes("test")
      );
    });
    active = (approachable.length ? approachable : namespaces).sort(
      (a, b) =>
        Math.abs((members.get(a.data.name) || 0) - 10) -
        Math.abs((members.get(b.data.name) || 0) - 10),
    )[0]?.data.name;
  }
  let cy;
  let focusedEntity = null;
  let expandedGroup = null;
  let groupPage = 0;
  const maxVisible = 150;
  const groupPageSize = 20;
  window.createGraphSearch(
    search,
    namespaces.map((node) => node.data),
    (entry) => chooseNamespace(entry.name),
  );
  const entitySearchControl = window.createGraphSearch(
    entitySearch,
    [],
    (entry) => {
      focusedEntity = entry.id;
      expandedGroup = null;
      render();
    },
  );

  function visible(node) {
    const item = node.data;
    if (item.id === `namespace:${active}`) return true;
    if (!nested.checked) {
      if (item.kind === "namespace")
        return item.owner === `namespace:${active}`;
      if (item.namespace !== active) return false;
    } else if (
      item.namespace !== active &&
      !item.namespace.startsWith(`${active}::`)
    ) {
      return false;
    }
    if (item.kind === "function" && !functions.checked) return false;
    if (item.kind === "variable" && !variables.checked) return false;
    return true;
  }

  function selectNode(node) {
    cy.nodes().removeClass("focused");
    cy.$id(node.data.id).addClass("focused");
    selection.replaceChildren();
    const label = document.createElement("strong");
    label.textContent = `${node.data.kind} · ${node.data.name}`;
    const link = document.createElement("a");
    link.href = node.data.url;
    link.textContent = "Open documentation →";
    selection.append(label, link);
  }

  function render() {
    if (!active) {
      summary.textContent = "No namespaces were found.";
      return;
    }
    const available = graph.nodes.filter(visible);
    if (available.length <= maxVisible) expandedGroup = null;
    const availableIds = new Set(available.map((node) => node.data.id));
    entitySearchControl.setEntries(
      available
        .filter((node) => node.data.kind !== "namespace")
        .map((node) => node.data),
    );
    let shown = available;
    let overview = false;
    let expandedCount = 0;
    let expandedPages = 0;
    if (focusedEntity && availableIds.has(focusedEntity)) {
      const connected = new Set([`namespace:${active}`, focusedEntity]);
      let owner = nodeById.get(focusedEntity)?.data.owner;
      while (owner && availableIds.has(owner)) {
        connected.add(owner);
        owner = nodeById.get(owner)?.data.owner;
      }
      for (const edge of graph.edges) {
        if (
          edge.data.source === focusedEntity &&
          availableIds.has(edge.data.target)
        )
          connected.add(edge.data.target);
        if (
          edge.data.target === focusedEntity &&
          availableIds.has(edge.data.source)
        )
          connected.add(edge.data.source);
      }
      shown = available.filter((node) => connected.has(node.data.id));
    } else if (available.length > maxVisible) {
      overview = true;
      const counts = new Map();
      for (const node of available) {
        if (node.data.id === `namespace:${active}`) continue;
        counts.set(node.data.kind, (counts.get(node.data.kind) || 0) + 1);
      }
      const groupNode = ([kind, count]) => ({
        data: {
          id: `group:${kind}`,
          kind: "group",
          name: kind,
          groupKind: kind,
          label: `${kind} · ${count}`,
          owner: `namespace:${active}`,
        },
      });
      if (expandedGroup && counts.has(expandedGroup)) {
        const members = available.filter(
          (node) => node.data.kind === expandedGroup,
        );
        expandedCount = members.length;
        expandedPages = Math.ceil(expandedCount / groupPageSize);
        groupPage = Math.min(groupPage, expandedPages - 1);
        const groupId = `group:${expandedGroup}`;
        shown = [
          {
            ...nodeById.get(`namespace:${active}`),
            position: { x: 540, y: 30 },
          },
          {
            ...groupNode([expandedGroup, expandedCount]),
            position: { x: 540, y: 120 },
          },
          ...members
            .slice(groupPage * groupPageSize, (groupPage + 1) * groupPageSize)
            .map((node, index) => ({
              data: { ...node.data, owner: groupId },
              position: {
                x: 120 + (index % 5) * 210,
                y: 230 + Math.floor(index / 5) * 105,
              },
            })),
        ];
        overview = false;
      } else {
        expandedGroup = null;
        shown = [
          nodeById.get(`namespace:${active}`),
          ...[...counts].map(groupNode),
        ];
      }
    }
    const ids = new Set(shown.map((node) => node.data.id));
    const containment = shown
      .filter((node) => ids.has(node.data.owner))
      .map((node) => ({
        data: {
          id: `contains:${node.data.id}`,
          source: node.data.owner,
          target: node.data.id,
          kind: "contains",
        },
      }));
    const relations = graph.edges.filter(
      (edge) => ids.has(edge.data.source) && ids.has(edge.data.target),
    );
    cy?.destroy();
    cy = cytoscape({
      container,
      elements: [...shown, ...containment, ...relations],
      style: [
        {
          selector: "node",
          style: {
            label: "data(label)",
            shape: "round-rectangle",
            width: (node) =>
              Math.min(190, Math.max(85, node.data("label").length * 7 + 22)),
            height: 34,
            padding: 5,
            "background-color": "#193b49",
            "border-color": "#61dafb",
            "border-width": 2,
            color: "#f5f7fa",
            "font-family": "system-ui, sans-serif",
            "font-size": 11,
            "font-weight": 600,
            "text-halign": "center",
            "text-valign": "center",
            "text-wrap": "ellipsis",
            "text-max-width": 175,
          },
        },
        {
          selector: "node[kind = 'namespace']",
          style: {
            shape: "round-rectangle",
            "background-color": "#392d56",
            "border-color": "#bb86fc",
            "border-width": 3,
            height: 42,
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
        {
          selector: "node[kind = 'concept']",
          style: {
            shape: "tag",
            "background-color": "#423a20",
            "border-color": "#ffd166",
          },
        },
        {
          selector: "node[kind = 'enum']",
          style: {
            shape: "round-diamond",
            "background-color": "#493221",
            "border-color": "#ffb74d",
            padding: 14,
          },
        },
        {
          selector: "node[kind = 'alias']",
          style: {
            shape: "round-tag",
            "background-color": "#452b40",
            "border-color": "#ff7ad9",
          },
        },
        {
          selector: "node[kind = 'function']",
          style: {
            shape: "round-rectangle",
            "background-color": "#263e2c",
            "border-color": "#82d98c",
          },
        },
        {
          selector: "node[kind = 'variable']",
          style: {
            shape: "rectangle",
            "background-color": "#303842",
            "border-color": "#9badc2",
          },
        },
        {
          selector: "node[kind = 'group']",
          style: {
            shape: "round-rectangle",
            "background-color": "#303842",
            "border-color": "#9badc2",
            width: (node) =>
              Math.min(190, Math.max(105, node.data("label").length * 8 + 20)),
          },
        },
        {
          selector: "node[groupKind = 'namespace']",
          style: { "border-color": "#bb86fc" },
        },
        {
          selector: "node[groupKind = 'class']",
          style: { "border-color": "#61dafb" },
        },
        {
          selector: "node[groupKind = 'struct']",
          style: { "border-color": "#03dac6" },
        },
        {
          selector: "node[groupKind = 'union']",
          style: { "border-color": "#bb86fc" },
        },
        {
          selector: "node[groupKind = 'concept']",
          style: { "border-color": "#ffd166" },
        },
        {
          selector: "node[groupKind = 'enum']",
          style: { "border-color": "#ffb74d" },
        },
        {
          selector: "node[groupKind = 'alias']",
          style: { "border-color": "#ff7ad9" },
        },
        {
          selector: "node[groupKind = 'function']",
          style: { "border-color": "#82d98c" },
        },
        {
          selector: "node.focused",
          style: {
            "outline-color": "#ffcf6b",
            "outline-width": 4,
            "outline-offset": 3,
          },
        },
        {
          selector: "edge",
          style: {
            width: 2,
            "line-color": "#617487",
            "target-arrow-color": "#617487",
            "target-arrow-shape": "triangle",
            "curve-style": "bezier",
            opacity: 0.85,
          },
        },
        {
          selector: "edge[kind = 'inheritance']",
          style: {
            width: 2.5,
            "line-color": "#03dac6",
            "target-arrow-color": "#03dac6",
          },
        },
        {
          selector: "edge[kind = 'alias']",
          style: {
            "line-color": "#ff7ad9",
            "target-arrow-color": "#ff7ad9",
            "line-style": "dashed",
          },
        },
      ],
      layout: expandedGroup
        ? { name: "preset", fit: true, padding: 45, animate: false }
        : {
            name: "concentric",
            padding: 45,
            minNodeSpacing: 26,
            nodeDimensionsIncludeLabels: true,
            animate: false,
            concentric: (node) =>
              node.id() === `namespace:${active}`
                ? 3
                : node.data("kind") === "namespace"
                  ? 2
                  : 1,
            levelWidth: () => 1,
          },
      minZoom: 0.03,
      maxZoom: 4,
    });
    if (cy.zoom() > 1.1) {
      cy.zoom(1.1);
      cy.center();
    }
    cy.on("tap", "node", (event) => {
      const groupKind = event.target.data("groupKind");
      if (groupKind) {
        expandedGroup = expandedGroup === groupKind ? null : groupKind;
        groupPage = 0;
        focusedEntity = null;
        render();
        return;
      }
      const node = nodeById.get(event.target.id());
      if (!node) return;
      if (node.data.kind === "namespace" && node.data.name !== active) {
        chooseNamespace(node.data.name);
      } else {
        selectNode(node);
      }
    });
    selectNode(nodeById.get(`namespace:${active}`));
    if (focusedEntity && availableIds.has(focusedEntity))
      selectNode(nodeById.get(focusedEntity));
    search.value = active;
    groupControls.hidden = !expandedGroup;
    if (expandedGroup) {
      groupPageLabel.textContent = `${expandedGroup} · ${expandedCount} entities · page ${groupPage + 1} of ${expandedPages}`;
      groupPrevious.disabled = groupPage === 0;
      groupNext.disabled = groupPage + 1 >= expandedPages;
    }
    summary.textContent = overview
      ? `${available.length} entities grouped by type; select a count to expand it`
      : expandedGroup
        ? `${Math.min(groupPageSize, expandedCount - groupPage * groupPageSize)} of ${expandedCount} ${expandedGroup} entities on this page`
        : `${shown.length} of ${available.length} entities, ${containment.length} containment links, ${relations.length} type links`;
  }

  function chooseNamespace(name) {
    if (!namespaceNames.has(name)) return;
    active = name;
    focusedEntity = null;
    expandedGroup = null;
    groupPage = 0;
    entitySearch.value = "";
    location.hash = encodeURIComponent(name);
    render();
  }

  groupBack.addEventListener("click", () => {
    expandedGroup = null;
    render();
  });
  groupPrevious.addEventListener("click", () => {
    if (groupPage > 0) {
      --groupPage;
      render();
    }
  });
  groupNext.addEventListener("click", () => {
    ++groupPage;
    render();
  });
  entitySearch.addEventListener("input", () => {
    if (!entitySearch.value.trim() && focusedEntity) {
      focusedEntity = null;
      render();
    }
  });
  for (const input of [nested, functions, variables])
    input.addEventListener("change", render);
  window.addEventListener("hashchange", () => {
    const name = decodeURIComponent(location.hash.slice(1));
    if (namespaceNames.has(name) && name !== active) chooseNamespace(name);
  });
  render();
})();
