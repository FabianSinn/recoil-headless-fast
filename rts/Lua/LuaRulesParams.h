/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#ifndef LUA_RULESPARAMS_H
#define LUA_RULESPARAMS_H

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "System/UnorderedMap.hpp"
#include "System/creg/creg_cond.h"

namespace LuaRulesParams
{
	enum {
		RULESPARAMLOS_PRIVATE = 1,  //! only readable by the ally (default)
		RULESPARAMLOS_ALLIED  = 2,  //! readable for ally + ingame allied
		RULESPARAMLOS_INLOS   = 4,  //! readable if the unit is in LOS
		RULESPARAMLOS_TYPED   = 8,  //! readable if the unit is typed (= in radar and was once in LOS)
		RULESPARAMLOS_INRADAR = 16, //! readable if the unit is in radar
		RULESPARAMLOS_PUBLIC  = 32, //! readable for all

		// note: the following constants include all states beneath them (e.g. PRIVATE_MASK includes PUBLIC,ALLIED,INLOS,...)
		RULESPARAMLOS_PRIVATE_MASK = RULESPARAMLOS_PUBLIC | RULESPARAMLOS_INRADAR | RULESPARAMLOS_TYPED | RULESPARAMLOS_INLOS | RULESPARAMLOS_ALLIED | RULESPARAMLOS_PRIVATE,
		RULESPARAMLOS_ALLIED_MASK  = RULESPARAMLOS_PUBLIC | RULESPARAMLOS_INRADAR | RULESPARAMLOS_TYPED | RULESPARAMLOS_INLOS | RULESPARAMLOS_ALLIED,
		RULESPARAMLOS_INLOS_MASK   = RULESPARAMLOS_PUBLIC | RULESPARAMLOS_INRADAR | RULESPARAMLOS_TYPED | RULESPARAMLOS_INLOS,
		RULESPARAMLOS_TYPED_MASK   = RULESPARAMLOS_PUBLIC | RULESPARAMLOS_INRADAR | RULESPARAMLOS_TYPED,
		RULESPARAMLOS_INRADAR_MASK = RULESPARAMLOS_PUBLIC | RULESPARAMLOS_INRADAR,
		RULESPARAMLOS_PUBLIC_MASK  = RULESPARAMLOS_PUBLIC
	};

	struct Param {
		CR_DECLARE_STRUCT(Param)

		int   los = RULESPARAMLOS_PRIVATE;
		std::variant <bool, float, std::string> value;
	};

#ifdef HEADLESS_FAST
	struct FastParams {
		CR_DECLARE_STRUCT(FastParams)

		std::vector<uint32_t> keys;
		std::vector<Param> values;

		static const std::string& KeyName(uint32_t id);

		const Param* Find(std::string_view key) const;
		const Param* FindCStr(const char* cstr) const;
		Param& GetOrCreate(std::string_view key);
		void Erase(std::string_view key);

		void clear() { keys.clear(); values.clear(); }
		size_t size() const { return keys.size(); }
		bool empty() const { return keys.empty(); }
	};

	typedef FastParams Params;
#else
	typedef spring::unordered_map<std::string, Param> Params;
#endif
}

#endif // LUA_RULESPARAMS_H
