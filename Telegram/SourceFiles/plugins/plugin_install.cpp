/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugin_install.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/private/qzipreader_p.h>
#include <QtCore/private/qzipwriter_p.h>

#include <cstring>

#include "base/basic_types.h"
#include "plugins/plugin_manifest.h"

namespace Plugins {
namespace {

constexpr auto kManifestFileName = "plugin.json";
constexpr auto kSettingsFileName = "settings.json";

[[nodiscard]] QString SafeRelativePath(const QString &path) {
	auto result = QString(path).replace(u'\\', u'/');
	while (result.startsWith(u"./"_q)) {
		result = result.mid(2);
	}
	if (result.isEmpty()
		|| result.startsWith(u"/"_q)
		|| result.contains(u":"_q)) {
		return {};
	}
	const auto parts = result.split(u'/', Qt::SkipEmptyParts);
	for (const auto &part : parts) {
		if (part == u".."_q || part == u"."_q) {
			return {};
		}
	}
	return parts.join(u'/');
}

struct ArchiveInfo {
	QString id;
	QString name;
	QString prefix;
	QString error;
	bool exists = false;
	std::vector<QString> files;

};

[[nodiscard]] ArchiveInfo ReadArchive(
		const QString &archivePath,
		const QString &root) {
	auto result = ArchiveInfo();
	auto reader = QZipReader(archivePath);
	if (!reader.isReadable()) {
		result.error = u"This file is not a readable archive."_q;
		return result;
	}
	auto manifestPath = QString();
	for (const auto &info : reader.fileInfoList()) {
		if (info.isDir || info.isSymLink) {
			continue;
		}
		const auto path = SafeRelativePath(info.filePath);
		if (path.isEmpty()) {
			result.error = u"The archive contains an unsafe path."_q;
			return result;
		}
		result.files.push_back(info.filePath);
		if (path == u"plugin.json"_q || path.endsWith(u"/plugin.json"_q)) {
			manifestPath = path;
		}
	}
	if (manifestPath.isEmpty()) {
		result.error = u"The archive has no plugin.json."_q;
		return result;
	}
	result.prefix = manifestPath.left(
		manifestPath.size() - int(strlen(kManifestFileName)));

	auto error = QString();
	const auto manifest = ParseManifest(reader.fileData(manifestPath), &error);
	if (!manifest) {
		result.error = error;
		return result;
	}
	result.id = manifest->id;
	result.name = manifest->name;

	const auto entry = result.prefix + manifest->entry;
	auto entryFound = false;
	for (const auto &file : result.files) {
		if (SafeRelativePath(file) == entry) {
			entryFound = true;
			break;
		}
	}
	if (!entryFound) {
		result.error = u"The archive has no \"%1\"."_q.arg(manifest->entry);
		return result;
	}
	result.exists = QDir(root + u"/"_q + result.id).exists();
	return result;
}

[[nodiscard]] InstallResult MakeResult(const ArchiveInfo &info) {
	auto result = InstallResult();
	result.id = info.id;
	result.name = info.name;
	result.error = info.error;
	result.exists = info.exists;
	return result;
}

[[nodiscard]] bool Extract(
		QZipReader &reader,
		const ArchiveInfo &info,
		const QString &target,
		QString *error) {
	for (const auto &file : info.files) {
		const auto path = SafeRelativePath(file);
		if (!path.startsWith(info.prefix)) {
			continue;
		}
		const auto relative = path.mid(info.prefix.size());
		if (relative.isEmpty()) {
			continue;
		}
		const auto full = target + u"/"_q + relative;
		if (!QDir().mkpath(QFileInfo(full).absolutePath())) {
			*error = u"Could not create \"%1\"."_q.arg(relative);
			return false;
		}
		const auto data = reader.fileData(file);
		auto out = QFile(full);
		if (!out.open(QIODevice::WriteOnly)
			|| out.write(data) != data.size()) {
			*error = u"Could not write \"%1\"."_q.arg(relative);
			return false;
		}
	}
	return true;
}

} // namespace

InstallResult InspectArchive(
		const QString &archivePath,
		const QString &root) {
	return MakeResult(ReadArchive(archivePath, root));
}

InstallResult InstallArchive(
		const QString &archivePath,
		const QString &root,
		bool replaceExisting) {
	const auto info = ReadArchive(archivePath, root);
	auto result = MakeResult(info);
	if (!result.ok()) {
		return result;
	} else if (info.exists && !replaceExisting) {
		result.error = u"A plugin with this id is already installed."_q;
		return result;
	}
	auto reader = QZipReader(archivePath);
	if (!reader.isReadable()) {
		result.error = u"This file is not a readable archive."_q;
		return result;
	}

	const auto target = root + u"/"_q + info.id;
	const auto temp = root + u"/.installing-"_q + info.id;
	QDir(temp).removeRecursively();

	auto keptSettings = QByteArray();
	if (info.exists) {
		auto file = QFile(target + u"/"_q + kSettingsFileName);
		if (file.open(QIODevice::ReadOnly)) {
			keptSettings = file.readAll();
		}
	}

	auto error = QString();
	if (!Extract(reader, info, temp, &error)) {
		QDir(temp).removeRecursively();
		result.error = error;
		return result;
	}
	if (info.exists) {
		QDir(target).removeRecursively();
	}
	if (!QDir().rename(temp, target)) {
		QDir(temp).removeRecursively();
		result.error = u"Could not move the plugin into place."_q;
		return result;
	}
	if (!keptSettings.isEmpty()) {
		auto file = QFile(target + u"/"_q + kSettingsFileName);
		if (file.open(QIODevice::WriteOnly)) {
			file.write(keptSettings);
		}
	}
	result.error.clear();
	return result;
}

bool ExportPlugin(
		const QString &folder,
		const QString &archivePath,
		QString *error) {
	const auto root = QDir(folder).absolutePath();
	if (!QFileInfo(root).isDir()) {
		*error = u"The plugin folder is missing."_q;
		return false;
	}
	auto writer = QZipWriter(archivePath);
	if (writer.status() != QZipWriter::NoError) {
		*error = u"Could not create the archive."_q;
		return false;
	}
	auto iterator = QDirIterator(
		root,
		QDir::Files | QDir::NoDotAndDotDot,
		QDirIterator::Subdirectories);
	while (iterator.hasNext()) {
		const auto path = iterator.next();
		const auto relative = path.mid(root.size() + 1);
		if (relative == kSettingsFileName) {
			continue;
		}
		auto file = QFile(path);
		if (!file.open(QIODevice::ReadOnly)) {
			continue;
		}
		writer.addFile(relative, file.readAll());
	}
	writer.close();
	if (writer.status() != QZipWriter::NoError) {
		*error = u"Could not write the archive."_q;
		return false;
	}
	return true;
}

} // namespace Plugins
