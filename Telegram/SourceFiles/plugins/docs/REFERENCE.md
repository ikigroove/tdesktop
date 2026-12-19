# Plugin engine reference

Detailed reference for the code in `Telegram/SourceFiles/plugins/`. The short
contract for plugin authors is `README.md`; this file documents the engine
itself: every type, method and seam, what it does and what it must not do.

## Invariants

- The engine never receives app pointers, `HistoryItem*`, `MTP::Instance*` or
  session objects. It receives values and returns decisions, so it survives an
  upstream refactor.
- Every hook runs on the main thread. No hook is called from painting, layout
  or a worker.
- A request filter may only `allow` or `drop`. Rewriting a serialized request
  needs a typed seam, not a second serializer.
- Nothing is loaded unless `plugins/config.json` lists the id, so a default
  install behaves exactly like upstream.
- The engine owns no widgets and no phrases. The settings page is the only UI.

## Files

| File | Responsibility |
| --- | --- |
| `plugin_api.h` | Data contract: manifest, settings, request, update and compose events. Depends on Qt value types only. |
| `plugin_manifest.h/.cpp` | Parses and validates `plugin.json`. |
| `plugin_runtime.h` | Abstract runtime interface. A runtime owns no app state. |
| `plugin_lua.h/.cpp` | The Lua 5.4 runtime, its sandbox, limits and host operations. |
| `plugin_host.h/.cpp` | Discovery, `config.json` and `settings.json`, runtimes, counters, hook dispatch. |
| `plugin_install.h/.cpp` | Reading and writing `.plugin` archives: inspection, install and export. |
| `plugin_events.h/.cpp` | The only file that knows the Telegram data model: constructor ids, updates, compose. It is compiled into the app, not into the engine, because it needs `HistoryItem`. |
| `plugins_pch.h` | Precompiled header for the `td_plugins` object library. |
| `examples/ghost/` | Reference plugin for `request.before`. |
| `examples/commands/` | Reference plugin for `compose.before`, `update.incoming` and file operations. |

## Data contract (`plugin_api.h`)

- `kApiVersion` — the only accepted manifest `api` value.
- `SettingType` — `Switch`, `Text`, `Choice`, `Number`.
- `Setting` — `key`, `title`, `description`, `placeholder`, `type`,
  `defaultValue` (`QJsonValue`), `choices` (only for `Choice`).
- `Manifest` — `id`, `name`, `version`, `author`, `description`, `icon`,
  `homepage`, `screenshots`, `tags`, `api`, `runtime`, `entry`,
  `permissions`, `hooks`, `settings`.
- `RequestDecision` — `Allow` or `Drop`.
- `ChatType` — `User`, `Group`, `Channel`, `Saved`, with `ChatTypeName()`
  mapping it to the strings `"user"`, `"group"`, `"channel"`, `"saved"`.
- `ChatContext` — `peer` (the id as a number; Lua receives it as a string,
  because a 64-bit id does not fit a Lua number), `type` and `bot`.
- `RequestEvent` — `account` (index, `-1` when unknown) and `method`
  (Telegram method name, empty when the constructor is not mapped).
- `UpdateEvent` — `account`, `type` and `data` (`QJsonObject`).
- `ComposeEvent` — `account`, `chat` (`ChatContext`), `text`, `changed`,
  `cancelled`.

## Manifest (`plugin_manifest.cpp`)

- `ValidId(id)` — `^[a-z0-9][a-z0-9._-]{0,63}$`. The id must equal the
  directory name.
- `ParseManifest(json, error)` — returns `std::optional<Manifest>`; on failure
  writes a human-readable reason into `error`. It rejects a missing or
  unknown `api`, a runtime other than `lua`, an unsafe `entry` (absolute,
  `..`), an unknown hook, a duplicate hook or setting, an unknown setting
  type, a `Choice` without string `choices`, and a setting without `default`.
- Defaults applied when omitted: `runtime = "lua"`, `entry = "main.lua"`.
- `permissions` is a free-form string list. The engine currently understands
  exactly one value, `files`, which grants the host file operations.

## plugin.json format

