# This file is part of Telegram Desktop,
# the official desktop application for the Telegram messaging service.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL

add_library(lib_lua STATIC)
init_target(lib_lua "(external)")

add_library(desktop-app::lib_lua ALIAS lib_lua)

set(lua_loc ${third_party_loc}/lua)

nice_target_sources(lib_lua ${lua_loc}
PRIVATE
    lapi.c
    lapi.h
    lauxlib.c
    lauxlib.h
    lbaselib.c
    lcode.c
    lcode.h
    lcorolib.c
    lctype.c
    lctype.h
    ldblib.c
    ldebug.c
    ldebug.h
    ldo.c
    ldo.h
    ldump.c
    lfunc.c
    lfunc.h
    lgc.c
    lgc.h
    linit.c
    liolib.c
    ljumptab.h
    llex.c
    llex.h
    llimits.h
    lmathlib.c
    lmem.c
    lmem.h
    loadlib.c
    lobject.c
    lobject.h
    lopcodes.c
    lopcodes.h
    lopnames.h
    loslib.c
    lparser.c
    lparser.h
    lprefix.h
    lstate.c
    lstate.h
    lstring.c
    lstring.h
    lstrlib.c
    ltable.c
    ltable.h
    ltablib.c
    ltm.c
    ltm.h
    lua.h
    luaconf.h
    lualib.h
    lundump.c
    lundump.h
    lutf8lib.c
    lvm.c
    lvm.h
    lzio.c
    lzio.h
)

target_include_directories(lib_lua
PUBLIC
    ${lua_loc}
)

if (MSVC)
    target_compile_options(lib_lua PRIVATE /W0 /WX-)
else()
    target_compile_options(lib_lua PRIVATE -w)
endif()

if (LINUX)
    target_link_libraries(lib_lua PUBLIC m)
endif()
