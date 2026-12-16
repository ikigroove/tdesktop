# plugins - plugin engine

A plugin is a directory under `<working dir>/plugins/<id>` with `plugin.json`,
`main.lua`, optional `settings.json` and assets. `plugins/config.json` lists the
enabled ids. Nothing is loaded unless it is listed there, so a default install
behaves exactly like upstream.

## Modules

- `plugin_api.h` - the data contract: manifest, settings, request, update and
  compose events. It may depend on Qt value types only, never on app classes.
- `plugin_manifest.cpp` - parses and validates `plugin.json`. It rejects an
  unknown api version, runtime, hook or setting type, an unsafe entry path and
  any key that is not a valid id.
- `plugin_runtime.h` - the runtime interface. A runtime owns no app state and
  only receives events.
- `plugin_lua.cpp` - the Lua 5.4 runtime. It creates a state with a fixed
  memory budget, opens base, string, table, math, utf8 and coroutine, removes
  `io`, `os`, `package`, `debug`, `dofile`, `loadfile`, `load`, `require` and
  `collectgarbage`, and installs an instruction-count hook before every call.
  Its only host operations are `host.write_file`, `host.append_file` and
  `host.read_file`, granted by the `files` permission and confined to the
  plugin's own directory. Failures are isolated: five failed calls disable the
  runtime.
- `plugin_host.cpp` - scans `plugins/`, merges manifest defaults with
  `settings.json`, starts runtimes for enabled ids and dispatches events. It
  owns `config.json` and `settings.json` writes through `setEnabled()` and
  `setSetting()`, counts blocked requests and observed updates per plugin, and
  reports everything through `list()` and `changed()`. Lookups are gated by
  `hasRequestHook()` and `hasUpdateHook()`, so an install without plugins pays
  one boolean check.
- `plugin_events.cpp` - the only file that knows the Telegram data model: it
  maps request constructors to method names, turns deletion and edition
  updates into events, answers `deletion.keep` per message and applies the
  compose hook. Deletions are captured in `Data::Session` before the items are
  destroyed, so the event carries the message text. Everything it cannot name
  is ignored. It is compiled into the app target, not into `td_plugins`,
  because it needs `HistoryItem`; the engine itself stays free of app types.

The engine is covered by `test_plugins` (`cmake/test_plugins.cmake`), which
builds and runs without the application:

```
cmake --build out --config Debug --target test_plugins
out\test_plugins\Debug\test_plugins.exe
```

Add a check there for every engine or Lua API change; the app build never
depends on it.

`docs/REFERENCE.md` documents every type, method and seam of the engine, and
`docs/README.md` is the plugin author's contract.

## Invariants

- Plugins never receive app pointers, `HistoryItem*`, `MTP::Instance*` or
  session objects. They receive values and return decisions, so the runtime
  survives an upstream refactor.
- A hook runs on the main thread. No hook is called from painting, layout or a
  worker, because a script must never extend a frame.
- A request filter may only `allow` or `drop`. Rewriting a serialized request
  needs a typed seam, not a second serializer.
- Settings keys are exactly the manifest keys. Unknown keys in
  `settings.json` are ignored, and defaults always come from the manifest.
- The host never loads a plugin that is not listed in `config.json`, and it
  never creates UI for one. The settings page that lists, enables and
  configures plugins is `settings/sections/settings_plugins.cpp`: it reads
  `list()` and `settings()` and calls `setEnabled()` and `setSetting()`, so the
  engine stays free of widgets and phrases.

## Adding a hook

1. Add the event struct to `plugin_api.h` and the hook name to the known list
   in `plugin_manifest.cpp`.
2. Add a `wants()` branch to `plugin_lua.cpp` and the calling convention to the
   plugin API documentation.
3. Add the seam in the owning area. `mtproto` exposes request filtering through
   `MTP::Instance::setRequestFilter`, so it keeps knowing nothing about
   plugins; `api/api_updates.cpp` calls `Plugins::ObserveUpdate`;
   `data/data_session.cpp` calls `Plugins::ObserveDeleted`; the two
   `sendTextWithTags` in `history/` call `Plugins::ApplyComposeHook`.
4. Extend `examples/` and the hook table in `docs/README.md`.

## Porting to a new Telegram version

The seams are listed in `docs/README.md` and are the whole version-bound
surface.
When an upstream change breaks one, fix the seam, not the runtime: the
manifest, the Lua API and installed plugins do not change. Keep the list short
and prefer one seam in a central trace over several in feature code.
