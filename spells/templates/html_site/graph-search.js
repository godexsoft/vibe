(() => {
  let nextId = 0;

  window.createGraphSearch = (input, initialEntries, onChoose) => {
    const root = input.parentElement;
    const results = document.createElement("div");
    results.id = `graph-search-results-${++nextId}`;
    results.className = "search-results";
    results.hidden = true;
    root.append(results);
    input.setAttribute("aria-controls", results.id);
    input.setAttribute("aria-expanded", "false");
    let entries = initialEntries;
    let matches = [];
    let selected = -1;

    function close() {
      results.hidden = true;
      input.setAttribute("aria-expanded", "false");
      matches = [];
      selected = -1;
    }

    function highlight(index) {
      selected = index;
      for (const [position, button] of results
        .querySelectorAll("button")
        .entries()) {
        button.classList.toggle("selected", position === index);
        if (position === index) button.scrollIntoView({ block: "nearest" });
      }
    }

    function choose(entry) {
      input.value = entry.name;
      close();
      onChoose(entry);
    }

    function update() {
      const query = input.value.trim().toLocaleLowerCase();
      results.replaceChildren();
      if (!query) {
        close();
        return;
      }
      matches = entries
        .filter((entry) => entry.name.toLocaleLowerCase().includes(query))
        .sort((a, b) => {
          const score = (entry) => {
            const name = entry.name.toLocaleLowerCase();
            const short = name.split("::").at(-1);
            return short === query
              ? 0
              : short.startsWith(query)
                ? 1
                : name.startsWith(query)
                  ? 2
                  : 3;
          };
          return score(a) - score(b) || a.name.localeCompare(b.name);
        })
        .slice(0, 30);
      if (!matches.length) {
        const empty = document.createElement("p");
        empty.className = "search-empty";
        empty.textContent = "No matching entities";
        results.append(empty);
      }
      for (const entry of matches) {
        const button = document.createElement("button");
        button.type = "button";
        const name = document.createElement("span");
        name.className = "search-result-main";
        name.textContent = entry.name;
        button.append(name, window.vibeKindIcon(entry.kind || "entity"));
        button.addEventListener("click", () => choose(entry));
        results.append(button);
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
        highlight((selected + 1) % matches.length);
      } else if (event.key === "ArrowUp" && matches.length) {
        event.preventDefault();
        highlight((selected - 1 + matches.length) % matches.length);
      } else if (event.key === "Enter" && matches.length) {
        event.preventDefault();
        choose(matches[selected < 0 ? 0 : selected]);
      }
    });
    document.addEventListener("pointerdown", (event) => {
      if (!root.contains(event.target)) close();
    });

    return {
      setEntries(nextEntries) {
        entries = nextEntries;
        close();
      },
    };
  };
})();
