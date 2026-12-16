# This file is part of Telegram Desktop,
# the official desktop application for the Telegram messaging service.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL

add_executable(test_plugins)
init_non_host_target(test_plugins "(tests)")

target_include_directories(test_plugins PRIVATE ${src_loc})

nice_target_sources(test_plugins ${src_loc}
PRIVATE
    tests/test_plugins.cpp
)

target_link_libraries(test_plugins
PRIVATE
    tdesktop::td_plugins
    desktop-app::lib_base
    desktop-app::external_qt
)

set_target_properties(test_plugins PROPERTIES
    EXCLUDE_FROM_ALL TRUE
    EXCLUDE_FROM_DEFAULT_BUILD TRUE
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test_plugins
)
