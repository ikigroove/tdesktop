/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "settings/sections/settings_plugins.h"

#include <QtCore/QDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <algorithm>

#include <crl/crl_on_main.h>

#include "core/application.h"
#include "core/file_utilities.h"
#include "lang/lang_keys.h"
#include "plugins/plugin_host.h"
#include "plugins/plugin_install.h"
#include "settings/sections/settings_main.h"
#include "settings/settings_builder.h"
#include "settings/settings_common_session.h"
#include "ui/boxes/confirm_box.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_settings_plugins.h"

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

[[nodiscard]] QString MetaLabel(const Plugins::PluginInfo &info) {
	auto parts = QStringList();
	if (!info.manifest.version.isEmpty()) {
		parts.push_back(tr::lng_settings_plugins_status_version(
			tr::now,
			lt_version,
			info.manifest.version));
	}
	if (!info.manifest.author.isEmpty()) {
		parts.push_back(info.manifest.author);
	}
	return parts.join(u" \u00B7 "_q);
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

[[nodiscard]] QImage LoadIcon(const Plugins::PluginInfo &info) {
	if (info.manifest.icon.isEmpty()) {
		return {};
	}
	return QImage(info.folder + u"/"_q + info.manifest.icon);
}

[[nodiscard]] bool &EnableAfterInstall() {
	static auto result = false;
	return result;
}

void InstallPluginArchive(
		not_null<Window::SessionController*> controller,
		not_null<Plugins::Host*> host,
		const QString &path) {
	const auto inspect = Plugins::InspectArchive(path, host->root());
	if (!inspect.ok()) {
		controller->show(Ui::MakeInformBox(
			tr::lng_settings_plugins_install_failed(
				tr::now,
				lt_error,
				inspect.error)));
		return;
	}
	const auto install = [=](bool replace) {
		const auto result = Plugins::InstallArchive(
			path,
			host->root(),
			replace);
		if (!result.ok()) {
			controller->show(Ui::MakeInformBox(
				tr::lng_settings_plugins_install_failed(
					tr::now,
					lt_error,
					result.error)));
			return;
		}
		host->rescanNow();
		if (EnableAfterInstall()) {
			host->setEnabled(result.id, true);
		}
		controller->showToast(tr::lng_settings_plugins_install_done(
			tr::now,
			lt_name,
			result.name.isEmpty() ? result.id : result.name));
	};
	if (inspect.exists) {
		controller->show(Ui::MakeConfirmBox({
			.text = tr::lng_settings_plugins_install_replace(
				tr::now,
				lt_name,
				inspect.name.isEmpty() ? inspect.id : inspect.name),
			.confirmed = [=](Fn<void()> close) {
				install(true);
				close();
			},
			.confirmText = tr::lng_settings_plugins_install_replace_confirm(),
		}));
	} else {
		install(false);
	}
}

void ChoosePluginArchive(
		not_null<Window::SessionController*> controller,
		not_null<Plugins::Host*> host,
		QWidget *parent) {
	FileDialog::GetOpenPath(
		parent,
		tr::lng_settings_plugins_install(tr::now),
		tr::lng_settings_plugins_install_filter(tr::now),
		[=](FileDialog::OpenResult &&result) {
			if (!result.paths.isEmpty()) {
				InstallPluginArchive(controller, host, result.paths.front());
			}
		});
}

class PluginCard final : public Ui::RpWidget {
public:
	PluginCard(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		not_null<Plugins::Host*> host,
		Plugins::PluginInfo info);

	int resizeGetHeight(int newWidth) override;

private:
	void paintEvent(QPaintEvent *e) override;
	void createSettings();
	void toggleSettings();

	const not_null<Window::SessionController*> _controller;
	const not_null<Plugins::Host*> _host;
	const Plugins::PluginInfo _info;
	const QImage _icon;
	Ui::SettingsButton *_header = nullptr;
	Ui::FlatLabel *_meta = nullptr;
	Ui::FlatLabel *_status = nullptr;
	Ui::FlatLabel *_description = nullptr;
	Ui::IconButton *_settings = nullptr;
	Ui::IconButton *_folder = nullptr;
	Ui::IconButton *_export = nullptr;
	Ui::IconButton *_remove = nullptr;
	Ui::VerticalLayout *_settingsContent = nullptr;
	bool _settingsShown = false;

};

PluginCard::PluginCard(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	not_null<Plugins::Host*> host,
	Plugins::PluginInfo info)
: Ui::RpWidget(parent)
, _controller(controller)
, _host(host)
, _info(std::move(info))
, _icon(LoadIcon(_info)) {
	const auto id = _info.id;

	_header = Ui::CreateChild<Ui::SettingsButton>(
		this,
		rpl::single(TitleLabel(_info)),
		st::settingsButtonNoIcon);
	_header->toggleOn(EnabledValue(_host, id));
	_header->toggledValue(
	) | rpl::filter([=](bool enabled) {
		return (Lookup(id).enabled != enabled);
	}) | rpl::on_next([=](bool enabled) {
		_host->setEnabled(id, enabled);
	}, lifetime());

	_meta = Ui::CreateChild<Ui::FlatLabel>(
		this,
		rpl::single(MetaLabel(_info)),
		st::settingsPluginsMeta);
	_status = Ui::CreateChild<Ui::FlatLabel>(
		this,
		StatusValue(_host, id),
		st::settingsPluginsMeta);
	_description = Ui::CreateChild<Ui::FlatLabel>(
		this,
		rpl::single(_info.manifest.description),
		st::settingsPluginsDescription);
	_description->heightValue(
	) | rpl::on_next([=] {
		crl::on_main(this, [=] { resizeToWidth(width()); });
	}, lifetime());

	_settings = Ui::CreateChild<Ui::IconButton>(
		this,
		st::settingsPluginsAction);
	_settings->setClickedCallback([=] { toggleSettings(); });
	_folder = Ui::CreateChild<Ui::IconButton>(
		this,
		st::settingsPluginsActionFolder);
	_folder->setClickedCallback([=] {
		File::Launch(QDir(_info.folder).absolutePath());
	});
	_export = Ui::CreateChild<Ui::IconButton>(
		this,
		st::settingsPluginsActionExport);
	_export->setClickedCallback([=] {
		const auto folder = _info.folder;
		const auto id = _info.id;
		FileDialog::GetWritePath(
			this,
			tr::lng_settings_plugins_export(tr::now),
			tr::lng_settings_plugins_export_filter(tr::now),
			id + u".plugin"_q,
			[=](QString &&path) {
				auto error = QString();
				if (!Plugins::ExportPlugin(folder, path, &error)) {
					_controller->show(Ui::MakeInformBox(
						tr::lng_settings_plugins_export_failed(
							tr::now,
							lt_error,
							error)));
					return;
				}
				_controller->showToast(
					tr::lng_settings_plugins_export_done(tr::now));
			});
	});
	_remove = Ui::CreateChild<Ui::IconButton>(
		this,
		st::settingsPluginsActionRemove);
	_remove->setClickedCallback([=] {
		const auto id = _info.id;
		const auto folder = _info.folder;
		_controller->show(Ui::MakeConfirmBox({
			.text = tr::lng_settings_plugins_remove_sure(tr::now),
			.confirmed = [=](Fn<void()> close) {
				QDir(folder).removeRecursively();
				_host->setEnabled(id, false);
				_host->rescanNow();
				close();
			},
			.confirmText = tr::lng_settings_plugins_remove(),
		}));
	});

	createSettings();
}

void PluginCard::createSettings() {
	const auto id = _info.id;
	auto hasSettings = false;
	for (const auto &setting : _info.manifest.settings) {
		if (setting.type == Plugins::SettingType::Switch) {
			hasSettings = true;
			break;
		}
	}
	if (!hasSettings) {
		return;
	}
	_settingsContent = Ui::CreateChild<Ui::VerticalLayout>(this);
	_settingsContent->setVisible(false);
	for (const auto &setting : _info.manifest.settings) {
		if (setting.type != Plugins::SettingType::Switch) {
			continue;
		}
		const auto key = setting.key;
		const auto row = _settingsContent->add(
			object_ptr<Ui::SettingsButton>(
				_settingsContent,
				rpl::single(setting.title),
				st::settingsButtonNoIcon));
		row->toggleOn(SwitchValue(_host, id, key));
		row->toggledValue(
		) | rpl::filter([=](bool checked) {
			return (_host->settings(id).value(key).toBool() != checked);
		}) | rpl::on_next([=](bool checked) {
			_host->setSetting(id, key, checked);
		}, _settingsContent->lifetime());
	}
}

void PluginCard::toggleSettings() {
	_settingsShown = !_settingsShown;
	if (_settingsContent) {
		_settingsContent->setVisible(_settingsShown);
	}
	resizeToWidth(width());
	update();
}

int PluginCard::resizeGetHeight(int newWidth) {
	const auto padding = st::settingsPluginsCardPadding;
	const auto inner = newWidth - padding.left() - padding.right();
	const auto iconSize = st::settingsPluginsIconSize;
	const auto headerLeft = padding.left() + iconSize + st::settingsPluginsNameSkip;
	const auto headerWidth = std::max(inner - iconSize - st::settingsPluginsNameSkip, 1);

	_header->resizeToWidth(headerWidth);
	_header->moveToLeft(headerLeft, padding.top());

	auto y = padding.top() + std::max(iconSize, _header->height())
		+ st::settingsPluginsNameSkip;
	_meta->resizeToWidth(inner);
	_meta->moveToLeft(padding.left(), y);
	y += _meta->height() + st::settingsPluginsMetaSkip;

	_status->resizeToWidth(inner);
	_status->moveToLeft(padding.left(), y);
	y += _status->height() + st::settingsPluginsDescriptionSkip;

	if (!_info.manifest.description.isEmpty()) {
		_description->resizeToWidth(inner);
		_description->moveToLeft(padding.left(), y);
		y += _description->height() + st::settingsPluginsDescriptionSkip;
	}

	const auto actionSize = _settings->height();
	_settings->moveToLeft(padding.left(), y);
	_folder->moveToLeft(padding.left() + actionSize, y);
	_export->moveToLeft(padding.left() + actionSize * 2, y);
	_remove->moveToLeft(newWidth - padding.right() - actionSize, y);
	y += actionSize + st::settingsPluginsActionsSkip;

	if (_settingsContent && _settingsShown) {
		_settingsContent->resizeToWidth(inner);
		_settingsContent->moveToLeft(padding.left(), y);
		y += _settingsContent->height();
	}

	const auto result = y + padding.bottom();
	return result;
}

void PluginCard::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = st::settingsPluginsCardRadius;
	p.setPen(Qt::NoPen);
	p.setBrush(st::settingsPluginsCardBg);
	p.drawRoundedRect(rect(), radius, radius);

	if (_icon.isNull()) {
		const auto padding = st::settingsPluginsCardPadding;
		const auto size = st::settingsPluginsIconSize;
		const auto box = QRect(padding.left(), padding.top(), size, size);
		p.setPen(Qt::NoPen);
		p.setBrush(st::settingsPluginsIconBg);
		p.drawRoundedRect(
			box,
			st::settingsPluginsIconRadius,
			st::settingsPluginsIconRadius);
		const auto letter = TitleLabel(_info).left(1).toUpper();
		if (!letter.isEmpty()) {
			p.setPen(st::settingsPluginsMeta.textFg);
			p.setFont(st::settingsPluginsName.style.font);
			p.drawText(box, Qt::AlignCenter, letter);
		}
		return;
	}
	const auto padding = st::settingsPluginsCardPadding;
	const auto size = st::settingsPluginsIconSize;
	auto path = QPainterPath();
	path.addRoundedRect(
		QRectF(padding.left(), padding.top(), size, size),
		st::settingsPluginsIconRadius,
		st::settingsPluginsIconRadius);
	p.setClipPath(path);
	p.drawImage(
		QRect(padding.left(), padding.top(), size, size),
		_icon);
	p.setClipping(false);
}

