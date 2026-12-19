# Plugin engine

A plugin is a directory with a manifest and a Lua script. The engine is inert
until `plugins/config.json` lists an id, so a normal install is a normal
Telegram client.

This file is the author-facing contract. The engine's own types, methods and
seams are documented in `REFERENCE.md`.

## Layout

```
<working dir>/plugins/
    config.json          {"enabled": ["ghost"]}
    ghost/
        plugin.json
        main.lua
        settings.json    optional, defaults come from the manifest
        assets/          optional, readable by the plugin through the host
```

`<working dir>` is the application data directory: the portable `tdata` folder
beside the executable, or the per-user application data directory. The engine
does not create `config.json`; create it to enable a plugin.

A plugin is distributed as a `.plugin` archive, which is a zip of that folder:
`plugin.json` and `main.lua` at the archive root, or inside one wrapping
folder. Install it from the Plugins page, or unpack it into `plugins/`
yourself and add the id to `config.json`.

## Manifest

```json
{
  "id": "ghost",
  "name": "Ghost Mode",
  "version": "1.0.0",
  "api": 1,
  "runtime": "lua",
  "entry": "main.lua",
  "author": "you",
  "description": "Hides read receipts, typing and online status.",
  "icon": "icon.png",
  "homepage": "https://example.com/ghost",
  "tags": ["privacy", "receipts"],
  "permissions": ["requests.filter"],
  "hooks": ["request.before"],
  "settings": [
    { "key": "read", "title": "Hide read receipts", "type": "switch", "default": true },
    { "key": "mode", "title": "Mode", "description": "How strict the hiding is.", "type": "choice", "default": "soft", "choices": ["soft", "hard"] }
  ]
}
```

The full field table is in `REFERENCE.md`.

Rules:

- `id` matches `[a-z0-9][a-z0-9._-]{0,63}` and equals the directory name.
- `api` must be `1`. `runtime` is `lua`. `entry` stays inside the plugin
  directory.
- `hooks` is a subset of `request.before`, `update.incoming`,
  `compose.before` and `deletion.keep`. Declaring a hook without the matching
  Lua function is allowed, but the hook then never fires.
- Setting `type` is `switch`, `text`, `choice` or `number`. A stored value of a
  different JSON type is ignored in favour of the default.
- `permissions` is reserved for the future capability checks. The current
  engine grants exactly what the declared hooks expose.

## Script

`main.lua` runs once, on the main thread, inside a sandbox. The sandbox has the
base, string, table, math, utf8 and coroutine libraries, a 32 MB memory budget
and an instruction budget per callback. `io`, `os`, `package`, `debug`,
`dofile`, `loadfile`, `load` and `require` are removed. Five failed callbacks
disable the plugin until restart.

Two globals are provided:

- `settings` is a read-only snapshot of the merged settings table.
- `plugin` has `plugin.id`, `plugin.api` and `plugin.log(...)`, which writes to
  the application log with the plugin id.
- `host` has `host.log(...)` always, and, only when the manifest lists
  `"files"` in `permissions`, `host.write_file(name, text)`,
  `host.append_file(name, text)` and `host.read_file(name)`. A name is a plain
  file name of `[A-Za-z0-9._-]`, at most 64 characters, resolved inside the
  plugin's own directory; nothing outside it is reachable. Writes are capped at
  4 MB, a missing file reads as `nil`.

### `request.before`

Declared as `request.before`. Optional `function on_request(event)`.

`event` has `account` (index of the account, `-1` if unknown) and `method`, the
Telegram method name. Return `"drop"` or `true` to stop the request before it
reaches the network. Any other value allows it.

Supported method names:

| Method | Used for |
| --- | --- |
| `messages.readHistory` | read receipt in a private chat or group |
| `channels.readHistory` | read receipt in a channel |
| `messages.readMentions` | mentions read |
| `messages.readReactions` | reactions read |
| `messages.readMessageContents` | contents read |
| `channels.readMessageContents` | channel contents read |
| `messages.readEncryptedHistory` | secret chat read |
| `messages.readDiscussion` | comments read |
| `messages.readPollVotes` | poll votes read |
| `messages.readSavedHistory` | saved messages read |
| `stories.readStories` | stories read |
| `messages.setTyping` | typing status |
| `messages.setEncryptedTyping` | secret chat typing |
| `account.updateStatus` | online status |

The list is the seam's contract: adding a method is a one-line change in
`plugin_events.cpp`, not a plugin change.

### `update.incoming`

Declared as `update.incoming`. Optional `function on_update(event)`.

`event` has `account`, `type` and `data`. Types:

- `message_deleted`: `data.items` is an array of
  `{ peer, id, date, text, chat_type }`, one entry per removed message, filled
  while the message is still readable. A message the client never received has
  an empty `text`.
- `message_edited`: `data.peer` (string), `data.id` (number) and, when the peer
  is loaded, `data.chat_type`.

