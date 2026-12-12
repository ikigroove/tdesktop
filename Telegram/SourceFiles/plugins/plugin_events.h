/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"
#include "mtproto/core_types.h"
#include "scheme.h"

#include <vector>

class HistoryItem;

namespace Plugins {

void ObserveDeleted(
	int account,
	const std::vector<not_null<HistoryItem*>> &items);

[[nodiscard]] bool FilterRequest(mtpTypeId type, int account);
void ObserveUpdate(int account, const MTPUpdate &update);
[[nodiscard]] bool ShouldKeepDeleted(
	int account,
	not_null<HistoryItem*> item);

struct ComposeResult {
	QString text;
	bool changed = false;
	bool cancelled = false;
};

[[nodiscard]] ComposeResult ApplyComposeHook(
	int account,
	const QString &text);

} // namespace Plugins
