/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugin_host.h"
#include "plugins/plugin_install.h"
#include "plugins/plugin_manifest.h"

#include "base/basic_types.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>

#include <iostream>

namespace {

int gFailures = 0;

void Check(bool condition, const char *what) {
	if (condition) {
		std::cout << "ok   " << what << '\n';
	} else {
		++gFailures;
		std::cout << "FAIL " << what << '\n';
	}
}

void WriteFile(const QString &path, const QByteArray &data) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly)) {
		Check(false, "fixture file is writable");
		return;
	}
	file.write(data);
}

[[nodiscard]] QByteArray ReadFile(const QString &path) {
	auto file = QFile(path);
	return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

[[nodiscard]] QByteArray Manifest(
		const QString &id,
		const QByteArray &hooks = "[\"compose.before\"]",
		const QByteArray &extra = {}) {
	return QByteArray(
		"{\"id\":\"" + id.toUtf8() + "\","
		"\"name\":\"" + id.toUtf8() + "\","
		"\"version\":\"1.0.0\","
		"\"api\":1,"
		"\"hooks\":" + hooks + ","
		"\"settings\":[{\"key\":\"on\",\"title\":\"On\","
		"\"type\":\"switch\",\"default\":true}],"
		"\"permissions\":[\"files\"]"
		+ extra + "}");
}

void CreatePlugin(
		const QString &root,
		const QString &id,
		const QByteArray &script,
		const QByteArray &manifest = {}) {
	const auto folder = root + u"/"_q + id;
	WriteFile(folder + u"/plugin.json"_q, manifest.isEmpty()
		? Manifest(id)
		: manifest);
	WriteFile(folder + u"/main.lua"_q, script);
}

void TestManifest() {
	auto error = QString();
	Check(
		Plugins::ParseManifest(Manifest(u"good"_q), &error).has_value(),
		"valid manifest parses");
	Check(
		!Plugins::ParseManifest(
			Manifest(u"bad"_q, "[\"unknown.hook\"]"),
			&error).has_value(),
		"unknown hook is rejected");
	Check(
		!Plugins::ParseManifest(
			Manifest(u"bad"_q, "[\"compose.before\"]", ",\"entry\":\"../x.lua\""),
			&error).has_value(),
		"unsafe entry is rejected");
	Check(
		!Plugins::ParseManifest(
			Manifest(u"bad"_q, "[\"compose.before\"]", ",\"icon\":\"../x.png\""),
			&error).has_value(),
		"unsafe icon is rejected");
	Check(
		!Plugins::ParseManifest(
			QByteArray("{\"id\":\"x\",\"name\":\"x\",\"version\":\"1\","
				"\"api\":2}"),
			&error).has_value(),
		"wrong api version is rejected");
}

void TestHost() {
	auto temp = QTemporaryDir();
	Check(temp.isValid(), "temporary root");
	const auto root = temp.path();

	CreatePlugin(root, u"alpha"_q, "function on_compose(e) end");
	WriteFile(root + u"/notaplugin/readme.txt"_q, "junk");
	WriteFile(root + u"/config.json"_q, "{\"enabled\":[]}");

	auto host = Plugins::Host(root);
	host.start();
	Check(host.list().size() == 1, "only folders with plugin.json are listed");
	Check(!host.list().front().enabled, "plugins start disabled");

	Check(host.setEnabled(u"alpha"_q, true), "plugin can be enabled");
	Check(host.list().front().loaded, "enabled plugin is loaded");
	Check(host.hasComposeHook(), "compose hook is reported");
	Check(host.settings(u"alpha"_q).value(u"on"_q).toBool(),
		"settings default is merged");
	Check(!host.setSetting(u"alpha"_q, u"on"_q, u"text"_q),
		"setting type mismatch is rejected");
	Check(host.setSetting(u"alpha"_q, u"on"_q, false),
		"setting change is accepted");
	Check(!host.settings(u"alpha"_q).value(u"on"_q).toBool(),
		"setting change is stored");

	Check(host.setEngineEnabled(false), "engine can be disabled");
	Check(!host.list().front().loaded, "disabled engine loads nothing");
	Check(host.setEngineEnabled(true), "engine can be enabled again");
	Check(host.list().front().loaded, "plugin is loaded again");}

void TestHooks() {
	auto temp = QTemporaryDir();
	const auto root = temp.path();
	CreatePlugin(root, u"hooks"_q, R"(
		function on_compose(event)
			if event.text == "cancel" then
				return false
			elseif event.text == "rewrite" then
				return "rewritten"
			elseif event.text == "context" then
				return event.chat_type .. ":" .. event.peer
			end
		end
		function on_request(event)
			if event.method == "messages.readHistory" then
				return "drop"
			end
		end
		function on_deleted(event)
			return true
		end
	)", Manifest(
		u"hooks"_q,
		"[\"compose.before\",\"request.before\",\"deletion.keep\"]"));

	auto host = Plugins::Host(root);
	host.start();
	Check(host.setEnabled(u"hooks"_q, true), "hooks plugin is enabled");

	auto event = Plugins::ComposeEvent();
	event.chat.peer = 42;
	event.chat.type = Plugins::ChatType::Group;
	event.text = u"keep"_q;
	Check(!host.compose(event).changed, "compose keeps the text by default");
	event.text = u"rewrite"_q;
	Check(host.compose(event).text == u"rewritten"_q,
		"compose can rewrite the text");
	event.text = u"cancel"_q;
	Check(host.compose(event).cancelled, "compose can cancel sending");
	event.text = u"context"_q;
	Check(
		host.compose(event).text == u"group:42"_q,
		"compose receives the chat type and the peer");

	auto request = Plugins::RequestEvent();
	request.method = u"messages.readHistory"_q;
	Check(host.filterRequest(request), "request can be dropped");
	request.method = u"messages.setTyping"_q;
	Check(!host.filterRequest(request), "other requests are allowed");

	auto update = Plugins::UpdateEvent();
	update.type = u"message_deleted"_q;
	Check(host.keepDeleted(update), "deleted message can be kept");
}

