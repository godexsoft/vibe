# Live events

This directory tells a running spell what happens outside of Vibe. [The live Doxygen topic](../core/topics.hpp) is `vibe_live`. `vibe.events` in `src/lua/detail/event_bindings.cpp` exposes it, and the `lsp` spell uses it to keep one project up to date.

`event_source.*` returns one event at a time: input, changed files, or the end of the input. `input_reader.*` reads a file descriptor as text arrives; what the text means is up to the spell. `file_watch.*` compares the sizes and times of files with those of its last look.

There are no threads. `EventSource::next` waits for input and looks at the files in between, so nothing happens while a spell works, and changes are found when it asks again. The time between two looks grows with the cost of a look, up to five seconds, which keeps a waiting server cheap. A file that changed a moment ago is left for the next look, because it may still be written.

A file is reported when it may have changed. `Project::update` compares the text, so a report too many costs little.
