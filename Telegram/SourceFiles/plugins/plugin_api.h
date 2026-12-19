/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include "base/basic_types.h"

#include <vector>

namespace Plugins {

inline constexpr int kApiVersion = 1;

enum class SettingType {
	Switch,
	Text,
	Choice,
	Number,
};

struct Setting {
	QString key;
	QString title;
	QString description;
	QString placeholder;
	SettingType type = SettingType::Switch;
	QJsonValue defaultValue;
	QStringList choices;
};

struct Manifest {
	QString id;
	QString name;
	QString version;
	QString author;
	QString description;
	QString icon;
	QString homepage;
	QStringList screenshots;
	QStringList tags;
	int api = 0;
	QString runtime;
	QString entry;
	QStringList permissions;
	QStringList hooks;
	std::vector<Setting> settings;
};

enum class RequestDecision {
	Allow,
	Drop,
};

enum class ChatType {
	User,
	Group,
	Channel,
	Saved,
};

[[nodiscard]] inline QString ChatTypeName(ChatType type) {
	switch (type) {
	case ChatType::Group: return u"group"_q;
	case ChatType::Channel: return u"channel"_q;
	case ChatType::Saved: return u"saved"_q;
	}
	return u"user"_q;
}

struct ChatContext {
	uint64 peer = 0;
	ChatType type = ChatType::User;
	bool bot = false;
};

struct RequestEvent {
	int account = -1;
	QString method;
};

struct UpdateEvent {
	int account = -1;
	QString type;
	QJsonObject data;
};

struct ComposeEvent {
	int account = -1;
	ChatContext chat;
	QString text;
	bool changed = false;
	bool cancelled = false;
};

} // namespace Plugins
