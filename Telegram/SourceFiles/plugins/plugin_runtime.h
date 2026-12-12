/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "plugins/plugin_api.h"

#include <memory>

namespace Plugins {

class Runtime {
public:
	virtual ~Runtime() = default;

	virtual bool start(
		const Manifest &manifest,
		const QString &folder,
		const QJsonObject &settings,
		QString *error) = 0;
	virtual void stop() = 0;

	[[nodiscard]] virtual bool active() const = 0;
	[[nodiscard]] virtual QString error() const = 0;
	[[nodiscard]] virtual bool wants(const QString &hook) const = 0;
	[[nodiscard]] virtual bool keepDeleted(const UpdateEvent &event) = 0;
	[[nodiscard]] virtual RequestDecision request(
		const RequestEvent &event) = 0;
	virtual void update(const UpdateEvent &event) = 0;
	[[nodiscard]] virtual ComposeEvent compose(ComposeEvent event) = 0;
};

} // namespace Plugins
