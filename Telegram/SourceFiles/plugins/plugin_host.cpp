/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugin_host.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>

#include "base/basic_types.h"
#include "logs.h"
#include "plugins/plugin_lua.h"
#include "plugins/plugin_manifest.h"
#include "plugins/plugin_runtime.h"

#include <utility>

namespace Plugins {
namespace {

Host *gInstance = nullptr;

[[nodiscard]] QString NormalizeRoot(QString root) {
	return root.endsWith(u"/"_q) ? root : (root + u"/"_q);
}

[[nodiscard]] QStringList EnabledPlugins(const QString &root) {
	auto result = QStringList();
	auto file = QFile(root + u"config.json"_q);
	if (!file.open(QIODevice::ReadOnly)) {
		return result;
	}
	const auto document = QJsonDocument::fromJson(file.readAll());
	if (!document.isObject()) {
		return result;
	}
	for (const auto &value : document.object().value(u"enabled"_q).toArray()) {
		if (value.isString()) {
			result.push_back(value.toString());
		}
	}
	return result;
}

[[nodiscard]] bool EngineEnabled(const QString &root) {
	auto file = QFile(root + u"config.json"_q);
	if (!file.open(QIODevice::ReadOnly)) {
		return true;
	}
	const auto document = QJsonDocument::fromJson(file.readAll());
	if (!document.isObject()) {
		return true;
	}
	const auto value = document.object().value(u"engine"_q);
	return value.isUndefined() ? true : value.toBool();
}

[[nodiscard]] bool WriteJson(
		const QString &path,
		const QJsonObject &object) {
	if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
		return false;
	}
	auto file = QSaveFile(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return false;
	}
	const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Indented);
	return file.write(bytes) == bytes.size() && file.commit();
}

} // namespace

Host::Host(QString root)
: _root(NormalizeRoot(std::move(root))) {
	gInstance = this;
}

Host::~Host() {
	stop();
	if (gInstance == this) {
		gInstance = nullptr;
	}
}

Host *Host::Instance() {
	return gInstance;
}

void Host::start() {
	if (_started) {
		return;
	}
	_started = true;
	rescan();

	auto loaded = 0;
	for (const auto &entry : _entries) {
		if (entry.runtime) {
			++loaded;
		}
	}
	if (loaded > 0) {
		LOG(("Plugins: loaded %1 plugin(s) from \"%2\".").arg(
			loaded).arg(_root));
	}
}

void Host::stop() {
	if (!_started && _entries.empty()) {
		_requestHook = _updateHook = _composeHook = _keepDeletedHook = false;
		return;
	}
	_started = false;
	_entries.clear();
	_requestHook = _updateHook = _composeHook = _keepDeletedHook = false;
	_changed.fire({});
}

void Host::rescanNow() {
	rescan();
}

void Host::rescan() {
	_entries.clear();
	_requestHook = _updateHook = _composeHook = _keepDeletedHook = false;
	_enabled = EnabledPlugins(_root);
	_engine = EngineEnabled(_root);

	const auto folders = QDir(_root).entryInfoList(
		QDir::Dirs | QDir::NoDotAndDotDot);
	_entries.reserve(folders.size());
	for (const auto &info : folders) {
		auto entry = Entry();
		entry.id = info.fileName();
		if (!ValidId(entry.id)) {
			continue;
		}
		entry.folder = info.absoluteFilePath();
		entry.enabled = _enabled.contains(entry.id) && _engine;

		auto file = QFile(entry.folder + u"/plugin.json"_q);
		if (!file.open(QIODevice::ReadOnly)) {
			continue;
		}
		auto error = QString();
		auto manifest = ParseManifest(file.readAll(), &error);
		if (!manifest) {
			entry.error = error;
		} else if (manifest->id != entry.id) {
			entry.error = u"Folder declares id \"%1\"."_q.arg(
				manifest->id);
		} else {
			entry.manifest = std::move(*manifest);
		}
		if (entry.enabled) {
			loadPlugin(entry);
		}
		_entries.push_back(std::move(entry));
	}
	_changed.fire({});
	_listChanged.fire({});
}

