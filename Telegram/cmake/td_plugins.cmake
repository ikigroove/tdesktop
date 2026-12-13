# This file is part of Telegram Desktop,
# the official desktop application for the Telegram messaging service.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL

add_library(td_plugins OBJECT)
init_non_host_target(td_plugins)
add_library(tdesktop::td_plugins ALIAS td_plugins)

target_precompile_headers(td_plugins PRIVATE ${src_loc}/plugins/plugins_pch.h)

nice_target_sources(td_plugins ${src_loc}
PRIVATE
    plugins/plugin_api.h
    plugins/plugin_events.cpp
    plugins/plugin_events.h
    plugins/plugin_host.cpp
    plugins/plugin_host.h
    plugins/plugin_install.cpp
    plugins/plugin_install.h
    plugins/plugin_lua.cpp
    plugins/plugin_lua.h
    plugins/plugin_manifest.cpp
    plugins/plugin_manifest.h
    plugins/plugin_runtime.h
    plugins/plugins_pch.h
)

target_include_directories(td_plugins
PUBLIC
    ${src_loc}
)

target_link_libraries(td_plugins
PUBLIC
    tdesktop::td_scheme
    desktop-app::lib_base
    desktop-app::lib_ui
    desktop-app::lib_lua
)