Deletions are observed in `Data::Session` right before the items are
destroyed, so a plugin that keeps a local store can still see the message
being removed. There is no way to block an update from a plugin.

### `compose.before`

Declared as `compose.before`. Optional `function on_compose(event)`.

`event` has `account`, `peer` (a string, because a 64-bit id does not fit a Lua
number), `chat_type` (`"user"`, `"group"`, `"channel"` or `"saved"`), `bot` and
`text`. Return a string to replace the text, `false` to cancel sending, or
nothing to keep the message. The hook runs on the field's own send path in both
chat screens, before the text becomes a message, so a cancelled message is
never sent and the field is cleared.

Use `chat_type` to act per chat, for example to skip groups or to treat the
saved messages chat differently:

```lua
function on_compose(event)
	if event.chat_type == "group" then
		return nil
	end
	return "sent from a private chat"
end
```

### `deletion.keep`

Declared as `deletion.keep`. Optional `function on_deleted(event)`.

`event` has `account`, `type` and `data` with a single entry in
`data.items`. Return `true` to keep the message in the chat: it stays visible,
drawn at reduced opacity with a `deleted` label next to its date, and keeps its
media and replies. Return anything else to let it disappear as usual.

The message is kept only until the app is restarted; it is not written to the
local storage yet.

## Example

`examples/ghost` is the reference plugin: copy the directory to
`<working dir>/plugins/ghost`, enable it on the Plugins page, restart.

`examples/commands` shows the compose seam and the host file operations:
`/save text` appends to `saved.txt` in the plugin folder, `/echo text` replaces
the message, `/deleted` replies with the deletion log, and deletions are
appended to `deleted.txt` while the setting is on.

## Settings page

Settings show a Plugins page: every directory under `<working dir>/plugins`
with a manifest, its version, whether it is running, how many requests it has
blocked and how many updates it observed, its error text when it failed to
start, a switch that adds or removes the id in `config.json`, and one switch per
`switch` setting of the manifest, which is written to `settings.json`.

The page is the only UI: the host itself still creates nothing. Everything it
shows comes from `Host::list()`, `Host::settings()`, `Host::setEnabled()` and
`Host::setSetting()`, and every change re-reads the plugins and fires
`Host::changed()`.

## Engine seams

The runtime and the installed plugins survive upstream updates. Only the
following points in the client know about plugins:

- `core/application.cpp` creates and starts the host with
  `cWorkingDir() + "plugins/"`.
- `mtproto/mtp_instance.{h,cpp}` exposes `setRequestFilter`, and
  `main/main_account.cpp` installs the filter for its account.
- `api/api_updates.cpp` calls `Plugins::ObserveUpdate` at the top of
  `Updates::feedUpdate`, and `data/data_session.cpp` calls
  `Plugins::ObserveDeleted` before the removed messages are destroyed.
- `history/history_widget.cpp` and
  `history/view/history_view_chat_section.cpp` call
  `Plugins::ApplyComposeHook` at the top of their `sendTextWithTags`, the one
  funnel both chat screens send typed text through.
- `settings/sections/settings_plugins.cpp` is the Plugins page, registered by
  one button in `settings_main.cpp` and one accessor on `Core::Application`.

Nothing else includes the engine. A future menu seam or compose seam is added
in its owning area and calls the host, never the other way around.

## Upstream API

`plugin_events.cpp` includes the generated `scheme.h` for constructor ids. A
new Telegram layer changes those ids, but the ids are generated from the same
`api.tl` the engine is built with, so the mapping needs no maintenance. If an
update constructor is renamed upstream, the compiler points at the one switch
that needs the new name.

## Current limits

- A plugin is a directory that the Plugins page lists, enables and configures.
  It is distributed as a `.plugin` archive (a zip with `plugin.json` at the
  root) and installed from that page; a `.zip` is accepted as well for now.
  A third-party catalog and installing from a URL are the next step.
- A blocked request is completed locally with `CLIENT_REQUEST_FILTERED`
  through the normal error path, so the client cleans its own state exactly as
  after a network error and no request is sent. A hidden read receipt still
  clears the local unread state.
- `text`, `choice` and `number` settings are shown read-only on the page; only
  `switch` is editable there. Editing the others means editing `settings.json`.
- A plugin cannot read a chat, send a message or show a dialog: the host
  operations are limited to its own files (`write_file`, `append_file`,
  `read_file`). The request, update, compose and deletion hooks are the full
  event surface.
- The update hook observes events that arrive through `Updates::feedUpdate`.
  Updates inside a channel difference are applied elsewhere and will be added
  with the first plugin that needs them.
- `message_deleted` carries the text only for messages the client had loaded;
  a message that was never received is reported without text.
- A kept-deleted message survives until the app is restarted: it is not written
  to the local storage yet, so after a restart it is gone as usual.
