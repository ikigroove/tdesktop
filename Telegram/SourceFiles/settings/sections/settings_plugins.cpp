/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "settings/sections/settings_plugins.h"

#include <QtCore/QDir>

#include "core/application.h"
#include "core/file_utilities.h"
#include "lang/lang_keys.h"
#include "plugins/plugin_host.h"
#include "settings/sections/settings_main.h"
#include "settings/settings_builder.h"
#include "settings/settings_common_session.h"
#include "ui/rp_widget.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

namespace Settings {
namespace {

using namespace Builder;

[[nodiscard]] Plugins::Host *Host() {
	return Core::App().plugins();
}

[[nodiscard]] Plugins::PluginInfo Lookup(const QString &id) {
	const auto host = Host();
	if (!host) {
		return {};
	}
	for (const auto &info : host->list()) {
		if (info.id == id) {
			return info;
		}
	}
	return {};
}

[[nodiscard]] QString TitleLabel(const Plugins::PluginInfo &info) {
	return info.manifest.name.isEmpty() ? info.id : info.manifest.name;
}

[[nodiscard]] QString StatusLabel(const Plugins::PluginInfo &info) {
	if (!info.error.isEmpty()) {
		return tr::lng_settings_plugins_status_failed(
			tr::now,
			lt_error,
			info.error);
	} else if (!info.enabled || !info.loaded) {
		return tr::lng_settings_plugins_status_off(tr::now);
	}
	auto parts = QStringList();
	if (!info.manifest.author.isEmpty()) {
		parts.push_back(info.manifest.author);
	}
	if (!info.manifest.version.isEmpty()) {
		parts.push_back(tr::lng_settings_plugins_status_version(
			tr::now,
			lt_version,
			info.manifest.version));
	}
	parts.push_back(tr::lng_settings_plugins_status_active(tr::now));
	if (info.blocked > 0) {
		parts.push_back(tr::lng_settings_plugins_blocked(
			tr::now,
			lt_count,
			info.blocked));
	}
	if (info.events > 0) {
		parts.push_back(tr::lng_settings_plugins_events(
			tr::now,
			lt_count,
			info.events));
	}
	return parts.join(u" \u00B7 "_q);
}

[[nodiscard]] rpl::producer<QString> StatusValue(
		not_null<Plugins::Host*> host,
		const QString &id) {
	return rpl::single(
		StatusLabel(Lookup(id))
	) | rpl::then(
		host->changed() | rpl::map([=] {
			return StatusLabel(Lookup(id));
		})
	);
}

[[nodiscard]] rpl::producer<bool> EnabledValue(
		not_null<Plugins::Host*> host,
		const QString &id) {
	return rpl::single(
		Lookup(id).enabled
	) | rpl::then(
		host->changed() | rpl::map([=] {
			return Lookup(id).enabled;
		})
	);
}

[[nodiscard]] rpl::producer<bool> SwitchValue(
		not_null<Plugins::Host*> host,
		const QString &id,
		const QString &key) {
	return rpl::single(
		host->settings(id).value(key).toBool()
	) | rpl::then(
		host->changed() | rpl::map([=] {
			return host->settings(id).value(key).toBool();
		})
	);
}

[[nodiscard]] QString SettingValue(
		not_null<Plugins::Host*> host,
		const QString &id,
		const Plugins::Setting &setting) {
	const auto value = host->settings(id).value(setting.key);
	return (setting.type == Plugins::SettingType::Number)
		? QString::number(value.toDouble())
		: value.toVariant().toString();
}

void BuildPluginRows(
		SectionBuilder &builder,
		not_null<Plugins::Host*> host,
		const Plugins::PluginInfo &info) {
	const auto id = info.id;

	const auto toggle = builder.addButton({
		.id = u"plugins/"_q + id + u"/enabled"_q,
		.title = rpl::single(TitleLabel(info)),
		.st = &st::settingsButtonNoIcon,
		.toggled = EnabledValue(host, id),
		.keywords = { u"plugins"_q, id, u"lua"_q },
	});
	if (toggle) {
		toggle->toggledValue(
		) | rpl::filter([=](bool enabled) {
			return (Lookup(id).enabled != enabled);
		}) | rpl::on_next([=](bool enabled) {
			host->setEnabled(id, enabled);
		}, builder.container()->lifetime());
	}
	builder.addDividerText(StatusValue(host, id));
	if (!info.manifest.description.isEmpty()) {
		builder.addDividerText(rpl::single(info.manifest.description));
	}
	if (!info.manifest.homepage.isEmpty()) {
		const auto url = info.manifest.homepage;
		builder.addButton({
			.id = u"plugins/"_q + id + u"/homepage"_q,
			.title = rpl::single(url),
			.st = &st::settingsButtonNoIcon,
			.onClick = [=] {
				File::OpenUrl(url);
			},
			.keywords = { id, u"homepage"_q, u"link"_q },
		});
	}

	builder.scope([&] {
	for (const auto &setting : info.manifest.settings) {
		const auto key = setting.key;
		if (setting.type != Plugins::SettingType::Switch) {
			builder.addButton({
				.id = u"plugins/"_q + id + u"/"_q + key,
				.title = rpl::single(setting.title),
				.st = &st::settingsButtonNoIcon,
				.label = rpl::single(SettingValue(host, id, setting)),
				.keywords = { id, key },
			});
			continue;
		}
		const auto row = builder.addButton({
			.id = u"plugins/"_q + id + u"/"_q + key,
			.title = rpl::single(setting.title),
			.st = &st::settingsButtonNoIcon,
			.toggled = SwitchValue(host, id, key),
			.keywords = { id, key },
		});
		if (row) {
			row->toggledValue(
			) | rpl::filter([=](bool checked) {
				return (host->settings(id).value(key).toBool() != checked);
			}) | rpl::on_next([=](bool checked) {
				host->setSetting(id, key, checked);
			}, builder.container()->lifetime());
		}
	}
	}, EnabledValue(host, id));
}

void BuildPluginsContent(SectionBuilder &builder) {
	const auto host = Host();
	builder.addDividerText(rpl::single(
		tr::lng_settings_plugins_about(tr::now)));
	if (!host) {
		return;
	}
	builder.addButton({
		.id = u"plugins/folder"_q,
		.title = tr::lng_settings_plugins_folder(),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			File::Launch(QDir(host->root()).absolutePath());
		},
		.keywords = { u"plugins"_q, u"folder"_q, u"lua"_q },
	});

	const auto list = host->list();
	if (list.empty()) {
		builder.addDividerText(rpl::single(
			tr::lng_settings_plugins_empty(tr::now)));
		return;
	}
	for (const auto &info : list) {
		builder.addSkip();
		BuildPluginRows(builder, host, info);
	}
	builder.addSkip();
}

class PluginsPage : public Section<PluginsPage> {
public:
	PluginsPage(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

private:
	void setupContent();

};

const auto kMeta = BuildHelper({
	.id = PluginsPage::Id(),
	.parentId = MainId(),
	.title = &tr::lng_settings_plugins,
	.icon = &st::menuIconExperimental,
}, [](SectionBuilder &builder) {
	BuildPluginsContent(builder);
});

PluginsPage::PluginsPage(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

rpl::producer<QString> PluginsPage::title() {
	return tr::lng_settings_plugins();
}

void PluginsPage::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);

	build(content, kMeta.build);

	Ui::ResizeFitChild(this, content);
}

} // namespace

Type PluginsId() {
	return PluginsPage::Id();
}

} // namespace Settings
