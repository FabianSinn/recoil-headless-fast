/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include "LuaRulesParams.h"
#include "System/creg/STL_Variant.h"

#ifdef HEADLESS_FAST
#include <deque>
#include <utility>
#endif

using namespace LuaRulesParams;

CR_BIND(Param,)
CR_REG_METADATA(Param, (
	CR_MEMBER(los),
	CR_MEMBER(value)
))

#ifdef HEADLESS_FAST
CR_BIND(FastParams,)
CR_REG_METADATA(FastParams, (
	CR_IGNORED(keys),
	CR_IGNORED(values)
))

namespace {
	constexpr uint32_t kInvalidKeyId = UINT32_MAX;

	struct KeyInterner {
		std::deque<std::string> names;
		std::vector<uint32_t> slots;

		static uint64_t Hash(std::string_view key) noexcept {
			uint64_t h = 14695981039346656037ULL;
			for (unsigned char c : key) {
				h ^= static_cast<uint64_t>(c);
				h *= 1099511628211ULL;
			}
			return h;
		}

		void Rehash(size_t newCap) {
			slots.assign(newCap, kInvalidKeyId);
			const size_t mask = newCap - 1;
			for (uint32_t id = 0, n = static_cast<uint32_t>(names.size()); id < n; ++id) {
				size_t idx = static_cast<size_t>(Hash(names[id])) & mask;
				while (slots[idx] != kInvalidKeyId)
					idx = (idx + 1) & mask;
				slots[idx] = id;
			}
		}

		uint32_t FindWithHash(std::string_view key, uint64_t h) const noexcept {
			if (slots.empty())
				return kInvalidKeyId;
			const size_t mask = slots.size() - 1;
			size_t idx = static_cast<size_t>(h) & mask;
			for (;;) {
				const uint32_t id = slots[idx];
				if (id == kInvalidKeyId)
					return kInvalidKeyId;
				if (names[id] == key)
					return id;
				idx = (idx + 1) & mask;
			}
		}

		uint32_t Find(std::string_view key) const noexcept {
			return FindWithHash(key, Hash(key));
		}

		uint32_t FindCStr(const char* cstr) const noexcept {
			if (slots.empty() || cstr == nullptr)
				return kInvalidKeyId;
			uint64_t h = 14695981039346656037ULL;
			const char* p = cstr;
			while (*p != '\0') {
				h ^= static_cast<uint64_t>(static_cast<unsigned char>(*p++));
				h *= 1099511628211ULL;
			}
			return FindWithHash(std::string_view(cstr, static_cast<size_t>(p - cstr)), h);
		}

		uint32_t Intern(std::string_view key) {
			if (slots.empty())
				Rehash(128);
			else if (names.size() * 2 >= slots.size())
				Rehash(slots.size() * 2);

			const size_t mask = slots.size() - 1;
			size_t idx = static_cast<size_t>(Hash(key)) & mask;
			for (;;) {
				const uint32_t id = slots[idx];
				if (id == kInvalidKeyId) {
					const uint32_t newId = static_cast<uint32_t>(names.size());
					names.emplace_back(key);
					slots[idx] = newId;
					return newId;
				}
				if (names[id] == key)
					return id;
				idx = (idx + 1) & mask;
			}
		}
	};

	KeyInterner gKeyInterner;
}

const std::string& FastParams::KeyName(uint32_t id) {
	return gKeyInterner.names[id];
}

const Param* FastParams::Find(std::string_view key) const {
	if (keys.empty())
		return nullptr;
	const uint32_t id = gKeyInterner.Find(key);
	if (id == kInvalidKeyId)
		return nullptr;
	for (size_t i = 0, n = keys.size(); i < n; ++i) {
		if (keys[i] == id)
			return &values[i];
	}
	return nullptr;
}

const Param* FastParams::FindCStr(const char* cstr) const {
	if (keys.empty() || cstr == nullptr)
		return nullptr;
	const uint32_t id = gKeyInterner.FindCStr(cstr);
	if (id == kInvalidKeyId)
		return nullptr;
	for (size_t i = 0, n = keys.size(); i < n; ++i) {
		if (keys[i] == id)
			return &values[i];
	}
	return nullptr;
}

Param& FastParams::GetOrCreate(std::string_view key) {
	const uint32_t id = gKeyInterner.Intern(key);
	for (size_t i = 0, n = keys.size(); i < n; ++i) {
		if (keys[i] == id)
			return values[i];
	}
	keys.push_back(id);
	values.emplace_back();
	return values.back();
}

void FastParams::Erase(std::string_view key) {
	if (keys.empty())
		return;
	const uint32_t id = gKeyInterner.Find(key);
	if (id == kInvalidKeyId)
		return;
	for (size_t i = 0, n = keys.size(); i < n; ++i) {
		if (keys[i] == id) {
			const size_t last = n - 1;
			if (i != last) {
				keys[i] = keys[last];
				values[i] = std::move(values[last]);
			}
			keys.pop_back();
			values.pop_back();
			return;
		}
	}
}
#endif
