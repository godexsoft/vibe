(() => {
  const prism = window.Prism;
  if (!prism?.languages) return;
  prism.languages.markdown = {
    "code-block": {
      pattern: /^```[\s\S]*?^```/m,
      greedy: true,
      alias: "string",
    },
    heading: { pattern: /^#{1,6}.+$/m, alias: "important" },
    link: { pattern: /\[[^\]\n]+\]\([^)\n]+\)/, alias: "function" },
    code: { pattern: /`[^`\n]+`/, alias: "string" },
    bold: { pattern: /\*\*[^*\n]+\*\*/, alias: "important" },
  };
  const grammarNames = {
    c: "c",
    h: "c",
    cpp: "cpp",
    "c++": "cpp",
    cc: "cpp",
    hpp: "cpp",
    bash: "bash",
    sh: "bash",
    shell: "bash",
    python: "python",
    py: "python",
    go: "go",
    golang: "go",
    lua: "lua",
    markdown: "markdown",
    md: "markdown",
  };

  function highlightedLines(html) {
    const lines = [""];
    const open = [];
    for (const part of html.match(/<[^>]+>|[^<]+/g) || []) {
      if (part.startsWith("<span ")) {
        open.push(part);
        lines[lines.length - 1] += part;
      } else if (part === "</span>") {
        open.pop();
        lines[lines.length - 1] += part;
      } else {
        const chunks = part.split("\n");
        lines[lines.length - 1] += chunks[0];
        for (const chunk of chunks.slice(1)) {
          lines[lines.length - 1] += "</span>".repeat(open.length);
          lines.push(open.join("") + chunk);
        }
      }
    }
    return lines;
  }

  for (const source of document.querySelectorAll(
    ".source-code[data-language]",
  )) {
    const grammarName = source.dataset.language;
    const grammar = prism.languages[grammarName];
    if (!grammar) continue;
    const lines = [...source.querySelectorAll(".source-text")];
    const highlighted = highlightedLines(
      prism.highlight(
        lines.map((line) => line.textContent).join("\n"),
        grammar,
        grammarName,
      ),
    );
    if (highlighted.length !== lines.length) continue;
    for (let index = 0; index < lines.length; ++index) {
      lines[index].innerHTML = highlighted[index];
    }
  }

  for (const code of document.querySelectorAll(
    'pre > code[class*="language-"], .documentation-code > code',
  )) {
    const declared = [...code.classList].find((name) =>
      name.startsWith("language-"),
    );
    const info = declared?.slice(9) || "cpp";
    const language = (
      info.match(/^\{\.([^}\s]+)\}$/)?.[1] || info
    ).toLowerCase();
    const grammarName = grammarNames[language];
    const grammar = prism.languages[grammarName];
    if (!grammar) continue;

    const lines = code.querySelectorAll(".documentation-code-line");
    if (lines.length) {
      for (const line of lines) {
        const textNodes = [...line.childNodes].filter(
          (node) => node.nodeType === 3,
        );
        const source = textNodes.map((node) => node.textContent).join("");
        if (!source) continue;
        const colored = document.createElement("span");
        colored.innerHTML = prism.highlight(source, grammar, grammarName);
        for (const node of textNodes) node.remove();
        line.append(colored);
      }
    } else {
      code.innerHTML = prism.highlight(code.textContent, grammar, grammarName);
    }
  }
})();
