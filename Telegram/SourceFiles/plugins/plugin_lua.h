/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "plugins/plugin_runtime.h"

namespace Plugins {

[[nodiscard]] std::unique_ptr<Runtime> CreateLuaRuntime();

} // namespace Plugins
