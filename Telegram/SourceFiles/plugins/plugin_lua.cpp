/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugin_lua.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>

#include "base/basic_types.h"
#include "logs.h"
#include "plugins/plugin_runtime.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
} // extern "C"

#include <cstddef>
#include <cstdlib>

namespace Plugins {
namespace {

constexpr auto kMemoryLimit = 32 * 1024 * 1024;
constexpr auto kInstructionBudget = 2000000;
constexpr auto kMaxFailures = 5;

struct Budget {
	std::size_t used = 0;
	std::size_t limit = kMemoryLimit;
};

void *LuaAllocate(
		void *user,
		void *pointer,
		std::size_t oldSize,
		std::size_t newSize) {
	auto &budget = *static_cast<Budget*>(user);
	const auto previous = pointer ? oldSize : 0;
	if (newSize == 0) {
		budget.used = (previous < budget.used)
			? (budget.used - previous)
			: 0;
		std::free(pointer);
		return nullptr;
	}
	const auto grown = (newSize > previous) ? (newSize - previous) : 0;
	if (budget.used + grown > budget.limit) {
		return nullptr;
	}
	const auto result = std::realloc(pointer, newSize);
	if (!result) {
		return nullptr;
	}
	budget.used = (previous < budget.used)
		? (budget.used - previous)
		: 0;
	budget.used += newSize;
	return result;
}

int Traceback(lua_State *state) {
	const auto message = lua_tostring(state, 1);
	luaL_traceback(state, state, message, 1);
	return 1;
}

void InstructionHook(lua_State *state, lua_Debug *) {
	luaL_error(state, "plugin exceeded its instruction budget");
}

void PushString(lua_State *state, const QString &value) {
	const auto utf8 = value.toUtf8();
	lua_pushlstring(state, utf8.constData(), std::size_t(utf8.size()));
}

void PushJson(lua_State *state, const QJsonValue &value) {
	switch (value.type()) {
	case QJsonValue::Null:
		lua_pushnil(state);
		break;
	case QJsonValue::Bool:
		lua_pushboolean(state, value.toBool());
		break;
	case QJsonValue::Double:
		lua_pushnumber(state, value.toDouble());
		break;
	case QJsonValue::String:
		PushString(state, value.toString());
		break;
	case QJsonValue::Array: {
		const auto array = value.toArray();
		lua_createtable(state, int(array.size()), 0);
		auto index = 1;
		for (const auto &entry : array) {
			PushJson(state, entry);
			lua_rawseti(state, -2, index++);
		}
	} break;
	case QJsonValue::Object: {
		const auto object = value.toObject();
		lua_createtable(state, 0, int(object.size()));
		for (const auto &key : object.keys()) {
			PushString(state, key);
			PushJson(state, object.value(key));
			lua_settable(state, -3);
		}
	} break;
	case QJsonValue::Undefined:
	default:
		lua_pushnil(state);
		break;
	}
}

int LuaLog(lua_State *state) {
	const auto id = lua_tostring(state, lua_upvalueindex(1));
	const auto message = luaL_tolstring(state, 1, nullptr);
	LOG(("Plugins: %1: %2").arg(
		QString::fromUtf8(id ? id : ""),
		QString::fromUtf8(message ? message : "")));
	lua_pop(state, 1);
	return 0;
}

constexpr auto kMaxFileSize = std::size_t(4 * 1024 * 1024);

[[nodiscard]] QString SafeFileName(const QString &name) {
	if (name.isEmpty() || name.size() > 64) {
		return {};
	}
	for (const auto &ch : name) {
		const auto digit = (ch >= u'0' && ch <= u'9');
		const auto latin = ((ch >= u'a' && ch <= u'z')
			|| (ch >= u'A' && ch <= u'Z'));
		if (!digit && !latin && ch != u'.' && ch != u'_' && ch != u'-') {
			return {};
		}
	}
	return name.startsWith(u"."_q) ? QString() : name;
}

[[nodiscard]] bool CheckFileArguments(
		lua_State *state,
		const char *folder,
		QString *path) {
	const auto name = lua_tostring(state, 1);
	if (!folder || !name) {
		return false;
	}
	const auto safe = SafeFileName(QString::fromUtf8(name));
	if (safe.isEmpty()) {
		return false;
	}
	*path = QString::fromUtf8(folder) + u"/"_q + safe;
	if (QFileInfo(*path).isSymLink()
		|| safe == u"plugin.json"_q
		|| safe == u"settings.json"_q
		|| safe.endsWith(u".lua"_q, Qt::CaseInsensitive)) {
		return false;
	}
	return true;
}

int FileError(lua_State *state, const char *message) {
	lua_pushnil(state);
	lua_pushstring(state, message);
	return 2;
}

int LuaAppendFile(lua_State *state) {
	const auto folder = lua_tostring(state, lua_upvalueindex(1));
	auto size = std::size_t(0);
	const auto text = luaL_checklstring(state, 2, &size);
	auto path = QString();
	if (!CheckFileArguments(state, folder, &path)
		|| size > kMaxFileSize) {
		return FileError(state, "usage: host.append_file(name, text)");
	}
	auto file = QFile(path);
	if (file.size() + qint64(size) > qint64(kMaxFileSize)) {
		return FileError(state, "plugin file exceeds 4 MiB");
	}
	if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) {
		return FileError(state, "could not open a plugin file");
	}
	const auto written = file.write(text, qint64(size));
	const auto flushed = file.flush();
	if (written != qint64(size) || !flushed) {
		return FileError(state, "could not write a plugin file");
	}
	lua_pushboolean(state, true);
	return 1;
}

int LuaWriteFile(lua_State *state) {
	const auto folder = lua_tostring(state, lua_upvalueindex(1));
	auto size = std::size_t(0);
	const auto text = luaL_checklstring(state, 2, &size);
	auto path = QString();
	if (!CheckFileArguments(state, folder, &path)
		|| size > kMaxFileSize) {
		return FileError(state, "usage: host.write_file(name, text)");
	}
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return FileError(state, "could not open a plugin file");
	}
	const auto written = file.write(text, qint64(size));
	const auto flushed = file.flush();
	if (written != qint64(size) || !flushed) {
		return FileError(state, "could not write a plugin file");
	}
	lua_pushboolean(state, true);
	return 1;
}

