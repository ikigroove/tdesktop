# Telegram Desktop — plugin fork

A fork of [Telegram Desktop][telegram_desktop] with a built-in **Lua plugin
engine**. Everything from upstream works as usual: with no plugins installed
the client behaves exactly like the official one.

## What this fork adds

- **Lua plugin engine.** Plugins are folders with a `plugin.json` manifest and
  a `main.lua` script, sandboxed in Lua 5.4 with a memory budget, an
  instruction budget and no access to `io`, `os`, `package`, `debug` or
  `require`. Five failed calls disable a plugin instead of breaking the client.
- **Plugins page** in Settings: a card per plugin with its icon, name, version,
  author, status, counters (blocked requests, observed events), a toggle, its
  own settings and actions (open folder, remove), plus a master switch for the
  whole engine.
- **Four hooks:**
  | hook | what a plugin can do |
  | --- | --- |
  | `request.before` | block an outgoing request (read receipts, typing, online status, …) |
  | `update.incoming` | observe incoming updates (deleted and edited messages) |
  | `compose.before` | rewrite or cancel a message before it is sent |
  | `deletion.keep` | keep a deleted message in the chat, marked as deleted |
- **Deleted messages stay in chats.** A kept message is drawn dimmed with a
  `deleted` label next to its date, keeps its media and replies, and is written
  to a local archive (`plugins/deleted.json`).
- **Example plugins** in `Telegram/SourceFiles/plugins/examples/`:
  - `ghost` — hides read receipts, typing and online status;
  - `commands` — `/save`, `/echo`, `/deleted` commands, a deletion archive and
    the "keep deleted messages" switch.

## Documentation

| document | what is inside |
| --- | --- |
| [Plugin author contract][plugin_readme] | how to write a plugin: manifest, hooks, `host` operations, examples |
| [Engine reference][plugin_reference] | every type, method and seam of the engine, the full `plugin.json` field table, build integration, current limits |
| [Source atlas][source_atlas] | where the plugin area sits in the codebase |

The engine is deliberately small: it touches about 130 lines across 16 upstream
files (the seams are listed in the reference), and everything else is new files
that upstream does not know about, so porting to a newer version means
resolving a handful of small hunks.

## Installing a plugin

Open **Settings → Plugins** and press **Install plugin**, then pick a `.plugin`
archive (a `.zip` works too). The archive is checked before anything is
extracted: it must contain `plugin.json`, the manifest must parse, and the
script it names must be inside. If a plugin with the same id is already
installed, the client asks whether to replace it.

The plugin is not enabled automatically: switch on **Enable after install**
first if you want that. The same page can **export** an installed plugin back
into a `.plugin` archive with the share button on its card.

An archive is a plain zip with `plugin.json` and `main.lua` at its root (or
inside one wrapping folder); see the [author contract][plugin_readme] for the
manifest format and the [reference][plugin_reference] for the validation rules.

## Building

The build is the same as upstream:

- [Windows](docs/building-win.md)
- [macOS](docs/building-mac.md)
- [Linux](docs/building-linux.md)

The plugin engine needs no extra dependencies: Lua is built from
`Telegram/ThirdParty/lua` as a static library.

The engine has its own test target, which builds and runs without the
application:

```
cmake --build out --config Debug --target test_plugins
out\test_plugins\Debug\test_plugins.exe
```

## Branches

- `plugins` — the plugin engine work described above;
- `dev` — upstream tracking branch.

## License

Licensed under the [GNU General Public License][gpl], version 3. See
[LICENSE](LICENSE). This fork keeps the license of the original project.

[telegram_desktop]: https://desktop.telegram.org
[gpl]: https://www.gnu.org/licenses/gpl-3.0.html
[plugin_readme]: Telegram/SourceFiles/plugins/docs/README.md
[plugin_reference]: Telegram/SourceFiles/plugins/docs/REFERENCE.md
[source_atlas]: Telegram/SourceFiles/AGENTS.md
