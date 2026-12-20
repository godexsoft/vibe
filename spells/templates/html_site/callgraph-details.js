window.renderCallgraphDetails = (container, edge, nodes, root) => {
  container.replaceChildren();
  const source = nodes.get(edge.data.source)?.data.name || edge.data.source;
  const target = nodes.get(edge.data.target)?.data.name || edge.data.target;
  const heading = document.createElement("strong");
  heading.textContent = `${source} → ${target}`;
  container.append(heading);

  const sites = edge.data.sites || [];
  if (!sites.length) {
    const note = document.createElement("p");
    note.textContent = "No source location is available for this call.";
    container.append(note);
    return;
  }

  const list = document.createElement("ol");
  for (const site of sites) {
    const item = document.createElement("li");
    const location = site.url
      ? document.createElement("a")
      : document.createElement("span");
    location.textContent = `${site.file}:${site.line}`;
    if (site.url) location.href = new URL(site.url, root).href;
    item.append(location);
    const context = [];
    if (site.guards?.length) context.push(`when ${site.guards.join("; ")}`);
    if (site.inLoop) context.push("inside a loop");
    if (context.length) item.append(` — ${context.join("; ")}`);
    list.append(item);
  }
  container.append(list);
};
