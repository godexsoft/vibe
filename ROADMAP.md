# Roadmap

Vibe aims to let C++ projects build their own linters and documentation tools with small Lua
spells over a shared model of the code. These are the main areas we want to improve.

- **Doxygen compatibility.** Support more of the commands and configuration used by real
  projects so they can generate their documentation with Vibe.
- **Build-aware analysis.** Use project build settings and preprocessing information to resolve
  more C++ references accurately.
- **Project caching.** Reuse indexed project data so repeat lint runs on large codebases are much
  faster than the first scan.
- **Spell authoring.** Make spells easier to write, test, and share, with stable Lua APIs and
  context data for their users.
- **Distribution.** Make Vibe easier to install through package repositories and portable
  releases.
