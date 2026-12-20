# Command-line application

This layer turns a `vibe` invocation into a spell run. [Application layers](../core/topics.hpp) includes its Doxygen topic, `vibe_app`.

`main.cpp` first installs logging, then chains the functions in `application.hpp`: parse the arguments, configure the shared pool, configure output, run the command, and map the outcome to an exit code. `command_line.*` owns the command syntax and data types. `cast_command.*` finds a Lua file and runs it; `spells_command.*` lists available spells. `spell_catalog.*` implements the ordered search through project, user, and bundled spell directories. `app_error.hpp` carries failures shown to the user.

The application reports two kinds of unsuccessful run: an error while setting up or executing (exit status 2), and a completed spell that returned `false` (exit status 1). Only the latter is a normal spell result. Keep that distinction when adding a command or changing exit handling.

Keep command dispatch and user-facing startup behavior here. File parsing, analysis, and rendering belong to their respective layers; `LuaScriptRunner` is the boundary from this layer into a spell.
