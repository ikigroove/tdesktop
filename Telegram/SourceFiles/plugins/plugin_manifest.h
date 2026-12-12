/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "plugins/plugin_api.h"

#include <optional>

namespace Plugins {

[[nodiscard]] bool ValidId(const QString &id);
[[nodiscard]] bool SafeRelativePath(const QString &path);
[[nodiscard]] std::optional<Manifest> ParseManifest(
	const QByteArray &json,
	QString *error);

} // namespace Plugins