int LuaReadFile(lua_State *state) {
	const auto folder = lua_tostring(state, lua_upvalueindex(1));
	auto path = QString();
	if (!CheckFileArguments(state, folder, &path)) {
		return FileError(state, "usage: host.read_file(name)");
	}
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		lua_pushnil(state);
		return 1;
	}
	const auto bytes = file.read(qint64(kMaxFileSize));
	lua_pushlstring(state, bytes.constData(), std::size_t(bytes.size()));
	return 1;
}

class LuaRuntime final : public Runtime {
public:
	~LuaRuntime() override;

	bool start(
		const Manifest &manifest,
		const QString &folder,
		const QJsonObject &settings,
		QString *error) override;
	void stop() override;

	[[nodiscard]] bool active() const override { return _state && !_disabled; }
	[[nodiscard]] QString error() const override { return _error; }
	[[nodiscard]] bool wants(const QString &hook) const override;
	[[nodiscard]] bool keepDeleted(const UpdateEvent &event) override;
	[[nodiscard]] RequestDecision request(
		const RequestEvent &event) override;
	void update(const UpdateEvent &event) override;
	[[nodiscard]] ComposeEvent compose(ComposeEvent event) override;

private:
	void initialize(
		const Manifest &manifest,
		const QString &folder,
		const QJsonObject &settings);
	[[nodiscard]] bool hasFunction(const char *name) const;
	void armBudget();
	void fail(const QString &error);
	[[nodiscard]] QString takeError();

	lua_State *_state = nullptr;
	Budget _budget;
	QString _id;
	QString _error;
	bool _request = false;
	bool _update = false;
	bool _compose = false;
	bool _keepDeleted = false;
	int _failures = 0;
	bool _disabled = false;

};

LuaRuntime::~LuaRuntime() {
	stop();
}

bool LuaRuntime::start(
		const Manifest &manifest,
		const QString &folder,
		const QJsonObject &settings,
		QString *error) {
	stop();

	const auto folderInfo = QFileInfo(folder);
	const auto root = folderInfo.absoluteFilePath();
	const auto entry = QFileInfo(
		QDir(root).absoluteFilePath(manifest.entry));
	if (!entry.exists()
		|| !entry.isFile()
		|| !entry.absoluteFilePath().startsWith(root + u"/"_q)) {
		*error = u"Entry \"%1\" is missing."_q.arg(manifest.entry);
		return false;
	}

	_id = manifest.id;
	_state = lua_newstate(&LuaAllocate, &_budget);
	if (!_state) {
		*error = u"Could not create a Lua state."_q;
		return false;
	}
	initialize(manifest, folder, settings);
	armBudget();

	auto script = QFile(entry.absoluteFilePath());
	if (!script.open(QIODevice::ReadOnly)) {
		*error = u"Could not open entry \"%1\"."_q.arg(manifest.entry);
		stop();
		return false;
	}
	const auto bytes = script.readAll();
	auto status = luaL_loadbufferx(
		_state,
		bytes.constData(),
		std::size_t(bytes.size()),
		("@" + entry.absoluteFilePath()).toUtf8().constData(),
		nullptr);
	if (status == LUA_OK) {
		status = lua_pcall(_state, 0, 0, 0);
	}
	if (status != LUA_OK) {
		*error = takeError();
		stop();
		return false;
	}

	_request = manifest.hooks.contains(u"request.before"_q)
		&& hasFunction("on_request");
	_update = manifest.hooks.contains(u"update.incoming"_q)
		&& hasFunction("on_update");
	_compose = manifest.hooks.contains(u"compose.before"_q)
		&& hasFunction("on_compose");
	_keepDeleted = manifest.hooks.contains(u"deletion.keep"_q)
		&& hasFunction("on_deleted");
	armBudget();
	return true;
}

