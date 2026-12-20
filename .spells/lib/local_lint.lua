-- Run a named Vibe-specific check through the shared bundled lint runner.
return function(selection)
    local config = dofile(vibe.spellDir .. "/lint-config.lua")
    config.checks = selection
    local projectRoot = vibe.spellDir == ".spells" and "." or vibe.spellDir:gsub("/%.spells/?$", "")
    vibe.args.root = vibe.args.root or projectRoot
    local bundledDir = projectRoot .. "/spells"
    return assert(loadfile(bundledDir .. "/lib/lint_runner.lua"))(bundledDir).run(config)
end
