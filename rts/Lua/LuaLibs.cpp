/* This file is part of the Recoil engine (GPL v2 or later), see LICENSE.html */

#include "LuaLibs.h"

#include "LuaIO.h"
#include "lib/lua/include/LuaInclude.h"

#include <initializer_list>

static void RemoveMethods(lua_State* L, const char *lib, const std::initializer_list <const char *> &methods)
{
	lua_getglobal(L, lib);
	for (const auto &method : methods) {
		lua_pushstring(L, method);
		lua_pushnil(L);
		lua_rawset(L, -3);
	}
	lua_pop(L, 1);
}

namespace LuaLibs {

	void OpenSynced(lua_State* L, bool registerCreg)
	{
		if (registerCreg) {
			SPRING_LUA_OPEN_LIB(L, luaopen_base);
			SPRING_LUA_OPEN_LIB(L, luaopen_math);
			SPRING_LUA_OPEN_LIB(L, luaopen_table);
			SPRING_LUA_OPEN_LIB(L, luaopen_string);
		} else {
			LUA_OPEN_LIB(L, luaopen_base);
			LUA_OPEN_LIB(L, luaopen_math);
			LUA_OPEN_LIB(L, luaopen_table);
			LUA_OPEN_LIB(L, luaopen_string);
		}
#ifdef HEADLESS_FAST_LUAJIT
		static const bool jitEnabled = []() {
			const char* s = std::getenv("HEADLESS_FAST_LUAJIT_JIT");
			return (s != nullptr) && (s[0] == '1');
		}();
		if (jitEnabled) {
			LUA_OPEN_LIB(L, luaopen_jit);
			const char* optEnv = std::getenv("HEADLESS_FAST_LUAJIT_OPT");
			std::string optCmd = "if jit and jit.opt then jit.opt.start(";
			if (optEnv != nullptr && optEnv[0] != '\0') {
				const char* p = optEnv;
				bool first = true;
				while (*p) {
					const char* c = std::strchr(p, ',');
					if (!first) optCmd += ",";
					first = false;
					optCmd += "'";
					if (c) { optCmd.append(p, c - p); p = c + 1; }
					else   { optCmd.append(p); break; }
					optCmd += "'";
				}
			} else {
				optCmd += "'hotloop=150','hotexit=30','tryside=2','maxtrace=8000','maxrecord=12000','maxmcode=16384','sizemcode=1024'";
			}
			optCmd += ") end";
			if (luaL_dostring(L, optCmd.c_str()) != 0)
				lua_pop(L, 1);
			// Keep synced global namespace clean
			lua_pushnil(L);
			lua_setglobal(L, "jit");
		}
#endif
	}

	void OpenUnsynced(lua_State* L)
	{
		OpenSynced(L, false);
		LUA_OPEN_LIB(L, luaopen_io);
		LUA_OPEN_LIB(L, luaopen_os);
		LUA_OPEN_LIB(L, luaopen_debug);

		lua_set_fopen (L, LuaIO::fopen);
		lua_set_system(L, LuaIO::system);
		lua_set_remove(L, LuaIO::remove);
		lua_set_rename(L, LuaIO::rename);

		RemoveMethods(L, "io",
			{ "popen"
		});
		RemoveMethods(L, "os",
			{ "exit"
			, "execute"
			, "tmpname"
			, "getenv"
		});
#ifdef HEADLESS_FAST_LUAJIT
		lua_getglobal(L, "math");
		if (lua_istable(L, -1)) {
			lua_pushcfunction(L, spring_lua_unsynced_rand);
			lua_setfield(L, -2, "random");
			lua_pushcfunction(L, spring_lua_unsynced_srand);
			lua_setfield(L, -2, "randomseed");
		}
		lua_pop(L, 1);
#endif
	}

} // namespace LuaLibs