void LuaRuntime::stop() {
	if (_state) {
		lua_close(_state);
		_state = nullptr;
	}
	_budget = Budget();
	_request = _update = _compose = _keepDeleted = false;
	_failures = 0;
	_disabled = false;
	_error.clear();
}

void LuaRuntime::initialize(
		const Manifest &manifest,
		const QString &folder,
		const QJsonObject &settings) {
	luaL_openlibs(_state);

	const auto blocked = {
		"io",
		"os",
		"package",
		"debug",
		"dofile",
		"loadfile",
		"load",
		"loadstring",
		"require",
		"collectgarbage",
	};
	for (const auto name : blocked) {
		lua_pushnil(_state);
		lua_setglobal(_state, name);
	}
	lua_getglobal(_state, "string");
	if (lua_istable(_state, -1)) {
		lua_pushnil(_state);
		lua_setfield(_state, -2, "dump");
	}
	lua_pop(_state, 1);

	PushJson(_state, QJsonValue(settings));
	lua_setglobal(_state, "settings");

	lua_createtable(_state, 0, 3);
	PushString(_state, manifest.id);
	lua_setfield(_state, -2, "id");
	lua_pushinteger(_state, kApiVersion);
	lua_setfield(_state, -2, "api");
	PushString(_state, manifest.id);
	lua_pushcclosure(_state, &LuaLog, 1);
	lua_setfield(_state, -2, "log");
	lua_setglobal(_state, "plugin");

	const auto files = manifest.permissions.contains(u"files"_q);
	lua_createtable(_state, 0, files ? 4 : 1);
	PushString(_state, manifest.id);
	lua_pushcclosure(_state, &LuaLog, 1);
	lua_setfield(_state, -2, "log");
	if (files) {
		PushString(_state, folder);
		lua_pushcclosure(_state, &LuaWriteFile, 1);
		lua_setfield(_state, -2, "write_file");
		PushString(_state, folder);
		lua_pushcclosure(_state, &LuaAppendFile, 1);
		lua_setfield(_state, -2, "append_file");
		PushString(_state, folder);
		lua_pushcclosure(_state, &LuaReadFile, 1);
		lua_setfield(_state, -2, "read_file");
	}
	lua_setglobal(_state, "host");
}

bool LuaRuntime::hasFunction(const char *name) const {
	lua_getglobal(_state, name);
	const auto result = lua_isfunction(_state, -1);
	lua_pop(_state, 1);
	return result;
}

void LuaRuntime::armBudget() {
	lua_sethook(
		_state,
		&InstructionHook,
		LUA_MASKCOUNT,
		kInstructionBudget);
}

void LuaRuntime::fail(const QString &error) {
	_error = error;
	LOG(("Plugins: \"%1\" failed: %2").arg(_id, error));
	if (++_failures >= kMaxFailures && !_disabled) {
		_disabled = true;
		LOG(("Plugins: \"%1\" disabled after %2 failures.").arg(
			_id).arg(_failures));
	}
}

QString LuaRuntime::takeError() {
	const auto message = lua_tostring(_state, -1);
	auto result = QString::fromUtf8(message ? message : "unknown error");
	lua_pop(_state, 1);
	return result;
}

bool LuaRuntime::wants(const QString &hook) const {
	return (hook == u"request.before"_q && _request)
		|| (hook == u"update.incoming"_q && _update)
		|| (hook == u"compose.before"_q && _compose)
		|| (hook == u"deletion.keep"_q && _keepDeleted);
}

