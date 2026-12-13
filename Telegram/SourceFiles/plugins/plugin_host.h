/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "plugins/plugin_api.h"

#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <memory>
#include <vector>

#include <rpl/rpl.h>

namespace Plugins {

class Runtime;

struct PluginInfo {
	QString id;
	Manifest manifest;
	QString folder;
	QString error;
	bool enabled = false;
	bool loaded = false;
	int blocked = 0;
	int events = 0;
};

class Host final {
public:
	static Host *Instance();

	explicit Host(QString root);
	~Host();

	void start();
	void stop();
	void rescanNow();

	[[nodiscard]] const QString &root() const;
	[[nodiscard]] bool engineEnabled() const;
	bool setEngineEnabled(bool enabled);
	[[nodiscard]] bool hasRequestHook() const;
	[[nodiscard]] bool hasUpdateHook() const;
	[[nodiscard]] bool hasComposeHook() const;
	[[nodiscard]] bool hasKeepDeletedHook() const;
	[[nodiscard]] bool filterRequest(const RequestEvent &event);
	void observeUpdate(const UpdateEvent &event);
	[[nodiscard]] ComposeEvent compose(ComposeEvent event);
	[[nodiscard]] bool keepDeleted(const UpdateEvent &event);

	[[nodiscard]] std::vector<PluginInfo> list() const;
	[[nodiscard]] QJsonObject settings(const QString &id) const;
	bool setEnabled(const QString &id, bool enabled);
	bool setSetting(
		const QString &id,
		const QString &key,
		const QJsonValue &value);
	[[nodiscard]] rpl::producer<> changed() const;
	[[nodiscard]] rpl::producer<> listChanged() const;

private:
	struct Entry {
		QString id;
		Manifest manifest;
		QString folder;
		QJsonObject settings;
		QString error;
		std::unique_ptr<Runtime> runtime;
		bool enabled = false;
		int blocked = 0;
		int events = 0;
	};

	void rescan();
	void refreshHooks();
	void loadPlugin(Entry &entry);
	[[nodiscard]] Entry *find(const QString &id);
	[[nodiscard]] const Entry *find(const QString &id) const;
	[[nodiscard]] bool writeEnabled();
	[[nodiscard]] bool writeSettings(
		const QString &folder,
		const QJsonObject &settings);
	[[nodiscard]] QJsonObject defaults(const Manifest &manifest) const;
	[[nodiscard]] QJsonObject loadSettings(
		const QString &folder,
		const Manifest &manifest) const;

	const QString _root;
	std::vector<Entry> _entries;
	QStringList _enabled;
	bool _engine = true;
	rpl::event_stream<> _changed;
	rpl::event_stream<> _listChanged;
	bool _started = false;
	bool _requestHook = false;
	bool _updateHook = false;
	bool _composeHook = false;
	bool _keepDeletedHook = false;

};

} // namespace Plugins