One file per plugin, `plugin.json` in the plugin's own directory. It is the
only manifest: there is no second metadata file to keep in sync. Unknown
fields are ignored, so a newer plugin on an older engine and an older plugin
on a newer engine both load.

| field | type | required | meaning |
| --- | --- | --- | --- |
| `id` | string | yes | `^[a-z0-9][a-z0-9._-]{0,63}$`, must equal the directory name |
| `name` | string | yes | display name |
| `version` | string | yes | free-form version, shown on the Plugins page |
| `api` | number | yes | must be `1` (`kApiVersion`) |
| `author` | string | no | shown on the Plugins page |
| `description` | string | no | shown under the plugin row |
| `icon` | string | no | path inside the plugin directory (png/svg), no `..`, no absolute path, no `:` |
| `homepage` | string | no | URL of the plugin's page |
| `screenshots` | array of strings | no | paths inside the plugin directory, same safety rule as `icon` |
| `tags` | array of strings | no | extra search keywords on the Plugins page |
| `runtime` | string | no | `lua`; defaults to `lua` |
| `entry` | string | no | script path inside the directory; defaults to `main.lua`; must not be absolute or contain `..` |
| `permissions` | array of strings | no | currently only `files` |
| `hooks` | array of strings | no | subset of `request.before`, `update.incoming`, `compose.before`, `deletion.keep`; duplicates and unknown names are rejected |
| `settings` | array of objects | no | see below |

Each entry of `settings`:

| field | type | required | meaning |
| --- | --- | --- | --- |
| `key` | string | yes | `^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$`, unique within the plugin |
| `title` | string | yes | label on the Plugins page |
| `type` | string | yes | `switch`, `text`, `choice` or `number` |
| `default` | any JSON value | yes | the value used when `settings.json` has no entry |
| `description` | string | no | extra line under the setting |
| `placeholder` | string | no | hint for `text` and `number` |
| `choices` | array of strings | for `choice` | the allowed values |

A stored value whose JSON type differs from `default` is ignored in favour of
the default, so a hand-edited `settings.json` cannot break a plugin.

## Runtime interface (`plugin_runtime.h`)

- `start(manifest, folder, settings, error)` — creates the state, loads and
  runs the entry script. Returns `false` and fills `error` on any failure.
- `stop()` — destroys the state and resets the failure counters.
- `active()` — `true` while the runtime can still be called. Becomes `false`
  after the failure limit is reached.
- `error()` — the last failure text, empty when there is none. The host shows
  it on the Plugins page.
- `wants(hook)` — whether this runtime handles the hook. The host calls it
  once per plugin to decide whether a hook needs dispatching at all.
- `request(event)` — returns `Allow` or `Drop`.
- `update(event)` — observes an event; returns nothing.
- `compose(event)` — returns the possibly modified event.

## Lua runtime (`plugin_lua.cpp`)

### Sandbox and limits

- `lua_newstate(&LuaAllocate, &_budget)` with a 32 MiB memory budget enforced
  by the allocator; an allocation over the budget fails, which Lua reports as
  an error instead of crashing.
- Opened libraries: base, string, table, math, utf8, coroutine.
- Removed: `io`, `os`, `package`, `debug`, `dofile`, `loadfile`, `load`,
  `loadstring`, `require`, `collectgarbage` and `string.dump`.
- `InstructionHook` aborts a call that executes more than 2 000 000
  instructions (`kInstructionBudget`), so an infinite loop cannot hang the UI.
- `kMaxFailures` (5) failed calls set `_disabled` and the runtime stops being
  called until the plugin is reloaded from the Plugins page.

### Loading

`start()` resolves the entry inside the plugin directory, refuses a path that
escapes it, creates the state, calls `initialize()`, then reads the script
with `QFile` and loads it with `luaL_loadbufferx` (not `luaL_loadfile`, so a
non-ASCII path on Windows works) and runs it with `lua_pcall`. The hook flags
are set only when the manifest declares the hook **and** the script defines
the matching global function.

### Globals

