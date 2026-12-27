# Spring supplied CMake build file

# deactivate signaling-NANs for this library
remove_flag("-fsignaling-nans")

INCLUDE_DIRECTORIES(BEFORE ../streflop include)

if (HEADLESS_FAST_LUAJIT)
	find_path(LUAJIT_INCLUDE_DIR luajit-2.1/luajit.h
		HINTS /opt/homebrew/opt/luajit/include /usr/local/opt/luajit/include /usr/include
		REQUIRED)
	find_library(LUAJIT_LIBRARY
		NAMES libluajit-5.1.a luajit-5.1 luajit
		HINTS /opt/homebrew/opt/luajit/lib /usr/local/opt/luajit/lib /usr/lib
		REQUIRED)
	message(STATUS "HEADLESS_FAST_LUAJIT: include=${LUAJIT_INCLUDE_DIR} lib=${LUAJIT_LIBRARY}")
	ADD_LIBRARY(lua STATIC EXCLUDE_FROM_ALL "include/LuaUser.cpp")
	if (ENABLE_STREFLOP)
		TARGET_LINK_LIBRARIES(lua PUBLIC ${LUAJIT_LIBRARY} streflop)
	else ()
		TARGET_LINK_LIBRARIES(lua PUBLIC ${LUAJIT_LIBRARY})
	endif ()
	target_include_directories(lua PUBLIC include ${LUAJIT_INCLUDE_DIR})
else ()
SET(luaSources
		"src/lapi.cpp"
		"src/lauxlib.cpp"
		"src/lbaselib.cpp"
		"src/lcode.cpp"
		"src/ldblib.cpp"
		"src/ldebug.cpp"
		"src/ldo.cpp"
		"src/ldump.cpp"
		"src/lfunc.cpp"
		"src/lgc.cpp"
		"src/linit.cpp"
		"src/liolib.cpp"
		"src/llex.cpp"
		"src/lmathlib.cpp"
		"src/lmem.cpp"
		"src/loadlib.cpp"
		"src/lobject.cpp"
		"src/lopcodes.cpp"
		"src/loslib.cpp"
		"src/lparser.cpp"
		"src/lstate.cpp"
		"src/lstring.cpp"
		"src/lstrlib.cpp"
		"src/ltable.cpp"
		"src/ltablib.cpp"
		"src/ltm.cpp"
		"src/lundump.cpp"
		"src/lvm.cpp"
		"src/lzio.cpp"
		"src/print.cpp"
		"src/lua_privileges.cpp"
		"include/LuaUser.cpp"
	)

ADD_LIBRARY(lua STATIC EXCLUDE_FROM_ALL ${luaSources})

if (ENABLE_STREFLOP)
TARGET_LINK_LIBRARIES(lua streflop)
else ()
TARGET_LINK_LIBRARIES(lua)
endif ()

target_include_directories(lua PUBLIC include)

if (UNIX)
	SET_TARGET_PROPERTIES(lua PROPERTIES COMPILE_FLAGS "-DLUA_USE_MKSTEMP ${PIC_FLAG}")
else (UNIX)
	SET_TARGET_PROPERTIES(lua PROPERTIES COMPILE_FLAGS "${PIC_FLAG}")
endif (UNIX)

# Vendored lua has an intentional empty-body loop (lauxlib.cpp shebang skip).
if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
	target_compile_options(lua PRIVATE
		-Wno-empty-body
	)
endif()
endif ()