void TestFileOperations() {
	auto temp = QTemporaryDir();
	const auto root = temp.path();
	CreatePlugin(root, u"files"_q, R"(
		function on_compose(event)
			host.append_file("saved.txt", event.text)
			local read = host.read_file("saved.txt")
			return tostring(read == event.text)
		end
	)");

	auto host = Plugins::Host(root);
	host.start();
	Check(host.setEnabled(u"files"_q, true), "files plugin is enabled");

	auto event = Plugins::ComposeEvent();
	event.text = QString::fromUtf8("привет");
	const auto result = host.compose(event);
	Check(result.text == u"true"_q,
		"append_file writes the text and read_file returns it");
	Check(
		ReadFile(root + u"/files/saved.txt"_q) == event.text.toUtf8(),
		"file contents are the text, not the file name");
}

void TestSandbox() {
	auto temp = QTemporaryDir();
	const auto root = temp.path();
	CreatePlugin(root, u"sandbox"_q, R"(
		function on_compose(event)
			return tostring(io == nil) .. tostring(os == nil)
				.. tostring(require == nil)
		end
	)");

	auto host = Plugins::Host(root);
	host.start();
	Check(host.setEnabled(u"sandbox"_q, true), "sandbox plugin is enabled");

	auto event = Plugins::ComposeEvent();
	Check(host.compose(event).text == u"truetruetrue"_q,
		"io, os and require are not available");
}

void TestFailures() {
	auto temp = QTemporaryDir();
	const auto root = temp.path();
	CreatePlugin(root, u"broken"_q, R"(
		function on_compose(event)
			error("boom")
		end
	)");

	auto host = Plugins::Host(root);
	host.start();
	Check(host.setEnabled(u"broken"_q, true), "broken plugin is enabled");

	auto event = Plugins::ComposeEvent();
	for (auto i = 0; i != 5; ++i) {
		Check(
			!host.compose(event).changed,
			"a failing plugin does not change the text");
	}
	const auto info = host.list().front();
	Check(!info.loaded, "five failures disable the runtime");
	Check(info.error.contains(u"boom"_q), "the error text is reported");
}

void TestBudget() {
	auto temp = QTemporaryDir();
	const auto root = temp.path();
	CreatePlugin(root, u"loop"_q, R"(
		function on_compose(event)
			while true do end
		end
	)");

	auto host = Plugins::Host(root);
	host.start();
	Check(host.setEnabled(u"loop"_q, true), "looping plugin is enabled");

	auto event = Plugins::ComposeEvent();
	Check(
		!host.compose(event).changed,
		"a looping plugin does not change the text");
	Check(
		host.list().front().error.contains(u"budget"_q),
		"an endless loop is stopped by the instruction budget");
}

void TestInstall() {
	auto temp = QTemporaryDir();
	const auto root = temp.path();
	CreatePlugin(root, u"packed"_q, "function on_compose(e) end");

	const auto archive = temp.path() + u"/packed.plugin"_q;
	auto error = QString();
	Check(
		Plugins::ExportPlugin(root + u"/packed"_q, archive, &error),
		"a plugin folder can be exported");

	const auto inspect = Plugins::InspectArchive(archive, root);
	Check(inspect.ok(), "the exported archive is readable");
	Check(inspect.id == u"packed"_q, "the archive reports its id");
	Check(inspect.exists, "the archive reports an existing plugin");

	const auto other = temp.path() + u"/other"_q;
	QDir().mkpath(other);
	const auto installed = Plugins::InstallArchive(archive, other, false);
	Check(installed.ok(), "the archive can be installed elsewhere");
	Check(
		QFileInfo(other + u"/packed/main.lua"_q).isFile(),
		"the installed plugin has its script");
	Check(
		Plugins::InspectArchive(archive, other).exists,
		"the installed plugin is discovered");

	const auto broken = temp.path() + u"/broken.plugin"_q;
	WriteFile(broken, "not an archive at all");
	Check(
		!Plugins::InspectArchive(broken, other).ok(),
		"a file that is not an archive is rejected");
}

} // namespace

int main(int argc, char **argv) {
	QCoreApplication app(argc, argv);

	TestManifest();
	TestHost();
	TestHooks();
	TestFileOperations();
	TestSandbox();
	TestFailures();
	TestBudget();
	TestInstall();

	std::cout << (gFailures ? "FAILED: " : "PASSED, failures: ")
		<< gFailures << '\n';
	return gFailures ? 1 : 0;
}