- `settings` — a read-only snapshot of the merged settings table.
- `plugin.id`, `plugin.api`, `plugin.log(...)`.
- `host.log(...)`, and when the manifest lists `"files"` in `permissions`:
  - `host.write_file(name, text)` — truncates and writes. Returns `true`, or
    `nil, message` on failure.
  - `host.append_file(name, text)` — appends. Same return contract.
  - `host.read_file(name)` — returns the contents, or `nil` when the file does
    not exist.
  - `name` must match `[A-Za-z0-9._-]{1,64}`, must not start with `.`, must
    not be `plugin.json` or `settings.json`, must not end with `.lua`, and
    must not be a symlink. Files resolve inside the plugin's own directory,
    so nothing outside it is reachable. A single file is capped at 4 MiB.

### Hook calling conventions

- `on_request(event)` → `true` or `"drop"` blocks the request; anything else
  allows it.
- `on_update(event)` → return value ignored.
- `on_compose(event)` → a string replaces the text, `false` cancels sending,
  nothing keeps the message. The event carries `peer`, `chat_type` (`"user"`,
  `"group"`, `"channel"` or `"saved"`) and `bot`, so a plugin can decide per
  chat instead of globally.
- `on_deleted(event)` → truthy keeps the message in the chat, marked deleted;
  anything else lets it disappear as usual.

Each call is protected by a traceback handler; a Lua error is logged, counted
and reported through `error()`.

## Host (`plugin_host.h/.cpp`)

- `Host::Instance()` — the process-wide host, set by the constructor.
- `Host(root)` — normalizes the root to end with `/`.
- `start()` / `stop()` — scan or drop all plugins. `start()` logs
  `Plugins: loaded N plugin(s) from "..."`.
- `rescan()` — clears the entries, re-reads `config.json`, walks the
  directories, parses each `plugin.json` (a directory without one is not a
  plugin and is skipped), loads the enabled ones and fires `changed()`.
- `loadPlugin(entry)` — merges defaults with `settings.json`, creates the
  runtime, starts it and records the failure text in `entry.error` when it
  fails.
- `refreshHooks()` — recomputes `hasRequestHook()`, `hasUpdateHook()` and
  `hasComposeHook()` from the active runtimes, so an install without plugins
  pays one boolean check per request or update.
- `filterRequest(event)` — asks each interested plugin in order; the first
  `Drop` increments that plugin's `blocked` counter, fires `changed()` and
  returns `true`.
- `observeUpdate(event)` — delivers the event to every interested plugin,
  increments `events` and fires `changed()`.
- `compose(event)` — chains the plugins; a cancelled event stops the chain.
- `list()` — a snapshot per plugin: `id`, `manifest`, `folder`, `error`
  (runtime error first, then load error), `enabled`, `loaded` (runtime is
  active), `blocked`, `events`.
- `settings(id)` — defaults merged with the stored `settings.json`.
- `setEnabled(id, enabled)` — rewrites `config.json`, creates or destroys only
  that runtime, refreshes the hooks and fires `changed()`. Other plugins keep
  running and their counters.
- `setSetting(id, key, value)` — validates the key against the manifest and
  the JSON type against the default, rewrites `settings.json`, reloads only
  that plugin and fires `changed()`.
- `changed()` — `rpl::producer<>`; the settings page rebuilds its labels from
  it.
- `config.json` and `settings.json` are written through `QSaveFile`, so a
  crash cannot leave a half-written file.

## Events bridge (`plugin_events.h/.cpp`)

- `FilterRequest(type, account)` — maps a `mtpTypeId` to a method name and
  asks the host. An unmapped constructor is allowed without touching Lua.
- `ObserveUpdate(session, update)` — turns `updateEditMessage` and
  `updateEditChannelMessage` into `message_edited`, with `peer`, `id` and, when
  the peer is loaded, `chat_type`; deletion updates are not handled here (see
  below).
- `ObserveDeleted(account, items)` — called by `Data::Session` with the
  messages that are about to be destroyed, while their text is still readable.
  Emits `message_deleted` with `data.items`: an array of
  `{ peer, id, date, text, chat_type }`. Messages the client never received
  cannot be archived, because there is nothing to read.
- `ShouldKeepDeleted(account, item)` — asked per message right before it would
  be destroyed; returns the plugin's decision. The event is the same
  `message_deleted` shape with a single entry in `data.items`.
