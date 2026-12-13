/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QString>

namespace Plugins {

struct InstallResult {
	QString id;
	QString name;
	QString error;
	bool exists = false;

	[[nodiscard]] bool ok() const {
		return error.isEmpty() && !id.isEmpty();
	}

};

[[nodiscard]] InstallResult InspectArchive(
	const QString &archivePath,
	const QString &root);
[[nodiscard]] InstallResult InstallArchive(
	const QString &archivePath,
	const QString &root,
	bool replaceExisting);
[[nodiscard]] bool ExportPlugin(
	const QString &folder,
	const QString &archivePath,
	QString *error);

} // namespace Plugins
