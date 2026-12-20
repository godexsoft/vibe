(() => {
  const paths = {
    namespace: "M3 7h7l2 2h9v10H3z M3 7V5h7l2 2",
    class:
      "M5 3h14a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2z M3 9h18 M7 13h6 M7 17h10",
    struct: "M4 4h6v6H4z M14 4h6v6h-6z M4 14h6v6H4z M14 14h6v6h-6z",
    union: "M8 3l6 3v7l-6 3-6-3V6z M16 8l6 3v7l-6 3-6-3v-7z",
    concept: "M12 2l2.5 7.5L22 12l-7.5 2.5L12 22l-2.5-7.5L2 12l7.5-2.5z",
    enum: "M4 6h1 M9 6h11 M4 12h1 M9 12h11 M4 18h1 M9 18h11",
    alias: "M10 7H7a5 5 0 0 0 0 10h4 M14 17h3a5 5 0 0 0 0-10h-4 M8 12h8",
    function:
      "M8 4c-3 0-3 3-3 8s0 8-3 8 M16 4c3 0 3 3 3 8s0 8 3 8 M10 9l4 6 M14 9l-4 6",
    variable: "M4 4h16v16H4z M9 12h6",
    file: "M5 2h10l4 4v16H5z M15 2v5h4 M8 11h8 M8 15h8 M8 19h5",
    page: "M5 3h14v18H5z M8 8h8 M8 12h8 M8 16h5",
    macro: "M13 2L5 13h6l-1 9 9-12h-6z",
    module: "M12 2l9 5-9 5-9-5z M3 7v10l9 5 9-5V7 M12 12v10",
    topic: "M3 4h11l7 8-7 8H3z M7 9h1",
  };
  const aliases = { "member function": "function", "type alias": "alias" };
  const svgNamespace = "http://www.w3.org/2000/svg";

  window.vibeKindIcon = (kind) => {
    const type = aliases[kind] || kind;
    const icon = document.createElementNS(svgNamespace, "svg");
    icon.setAttribute("viewBox", "0 0 24 24");
    icon.setAttribute(
      "class",
      `kind-icon kind-icon--${paths[type] ? type : "other"}`,
    );
    icon.setAttribute("role", "img");
    icon.setAttribute("aria-label", `${kind} icon`);
    const title = document.createElementNS(svgNamespace, "title");
    title.textContent = kind;
    icon.append(title);
    const path = document.createElementNS(svgNamespace, "path");
    path.setAttribute(
      "d",
      paths[type] || "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z M12 12h.01",
    );
    icon.append(path);
    return icon;
  };
})();