- `ApplyComposeHook(account, peer, text)` — returns `ComposeResult{ text,
  changed, cancelled }`; a no-op when no plugin wants the hook. The peer is
  turned into a `ChatContext` here, so the engine never sees a `PeerData`.

Method names the request filter understands: `account.updateStatus`,
`messages.readHistory`, `messages.readMentions`, `messages.readReactions`,
`messages.readMessageContents`, `messages.readEncryptedHistory`,
`messages.readDiscussion`, `messages.readPollVotes`,
`messages.readSavedHistory`, `messages.setTyping`,
`messages.setEncryptedTyping`, `channels.readHistory`,
`channels.readMessageContents`, `stories.readStories`. Adding one is a single
`case` in `RequestMethod`.

## Client seams

The whole version-bound surface. Nothing else includes the engine.

- `core/application.{h,cpp}` — creates and starts `Plugins::Host` with
  `cWorkingDir() + "plugins/"`, and exposes `Core::App().plugins()`.
- `mtproto/mtp_instance.{h,cpp}` — `setRequestFilter`; `sendRequest` drops a
  filtered request and completes it locally through the normal error path with
  `CLIENT_REQUEST_FILTERED`, so the client's own state is cleaned up exactly as
  after a network error and nothing is sent.
- `main/main_account.{h,cpp}` — `index()` and the per-account filter
  installation.
- `api/api_updates.cpp` — `Plugins::ObserveUpdate` at the top of
  `Updates::feedUpdate`.
- `data/data_session.cpp` — `Plugins::ObserveDeleted` in
  `processMessagesDeleted` and `processNonChannelMessagesDeleted`, before the
  items are destroyed; when `Plugins::ShouldKeepDeleted` says yes, the item is
  marked with `HistoryItem::setDeletedLocally()` instead of being destroyed.
- `history/history_item.h` — the `DeletedLocally` message flag and its
  accessors.
- `history/view/history_view_list_widget.cpp` — paints a kept-deleted message
  at 55% opacity.
- `history/view/history_view_bottom_info.*` — appends the `deleted` label to
  the message's date line.
- `data/data_histories.cpp` — treats `CLIENT_REQUEST_FILTERED` on a read
  request as a local read, so a hidden read receipt still clears the local
  unread state instead of asking the server for the dialog entry again.
- `history/history_widget.cpp` and `history/view/history_view_chat_section.cpp`
  — `Plugins::ApplyComposeHook` at the top of `sendTextWithTags`, the one
  funnel both chat screens send typed text through.
- `settings/sections/settings_main.cpp` and
  `settings/sections/settings_plugins.{h,cpp}` — the Plugins page.

## Installing and exporting plugins (`plugin_install.cpp`)

A plugin is distributed as a **`.plugin` archive**, which is a plain zip: the
manifest `plugin.json` and the script `main.lua` sit at the archive root (or
inside a single wrapping folder). `.zip` is accepted as well, so an archive can
be made with any tool; a release build is expected to accept only `.plugin`.

`InspectArchive(path, root)` reads the archive without extracting anything and
reports the plugin id, its name, and whether that id is already installed.
`InstallArchive(path, root, replaceExisting)` extracts it. The rules:

- the archive must contain `plugin.json`, and the manifest must parse;
- the file named by `entry` must exist inside the archive;
- every path is normalized and rejected if it is absolute, contains `..` or a
  drive separator, so an archive cannot write outside the plugin folder;
- symlink entries are ignored, and files outside the plugin's own folder
  (a wrapping folder or `__MACOSX/` junk) are skipped;
- extraction goes into `plugins/.installing-<id>` first and is renamed into
  `plugins/<id>` only on success, so a failed install leaves nothing behind;
- replacing an existing plugin keeps its `settings.json`.

`ExportPlugin(folder, path, error)` writes the reverse archive. The user's
`settings.json` is not included, so an exported plugin starts with the
manifest defaults on the other side.

## Settings page (`settings_plugins.cpp`)

Built with the standard declarative builder, like every other page:

