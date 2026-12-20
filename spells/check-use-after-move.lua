-- Report uses of local variables and parameters after std::move or std::forward on some path, unless the
-- variable was given a value again in between (assignment, clear, assign, reset, emplace, or an
-- out-parameter, `stream >> s`). A moved-from smart pointer is only reported when it is dereferenced. Each move is
-- reported at the first uses that follow it. The rules follow clang-tidy's bugprone-use-after-move.
-- Usage: vibe cast check-use-after-move paths=src [symbols=include:src] [files=list.txt] [discover=includes]
--        [move_calls=std::move,...] [reinit_methods=clear,...] [smart_pointers=std::unique_ptr,...]
--        [exit_calls=abort,...] [out_parameters=false] [out_parameter_calls=std::getline,...]
--        [assert_calls=assert,ASSERT,...] [exception_paths=true] [report=moves.tsv]
--        exception_paths=true also follows exceptions from a move inside `try` into its catch handlers.
-- Runs the same check as `vibe cast lint checks=use-after-move`.
assert(vibe, "Vibe Lua API is unavailable")
return assert(loadfile(vibe.spellDir .. "/lint.lua"))("use-after-move")
