/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugin_manifest.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonParseError>
#include <QtCore/QRegularExpression>

#include "base/basic_types.h"

#include <utility>

namespace Plugins {
namespace {

[[nodiscard]] bool ReadString(
		const QJsonObject &object,
		const QString &key,
		QString *value,
		bool required,
		QString *error) {
	const auto parsed = object.value(key);
	if (parsed.isUndefined() || parsed.isNull()) {
		if (required) {
			*error = u"Missing \"%1\"."_q.arg(key);
			return false;
		}
		return true;
	} else if (!parsed.isString()) {
		*error = u"\"%1\" must be a string."_q.arg(key);
		return false;
	}
	*value = parsed.toString();
	return true;
}

[[nodiscard]] bool ReadStringList(
		const QJsonObject &object,
		const QString &key,
		QStringList *values,
		QString *error) {
	const auto parsed = object.value(key);
	if (parsed.isUndefined() || parsed.isNull()) {
		return true;
	} else if (!parsed.isArray()) {
		*error = u"\"%1\" must be an array."_q.arg(key);
		return false;
	}
	for (const auto &entry : parsed.toArray()) {
		if (!entry.isString()) {
			*error = u"\"%1\" must contain strings."_q.arg(key);
			return false;
		}
		values->push_back(entry.toString());
	}
	return true;
}

[[nodiscard]] std::optional<SettingType> ParseSettingType(
		const QString &value) {
	if (value == u"switch"_q) {
		return SettingType::Switch;
	} else if (value == u"text"_q) {
		return SettingType::Text;
	} else if (value == u"choice"_q) {
		return SettingType::Choice;
	} else if (value == u"number"_q) {
		return SettingType::Number;
	}
	return std::nullopt;
}

[[nodiscard]] bool ValidKey(const QString &key) {
	static const auto expression = QRegularExpression(
		u"^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$"_q);
	return expression.match(key).hasMatch();
}

[[nodiscard]] bool ParseSetting(
		const QJsonValue &value,
		Setting *setting,
		QString *error) {
	if (!value.isObject()) {
		*error = u"Every setting must be an object."_q;
		return false;
	}
	const auto object = value.toObject();
	if (!ReadString(object, u"key"_q, &setting->key, true, error)
		|| !ReadString(object, u"title"_q, &setting->title, true, error)
		|| !ReadString(
			object,
			u"description"_q,
			&setting->description,
			false,
			error)
		|| !ReadString(
			object,
			u"placeholder"_q,
			&setting->placeholder,
			false,
			error)) {
		return false;
	} else if (!ValidKey(setting->key)) {
		*error = u"Invalid setting key \"%1\"."_q.arg(setting->key);
		return false;
	}
	auto type = QString();
	if (!ReadString(object, u"type"_q, &type, true, error)) {
		return false;
	}
	const auto parsed = ParseSettingType(type);
	if (!parsed) {
		*error = u"Unknown setting type \"%1\"."_q.arg(type);
		return false;
	}
	setting->type = *parsed;

	const auto defaultValue = object.value(u"default"_q);
	if (defaultValue.isUndefined()) {
		*error = u"Setting \"%1\" has no default."_q.arg(setting->key);
		return false;
	}
	setting->defaultValue = defaultValue;

	if (setting->type == SettingType::Choice) {
		const auto choices = object.value(u"choices"_q);
		if (!choices.isArray()) {
			*error = u"Choice setting \"%1\" needs \"choices\"."_q.arg(
				setting->key);
			return false;
		}
		for (const auto &choice : choices.toArray()) {
			if (!choice.isString()) {
				*error = u"Choices of \"%1\" must be strings."_q.arg(
					setting->key);
				return false;
			}
			setting->choices.push_back(choice.toString());
		}
	}
	return true;
}

[[nodiscard]] bool ReadSettings(
		const QJsonObject &object,
		std::vector<Setting> *settings,
		QString *error) {
	const auto value = object.value(u"settings"_q);
	if (value.isUndefined() || value.isNull()) {
		return true;
	} else if (!value.isArray()) {
		*error = u"\"settings\" must be an array."_q;
		return false;
	}
	for (const auto &entry : value.toArray()) {
		auto setting = Setting();
		if (!ParseSetting(entry, &setting, error)) {
			return false;
		}
		for (const auto &existing : *settings) {
			if (existing.key == setting.key) {
				*error = u"Duplicate setting \"%1\"."_q.arg(setting.key);
				return false;
			}
		}
		settings->push_back(std::move(setting));
	}
	return true;
}

[[nodiscard]] bool ReadHooks(
		const QJsonObject &object,
		QStringList *hooks,
		QString *error) {
	const auto value = object.value(u"hooks"_q);
	if (value.isUndefined() || value.isNull()) {
		return true;
	} else if (!value.isArray()) {
		*error = u"\"hooks\" must be an array."_q;
		return false;
	}
	const auto known = QStringList{
		u"request.before"_q,
		u"update.incoming"_q,
		u"compose.before"_q,
		u"deletion.keep"_q,
	};
	for (const auto &entry : value.toArray()) {
		if (!entry.isString()) {
			*error = u"Hooks must be strings."_q;
			return false;
		}
		const auto hook = entry.toString();
		if (!known.contains(hook)) {
			*error = u"Unknown hook \"%1\"."_q.arg(hook);
			return false;
		} else if (hooks->contains(hook)) {
			*error = u"Duplicate hook \"%1\"."_q.arg(hook);
			return false;
		}
		hooks->push_back(hook);
	}
	return true;
}

} // namespace

bool ValidId(const QString &id) {
	static const auto expression = QRegularExpression(
		u"^[a-z0-9][a-z0-9._-]{0,63}$"_q);
	return expression.match(id).hasMatch();
}

bool SafeRelativePath(const QString &path) {
	return path.isEmpty()
		|| (!path.startsWith(u"/"_q)
			&& !path.startsWith(u"\\"_q)
			&& !path.contains(u":"_q)
			&& !path.contains(u".."_q));
}

std::optional<Manifest> ParseManifest(const QByteArray &json, QString *error) {
	auto result = Manifest();
	auto document = QJsonDocument();
	auto parseError = QJsonParseError();
	document = QJsonDocument::fromJson(json, &parseError);
	if (parseError.error != QJsonParseError::NoError) {
		*error = u"Invalid JSON: %1."_q.arg(parseError.errorString());
		return std::nullopt;
	} else if (!document.isObject()) {
		*error = u"The manifest must be an object."_q;
		return std::nullopt;
	}
	const auto object = document.object();
	if (!ReadString(object, u"id"_q, &result.id, true, error)
		|| !ReadString(object, u"name"_q, &result.name, true, error)
		|| !ReadString(object, u"version"_q, &result.version, true, error)
		|| !ReadString(
			object,
			u"author"_q,
			&result.author,
			false,
			error)
		|| !ReadString(
			object,
			u"description"_q,
			&result.description,
			false,
			error)
		|| !ReadString(
			object,
			u"runtime"_q,
			&result.runtime,
			false,
			error)
		|| !ReadString(
			object,
			u"entry"_q,
			&result.entry,
			false,
			error)) {
		return std::nullopt;
	}
	if (!ValidId(result.id)) {
		*error = u"Invalid plugin id \"%1\"."_q.arg(result.id);
		return std::nullopt;
	}

	const auto api = object.value(u"api"_q);
	if (!api.isDouble()) {
		*error = u"Missing \"api\"."_q;
		return std::nullopt;
	}
	result.api = api.toInt();
	if (result.api != kApiVersion) {
		*error = u"Plugin api %1, expected %2."_q.arg(result.api).arg(
			kApiVersion);
		return std::nullopt;
	}

	if (result.runtime.isEmpty()) {
		result.runtime = u"lua"_q;
	} else if (result.runtime != u"lua"_q) {
		*error = u"Unknown runtime \"%1\"."_q.arg(result.runtime);
		return std::nullopt;
	}
	if (result.entry.isEmpty()) {
		result.entry = u"main.lua"_q;
	} else if (result.entry.startsWith(u"/"_q)
		|| result.entry.startsWith(u".."_q)
		|| result.entry.contains(u".."_q)) {
		*error = u"Unsafe entry path \"%1\"."_q.arg(result.entry);
		return std::nullopt;
	}

	if (!ReadString(object, u"icon"_q, &result.icon, false, error)
		|| !ReadString(object, u"homepage"_q, &result.homepage, false, error)
		|| !ReadStringList(
			object,
			u"screenshots"_q,
			&result.screenshots,
			error)
		|| !ReadStringList(object, u"tags"_q, &result.tags, error)) {
		return std::nullopt;
	}
	if (!SafeRelativePath(result.icon)) {
		*error = u"Unsafe icon path \"%1\"."_q.arg(result.icon);
		return std::nullopt;
	}
	for (const auto &screenshot : result.screenshots) {
		if (!SafeRelativePath(screenshot)) {
			*error = u"Unsafe screenshot path \"%1\"."_q.arg(screenshot);
			return std::nullopt;
		}
	}

	const auto permissions = object.value(u"permissions"_q);
	if (!permissions.isUndefined() && !permissions.isNull()) {
		if (!permissions.isArray()) {
			*error = u"\"permissions\" must be an array."_q;
			return std::nullopt;
		}
		for (const auto &entry : permissions.toArray()) {
			if (!entry.isString()) {
				*error = u"Permissions must be strings."_q;
				return std::nullopt;
			}
			result.permissions.push_back(entry.toString());
		}
	}

	if (!ReadHooks(object, &result.hooks, error)
		|| !ReadSettings(object, &result.settings, error)) {
		return std::nullopt;
	}
	return result;
}

} // namespace Plugins
