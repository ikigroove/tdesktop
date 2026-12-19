/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugin_events.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>

#include "base/basic_types.h"
#include "data/data_session.h"
#include "data/data_types.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "settings.h"
#include "plugins/plugin_host.h"

namespace Plugins {
namespace {

using ArchiveKey = std::pair<int, PeerId>;
using ArchiveMap = base::flat_map<
	ArchiveKey,
	base::flat_map<MsgId, ArchivedDeletion>>;

ArchiveMap gArchive;
bool gArchiveLoaded = false;

[[nodiscard]] QString ArchivePath() {
	return cWorkingDir() + u"plugins/deleted.json"_q;
}

void LoadArchive() {
	if (gArchiveLoaded) {
		return;
	}
	gArchiveLoaded = true;
	auto file = QFile(ArchivePath());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto document = QJsonDocument::fromJson(file.readAll());
	if (!document.isArray()) {
		return;
	}
	for (const auto &value : document.array()) {
		const auto record = value.toObject();
		const auto account = record.value(u"account"_q).toInt();
		const auto peer = PeerId(record.value(u"peer"_q).toVariant().toULongLong());
		const auto id = MsgId(record.value(u"id"_q).toVariant().toULongLong());
		if (!id || !peer) {
			continue;
		}
		gArchive[{ account, peer }][id] = ArchivedDeletion{
			.id = id,
			.date = TimeId(record.value(u"date"_q).toInt()),
			.text = record.value(u"text"_q).toString(),
		};
	}
}

void SaveArchive() {
	auto array = QJsonArray();
	for (const auto &[key, records] : gArchive) {
		for (const auto &[id, record] : records) {
			auto object = QJsonObject();
			object.insert(u"account"_q, key.first);
			object.insert(
				u"peer"_q,
				QString::number(qulonglong(key.second.value)));
			object.insert(u"id"_q, QString::number(qulonglong(id.bare)));
			object.insert(u"date"_q, int(record.date));
			object.insert(u"text"_q, record.text);
			array.append(object);
		}
	}
	QDir().mkpath(QFileInfo(ArchivePath()).absolutePath());
	auto file = QSaveFile(ArchivePath());
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	const auto bytes = QJsonDocument(array).toJson(QJsonDocument::Indented);
	file.write(bytes);
	file.commit();
}

[[nodiscard]] QString RequestMethod(mtpTypeId type) {
	switch (type) {
	case mtpc_account_updateStatus:
		return u"account.updateStatus"_q;
	case mtpc_messages_readHistory:
		return u"messages.readHistory"_q;
	case mtpc_messages_readMentions:
		return u"messages.readMentions"_q;
	case mtpc_messages_readReactions:
		return u"messages.readReactions"_q;
	case mtpc_messages_readMessageContents:
		return u"messages.readMessageContents"_q;
	case mtpc_messages_readEncryptedHistory:
		return u"messages.readEncryptedHistory"_q;
	case mtpc_messages_setTyping:
		return u"messages.setTyping"_q;
	case mtpc_messages_setEncryptedTyping:
		return u"messages.setEncryptedTyping"_q;
	case mtpc_channels_readHistory:
		return u"channels.readHistory"_q;
	case mtpc_channels_readMessageContents:
		return u"channels.readMessageContents"_q;
	case mtpc_messages_readDiscussion:
		return u"messages.readDiscussion"_q;
	case mtpc_messages_readPollVotes:
		return u"messages.readPollVotes"_q;
	case mtpc_messages_readSavedHistory:
		return u"messages.readSavedHistory"_q;
	case mtpc_stories_readStories:
		return u"stories.readStories"_q;
	default:
		return {};
	}
}

[[nodiscard]] Plugins::ChatContext ChatContextOf(not_null<PeerData*> peer) {
	auto result = Plugins::ChatContext();
	result.peer = peer->id.value;
	if (peer->isSelf()) {
		result.type = Plugins::ChatType::Saved;
	} else if (peer->isChat() || peer->isMegagroup()) {
		result.type = Plugins::ChatType::Group;
	} else if (peer->isChannel()) {
		result.type = Plugins::ChatType::Channel;
	} else {
		result.type = Plugins::ChatType::User;
		result.bot = peer->isBot();
	}
	return result;
}

void FillEdited(
		UpdateEvent *event,
		not_null<Main::Session*> session,
		const MTPmessage &message) {
	const auto peerId = PeerFromMessage(message);
	event->type = u"message_edited"_q;
	event->data.insert(
		u"peer"_q,
		QString::number(qulonglong(peerId.value)));
	event->data.insert(u"id"_q, double(IdFromMessage(message).bare));
	if (const auto peer = session->data().peerLoaded(peerId)) {
		event->data.insert(
			u"chat_type"_q,
			ChatTypeName(ChatContextOf(peer).type));
	}
}

} // namespace

bool FilterRequest(mtpTypeId type, int account) {
	const auto host = Host::Instance();
	if (!host || !host->hasRequestHook()) {
		return false;
	}
	auto method = RequestMethod(type);
	if (method.isEmpty()) {
		return false;
	}
	auto event = RequestEvent();
	event.account = account;
	event.method = std::move(method);
	return host->filterRequest(event);
}

void ObserveUpdate(
		not_null<Main::Session*> session,
		const MTPUpdate &update) {
	const auto host = Host::Instance();
	if (!host || !host->hasUpdateHook()) {
		return;
	}
	auto event = UpdateEvent();
	event.account = session->account().index();
	switch (update.type()) {
	case mtpc_updateEditMessage: {
		FillEdited(
			&event,
			session,
			update.c_updateEditMessage().vmessage());
	} break;
	case mtpc_updateEditChannelMessage: {
		FillEdited(
			&event,
			session,
			update.c_updateEditChannelMessage().vmessage());
	} break;
	default:
		return;
	}
	host->observeUpdate(event);
}

void ObserveDeleted(
		int account,
		const std::vector<not_null<HistoryItem*>> &items) {
	const auto host = Host::Instance();
	if (!host || !host->hasUpdateHook() || items.empty()) {
		return;
	}
	auto event = UpdateEvent();
	event.account = account;
	event.type = u"message_deleted"_q;
	auto records = QJsonArray();
	for (const auto item : items) {
		const auto id = item->fullId();
		auto record = QJsonObject();
		record.insert(u"peer"_q, QString::number(qulonglong(id.peer.value)));
		record.insert(u"id"_q, double(id.msg.bare));
		record.insert(u"date"_q, double(item->date()));
		record.insert(u"text"_q, item->originalText().text);
		record.insert(
			u"chat_type"_q,
			ChatTypeName(ChatContextOf(item->history()->peer).type));
		records.append(record);
	}
	event.data.insert(u"items"_q, records);
	host->observeUpdate(event);
}

bool ShouldKeepDeleted(int account, not_null<HistoryItem*> item) {
	const auto host = Host::Instance();
	if (!host || !host->hasKeepDeletedHook()) {
		return false;
	}
	const auto id = item->fullId();
	auto record = QJsonObject();
	record.insert(u"peer"_q, QString::number(qulonglong(id.peer.value)));
	record.insert(u"id"_q, double(id.msg.bare));
	record.insert(u"date"_q, double(item->date()));
	record.insert(u"text"_q, item->originalText().text);
	auto event = UpdateEvent();
	event.account = account;
	event.type = u"message_deleted"_q;
	event.data.insert(u"items"_q, QJsonArray{ record });
	return host->keepDeleted(event);
}

void ArchiveDeleted(
		int account,
		PeerId peer,
		MsgId id,
		TimeId date,
		const QString &text) {
	LoadArchive();
	gArchive[{ account, peer }][id] = ArchivedDeletion{
		.id = id,
		.date = date,
		.text = text,
	};
	SaveArchive();
}

std::vector<ArchivedDeletion> ArchivedDeletions(int account, PeerId peer) {
	LoadArchive();
	auto result = std::vector<ArchivedDeletion>();
	const auto i = gArchive.find({ account, peer });
	if (i == end(gArchive)) {
		return result;
	}
	result.reserve(i->second.size());
	for (const auto &[id, record] : i->second) {
		result.push_back(record);
	}
	return result;
}

ComposeResult ApplyComposeHook(
		int account,
		not_null<PeerData*> peer,
		const QString &text) {
	auto result = ComposeResult{ .text = text };
	const auto host = Host::Instance();
	if (!host || !host->hasComposeHook()) {
		return result;
	}
	auto event = ComposeEvent();
	event.account = account;
	event.chat = ChatContextOf(peer);
	event.text = text;
	event = host->compose(std::move(event));
	result.text = std::move(event.text);
	result.changed = event.changed;
	result.cancelled = event.cancelled;
	return result;
}

} // namespace Plugins