void Host::loadPlugin(Entry &entry) {
	if (!entry.error.isEmpty()) {
		return;
	}
	entry.settings = loadSettings(entry.folder, entry.manifest);
	auto runtime = CreateLuaRuntime();
	auto error = QString();
	if (!runtime->start(
			entry.manifest,
			entry.folder,
			entry.settings,
			&error)) {
		LOG(("Plugins: \"%1\" failed to start: %2").arg(entry.id, error));
		entry.error = error;
		return;
	}
	_requestHook = _requestHook
		|| runtime->wants(u"request.before"_q);
	_updateHook = _updateHook
		|| runtime->wants(u"update.incoming"_q);
	_composeHook = _composeHook
		|| runtime->wants(u"compose.before"_q);
	_keepDeletedHook = _keepDeletedHook
		|| runtime->wants(u"deletion.keep"_q);
	entry.runtime = std::move(runtime);
}

void Host::refreshHooks() {
	_requestHook = _updateHook = _composeHook = _keepDeletedHook = false;
	for (const auto &entry : _entries) {
		if (!entry.runtime || !entry.runtime->active()) {
			continue;
		}
		_requestHook = _requestHook || entry.runtime->wants(u"request.before"_q);
		_updateHook = _updateHook || entry.runtime->wants(u"update.incoming"_q);
		_composeHook = _composeHook || entry.runtime->wants(u"compose.before"_q);
		_keepDeletedHook = _keepDeletedHook
			|| entry.runtime->wants(u"deletion.keep"_q);
	}
}

QJsonObject Host::defaults(const Manifest &manifest) const {
	auto result = QJsonObject();
	for (const auto &setting : manifest.settings) {
		result.insert(setting.key, setting.defaultValue);
	}
	return result;
}

QJsonObject Host::loadSettings(
		const QString &folder,
		const Manifest &manifest) const {
	auto result = defaults(manifest);
	auto file = QFile(folder + u"/settings.json"_q);
	if (!file.open(QIODevice::ReadOnly)) {
		return result;
	}
	const auto document = QJsonDocument::fromJson(file.readAll());
	if (!document.isObject()) {
		return result;
	}
	const auto stored = document.object();
	for (const auto &setting : manifest.settings) {
		const auto value = stored.value(setting.key);
		if (value.isUndefined()) {
			continue;
		}
		if (value.type() == setting.defaultValue.type()) {
			result.insert(setting.key, value);
		}
	}
	return result;
}

bool Host::writeEnabled() {
	auto array = QJsonArray();
	for (const auto &id : _enabled) {
		array.append(id);
	}
	auto object = QJsonObject();
	object.insert(u"engine"_q, _engine);
	object.insert(u"enabled"_q, array);
	return WriteJson(_root + u"config.json"_q, object);
}

bool Host::writeSettings(
		const QString &folder,
		const QJsonObject &settings) {
	return WriteJson(folder + u"/settings.json"_q, settings);
}

Host::Entry *Host::find(const QString &id) {
	for (auto &entry : _entries) {
		if (entry.id == id) {
			return &entry;
		}
	}
	return nullptr;
}

const Host::Entry *Host::find(const QString &id) const {
	for (const auto &entry : _entries) {
		if (entry.id == id) {
			return &entry;
		}
	}
	return nullptr;
}

bool Host::hasRequestHook() const {
	return _requestHook;
}

bool Host::hasUpdateHook() const {
	return _updateHook;
}

bool Host::hasComposeHook() const {
	return _composeHook;
}

bool Host::hasKeepDeletedHook() const {
	return _keepDeletedHook;
}

const QString &Host::root() const {
	return _root;
}

bool Host::engineEnabled() const {
	return _engine;
}

bool Host::setEngineEnabled(bool enabled) {
	if (_engine == enabled) {
		return true;
	}
	_engine = enabled;
	if (!writeEnabled()) {
		_engine = !enabled;
		return false;
	}
	rescan();
	return true;
}

bool Host::filterRequest(const RequestEvent &event) {
	if (!_requestHook) {
		return false;
	}
	for (auto &entry : _entries) {
		if (!entry.runtime || !entry.runtime->wants(u"request.before"_q)) {
			continue;
		}
		const auto before = entry.runtime->error();
		const auto decision = entry.runtime->request(event);
		if (before != entry.runtime->error()) {
			_changed.fire({});
		}
		if (decision == RequestDecision::Drop) {
			++entry.blocked;
			_changed.fire({});
			return true;
		}
	}
	return false;
}

