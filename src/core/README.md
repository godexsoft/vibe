# Core model and execution

`types.hpp` defines the data passed between parsing, context resolution, analysis, Lua, and rendering: source ranges, declarations, documents, relationships, pages, and the aggregate `Context`. Strong path and text types make API boundaries explicit. [The core Doxygen topic](topics.hpp) is `vibe_core`; `vibe_cpp_api` collects selected public model APIs.

`execution.*` owns the single shared thread pool and timer. Configure its worker count before first use; source processing and other parallel operations then share that pool. `parallelFor` waits for all tasks; `parallelForWorkers` also passes the worker index, so callers can keep per-worker state such as a Lua state. Called from work already running on the pool, both run their tasks inline on the calling thread instead of waiting on the pool. `profile.*` and `constants.hpp` hold common profiling and constant definitions. `warnings.*` logs warnings about scanned files and records them for saved scans. `fields.hpp` visits all fields of a struct of the model, for code that treats them alike; `detail/fields.hpp` lists them.

The model is the contract between layers. When adding a field, follow it through the scanner, context merger, JSON serializer, Lua conversion, and output consumers. Keep this directory independent of the CLI, Lua runtime, and template engine.