void BuildPluginsContent(SectionBuilder &builder) {
	const auto host = Host();
	if (!host) {
		return;
	}
	builder.addDividerText(rpl::single(
		tr::lng_settings_plugins_about(tr::now)));

	const auto engine = builder.addButton({
		.id = u"plugins/engine"_q,
		.title = tr::lng_settings_plugins_engine(),
		.st = &st::settingsButtonNoIcon,
		.toggled = rpl::single(
			host->engineEnabled()
		) | rpl::then(
			host->changed() | rpl::map([=] {
				return host->engineEnabled();
			})
		),
		.keywords = { u"plugins"_q, u"engine"_q, u"lua"_q },
	});
	if (engine) {
		engine->toggledValue(
		) | rpl::filter([=](bool enabled) {
			return (host->engineEnabled() != enabled);
		}) | rpl::on_next([=](bool enabled) {
			host->setEngineEnabled(enabled);
		}, builder.container()->lifetime());
	}

	const auto controller = builder.controller();
	const auto container = builder.container();
	builder.addButton({
		.id = u"plugins/install"_q,
		.title = tr::lng_settings_plugins_install(),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			ChoosePluginArchive(controller, host, container);
		},
		.keywords = { u"plugins"_q, u"install"_q, u"lua"_q },
	});

	const auto enableAfter = builder.addButton({
		.id = u"plugins/enable_after_install"_q,
		.title = tr::lng_settings_plugins_install_enable(),
		.st = &st::settingsButtonNoIcon,
		.toggled = rpl::single(EnableAfterInstall()),
		.keywords = { u"plugins"_q, u"install"_q, u"enable"_q },
	});
	if (enableAfter) {
		enableAfter->toggledValue(
		) | rpl::on_next([=](bool enabled) {
			EnableAfterInstall() = enabled;
		}, enableAfter->lifetime());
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
		const auto id = info.id;
		const auto title = TitleLabel(info);
		if (id != list.front().id) {
			builder.addDivider();
		}
		builder.add([=](const WidgetContext &ctx) {
			return SectionBuilder::WidgetToAdd{
				.widget = object_ptr<PluginCard>(
					ctx.container,
					ctx.controller,
					host,
					info),
				.margin = QMargins(0, 0, 0, st::settingsPluginsCardSkip),
				.align = style::al_justify,
			};
		}, [=] {
			return SearchEntry{
				.id = u"plugins/"_q + id,
				.title = title,
				.keywords = { u"plugins"_q, id, u"lua"_q },
			};
		});
	}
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

	const auto host = Core::App().plugins();
	if (host) {
		host->listChanged(
		) | rpl::on_next([=] {
			content->clear();
			build(content, kMeta.build);
			content->resizeToWidth(content->width());
		}, content->lifetime());
	}
}

} // namespace

Type PluginsId() {
	return PluginsPage::Id();
}

} // namespace Settings
