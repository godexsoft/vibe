-- Report dereferences of optionals (`*opt`, `opt->x`, `opt.value()`) that no earlier check covers.
-- A check is a condition (`if (opt)`, `opt && *opt`, `if (!opt) return;`) or a check macro such as
-- An assertion such as CHECK(opt) counts when every path to the access passes it.
-- Usage: vibe cast check-optional-access paths=src [symbols=include:src] [files=list.txt]
--        [check_macros=PROJECT_ASSERT,...] [exit_calls=abort,...] [accessor_pairs=false]
--        [cross_lambdas=false] [prior_deref=false] [member_calls=false] [types=std::optional,...]
--        [report=accesses.tsv] [show_checked=true]
--        [discover=includes] scans targets and their transitive project includes.
-- Runs the same check as `vibe cast lint checks=optional-access`.
assert(vibe, "Vibe Lua API is unavailable")
return assert(loadfile(vibe.spellDir .. "/lint.lua"))("optional-access")