bool LuaRuntime::keepDeleted(const UpdateEvent &event) {
	if (!_state || _disabled || !_keepDeleted) {
		return false;
	}
	const auto base = lua_gettop(_state);
	armBudget();
	lua_pushcfunction(_state, &Traceback);
	lua_getglobal(_state, "on_deleted");
	if (!lua_isfunction(_state, -1)) {
		lua_settop(_state, base);
		return false;
	}
	lua_createtable(_state, 0, 3);
	lua_pushinteger(_state, event.account);
	lua_setfield(_state, -2, "account");
	PushString(_state, event.type);
	lua_setfield(_state, -2, "type");
	PushJson(_state, QJsonValue(event.data));
	lua_setfield(_state, -2, "data");
	if (lua_pcall(_state, 1, 1, base + 1) != LUA_OK) {
		fail(takeError());
		lua_settop(_state, base);
		return false;
	}
	const auto result = (lua_toboolean(_state, -1) != 0);
	lua_settop(_state, base);
	return result;
}

RequestDecision LuaRuntime::request(const RequestEvent &event) {
	if (!_state || _disabled || !_request) {
		return RequestDecision::Allow;
	}
	const auto base = lua_gettop(_state);
	armBudget();
	lua_pushcfunction(_state, &Traceback);
	lua_getglobal(_state, "on_request");
	if (!lua_isfunction(_state, -1)) {
		lua_settop(_state, base);
		return RequestDecision::Allow;
	}
	lua_createtable(_state, 0, 2);
	lua_pushinteger(_state, event.account);
	lua_setfield(_state, -2, "account");
	PushString(_state, event.method);
	lua_setfield(_state, -2, "method");
	if (lua_pcall(_state, 1, 1, base + 1) != LUA_OK) {
		fail(takeError());
		lua_settop(_state, base);
		return RequestDecision::Allow;
	}
	auto result = RequestDecision::Allow;
	if (lua_isboolean(_state, -1) && lua_toboolean(_state, -1)) {
		result = RequestDecision::Drop;
	} else if (const auto text = lua_tostring(_state, -1)) {
		if (QString::fromUtf8(text) == u"drop"_q) {
			result = RequestDecision::Drop;
		}
	}
	lua_settop(_state, base);
	return result;
}

void LuaRuntime::update(const UpdateEvent &event) {
	if (!_state || _disabled || !_update) {
		return;
	}
	const auto base = lua_gettop(_state);
	armBudget();
	lua_pushcfunction(_state, &Traceback);
	lua_getglobal(_state, "on_update");
	if (!lua_isfunction(_state, -1)) {
		lua_settop(_state, base);
		return;
	}
	lua_createtable(_state, 0, 3);
	lua_pushinteger(_state, event.account);
	lua_setfield(_state, -2, "account");
	PushString(_state, event.type);
	lua_setfield(_state, -2, "type");
	PushJson(_state, QJsonValue(event.data));
	lua_setfield(_state, -2, "data");
	if (lua_pcall(_state, 1, 0, base + 1) != LUA_OK) {
		fail(takeError());
	}
	lua_settop(_state, base);
}

ComposeEvent LuaRuntime::compose(ComposeEvent event) {
	if (!_state || _disabled || !_compose) {
		return event;
	}
	const auto base = lua_gettop(_state);
	armBudget();
	lua_pushcfunction(_state, &Traceback);
	lua_getglobal(_state, "on_compose");
	if (!lua_isfunction(_state, -1)) {
		lua_settop(_state, base);
		return event;
	}
	lua_createtable(_state, 0, 5);
	lua_pushinteger(_state, event.account);
	lua_setfield(_state, -2, "account");
	PushString(_state, QString::number(qulonglong(event.chat.peer)));
	lua_setfield(_state, -2, "peer");
	PushString(_state, ChatTypeName(event.chat.type));
	lua_setfield(_state, -2, "chat_type");
	lua_pushboolean(_state, event.chat.bot);
	lua_setfield(_state, -2, "bot");
	PushString(_state, event.text);
	lua_setfield(_state, -2, "text");
	if (lua_pcall(_state, 1, 1, base + 1) != LUA_OK) {
		fail(takeError());
		lua_settop(_state, base);
		return event;
	}
	if (lua_isboolean(_state, -1) && !lua_toboolean(_state, -1)) {
		event.cancelled = true;
	} else if (lua_isstring(_state, -1)) {
		const auto text = QString::fromUtf8(lua_tostring(_state, -1));
		if (text != event.text) {
			event.text = text;
			event.changed = true;
		}
	}
	lua_settop(_state, base);
	return event;
}

} // namespace

std::unique_ptr<Runtime> CreateLuaRuntime() {
	return std::make_unique<LuaRuntime>();
}

} // namespace Plugins