void Host::observeUpdate(const UpdateEvent &event) {
	if (!_updateHook) {
		return;
	}
	for (auto &entry : _entries) {
		if (entry.runtime && entry.runtime->wants(u"update.incoming"_q)) {
			++entry.events;
			entry.runtime->update(event);
			_changed.fire({});
		}
	}
}

bool Host::keepDeleted(const UpdateEvent &event) {
	if (!_keepDeletedHook) {
		return false;
	}
	for (auto &entry : _entries) {
		if (entry.runtime
			&& entry.runtime->active()
			&& entry.runtime->wants(u"deletion.keep"_q)
			&& entry.runtime->keepDeleted(event)) {
			return true;
		}
	}
	return false;
}

ComposeEvent Host::compose(ComposeEvent event) {
	for (auto &entry : _entries) {
		if (!entry.runtime || !entry.runtime->wants(u"compose.before"_q)) {
			continue;
		}
		++entry.events;
		event = entry.runtime->compose(std::move(event));
		_changed.fire({});
		if (event.cancelled) {
			break;
		}
	}
	return event;
}

std::vector<PluginInfo> Host::list() const {
	auto result = std::vector<PluginInfo>();
	result.reserve(_entries.size());
	for (const auto &entry : _entries) {
		auto info = PluginInfo();
		info.id = entry.id;
		info.manifest = entry.manifest;
		info.folder = entry.folder;
		info.error = entry.runtime && !entry.runtime->error().isEmpty()
			? entry.runtime->error()
			: entry.error;
		info.enabled = entry.enabled;
		info.loaded = entry.runtime && entry.runtime->active();
		info.blocked = entry.blocked;
		info.events = entry.events;
		result.push_back(std::move(info));
	}
	return result;
}

QJsonObject Host::settings(const QString &id) const {
	const auto entry = find(id);
	if (!entry || entry->manifest.id.isEmpty()) {
		return {};
	}
	return loadSettings(entry->folder, entry->manifest);
}

bool Host::setEnabled(const QString &id, bool enabled) {
	const auto entry = find(id);
	if (!entry || (entry->enabled == enabled)) {
		return true;
	} else if (enabled) {
		_enabled.push_back(id);
	} else {
		_enabled.removeAll(id);
	}
	if (!writeEnabled()) {
		if (enabled) {
			_enabled.removeAll(id);
		} else {
			_enabled.push_back(id);
		}
		return false;
	}
	entry->enabled = enabled;
	entry->runtime = nullptr;
	if (!entry->manifest.id.isEmpty()) {
		entry->error.clear();
	}
	if (enabled) {
		loadPlugin(*entry);
	}
	refreshHooks();
	_changed.fire({});
	return true;
}

bool Host::setSetting(
		const QString &id,
		const QString &key,
		const QJsonValue &value) {
	const auto entry = find(id);
	if (!entry) {
		return false;
	}
	auto matched = (const Setting*)nullptr;
	for (const auto &setting : entry->manifest.settings) {
		if (setting.key == key) {
			matched = &setting;
			break;
		}
	}
	if (!matched || matched->defaultValue.type() != value.type()) {
		return false;
	}
	auto stored = QJsonObject();
	{
		auto file = QFile(entry->folder + u"/settings.json"_q);
		if (file.open(QIODevice::ReadOnly)) {
			const auto document = QJsonDocument::fromJson(file.readAll());
			if (document.isObject()) {
				stored = document.object();
			}
		}
	}
	stored.insert(key, value);
	if (!writeSettings(entry->folder, stored)) {
		return false;
	}
	entry->runtime = nullptr;
	if (!entry->manifest.id.isEmpty()) {
		entry->error.clear();
	}
	if (entry->enabled) {
		loadPlugin(*entry);
	}
	refreshHooks();
	_changed.fire({});
	return true;
}

rpl::producer<> Host::changed() const {
	return _changed.events();
}

rpl::producer<> Host::listChanged() const {
	return _listChanged.events();
}

} // namespace Plugins