- `BuildPluginsContent` — the about text, the master engine switch, the
  "Install plugin" button, the "Enable after install" switch and the
  "Open plugins folder" button, then one card per discovered plugin.
- `PluginCard` — a custom `Ui::RpWidget` per plugin: the icon from the
  manifest (or a letter placeholder), the plugin name with the enable toggle,
  `version · author`, the status line (`Active · 2 requests blocked · 3 events`
  or `Failed: ...`), the description, and a row of actions: its own settings,
  open folder, export and remove. The card is added with
  `style::al_justify`, because `Ui::VerticalLayout` only stretches widgets
  added that way; the rest keep a zero natural width and stay invisible.
- `Switch` settings are editable; `Text`, `Choice` and `Number` are shown
  read-only with their current value.
- Installing asks for an archive, inspects it, asks for confirmation when the
  id is already installed, and enables the plugin only when the
  "Enable after install" switch is on.
- All strings come from `lang.strings` (`lng_settings_plugins*`), so the page
  is translated like the rest of the settings.

## Build integration

- `Telegram/cmake/lib_lua.cmake` — `lib_lua` STATIC from
  `Telegram/ThirdParty/lua`, warnings off, linked as
  `desktop-app::lib_lua`.
- `Telegram/cmake/td_plugins.cmake` — `td_plugins` OBJECT with its own PCH,
  linked into the main target and to `lib_base` and `lib_lua` only. The engine
  deliberately has no dependency on the app, the UI or the generated scheme,
  so it can be linked into a test executable.
- `Telegram/CMakeLists.txt` — includes the cmake files, lists
  `settings/sections/settings_plugins.{cpp,h}` and compiles
  `plugins/plugin_events.{cpp,h}` as part of the app: the bridge needs
  `HistoryItem`, which lives in the app, not in a library.
- `Telegram/cmake/test_plugins.cmake` — the `test_plugins` executable, built on
  demand only:

  ```
  cmake --build out --config Debug --target test_plugins
  out\test_plugins\Debug\test_plugins.exe
  ```

  It compiles the engine and one test file and links a small console binary, so
  a change to the engine or to the Lua API is verified in minutes instead of a
  full application build. The app build never depends on it.

## Tests

`tests/test_plugins.cpp` covers, without an application, a session or a UI:

- manifest validation: an unknown hook, an unsafe `entry` or `icon`, a wrong
  `api` version, setting types and defaults;
- discovery: folders without `plugin.json` are not plugins, plugins start
  disabled, enabling loads the runtime, the engine switch loads nothing;
- hooks: `on_request` dropping and allowing, `on_compose` rewriting and
  cancelling, `on_deleted` keeping a message — and that a hook declared in the
  manifest but absent from the script never fires;
- file operations: `append_file`/`read_file` round-trip with UTF-8 text, which
  is the regression test for the argument order bug;
- the sandbox: `io`, `os` and `require` are not reachable;
- limits: five failures disable the runtime and report the error text, and an
  endless loop is stopped by the instruction budget;
- archives: export, inspect, install elsewhere, and rejecting a file that is
  not an archive.

## Debugging

- Log lines: `Plugins: loaded N plugin(s) from "..."`,
  `Plugins: "<id>": <message>` (from `plugin.log`),
  `Plugins: "<id>" failed: <error>`,
  `Plugins: "<id>" disabled after N failures.`
- The Plugins page shows the same information: status, counters and the last
  error, so a failing script is visible without opening the log.
- Files written by a plugin land in that plugin's own directory, for example
  `plugins/commands/deleted.txt`.

## Current limits

- Plugins are distributed as `.plugin` archives and installed from the Plugins
  page. A third-party catalog and installing from a URL are not implemented.
- An archive is not signed or verified in any way: installing one is trusting
  its author, exactly as running the script is.
- Only `switch` settings are editable on the page.
- `message_deleted` carries the text only for messages the client had loaded;
  a message that was never received is reported without text.
- A kept-deleted message survives until the app is restarted: it is not written
  to the local storage yet, so after a restart it is gone as usual.
- There are no host operations beyond the file ones: a plugin cannot read a
  chat, send a message or show a dialog on its own.
