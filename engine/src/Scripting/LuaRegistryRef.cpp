#include "Blackthorn/Scripting/LuaRegistryRef.hpp"

#include <utility>

#include "Blackthorn/Scripting/LuaScript.hpp"

namespace Blackthorn::Scripting {

LuaRegistryRef::~LuaRegistryRef() {
	reset();
}

LuaRegistryRef::LuaRegistryRef(LuaRegistryRef&& other) noexcept
	: life(std::move(other.life)), ref(std::exchange(other.ref, LUA_NOREF)) {}

LuaRegistryRef& LuaRegistryRef::operator=(LuaRegistryRef&& other) noexcept {
	if (this != &other) {
		reset();
		life = std::move(other.life);
		ref = std::exchange(other.ref, LUA_NOREF);
	}

	return *this;
}

bool LuaRegistryRef::valid() const noexcept {
	return life && life->script && ref != LUA_NOREF;
}

bool LuaRegistryRef::belongsTo(lua_State* L) const noexcept {
	return valid() && life->script == LuaScript::fromState(L);
}

LuaScript* LuaRegistryRef::script() const noexcept {
	return life ? life->script : nullptr;
}

bool LuaRegistryRef::push(lua_State* L) const {
	if (!belongsTo(L))
		return false;

	lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
	return true;
}

bool LuaRegistryRef::bind(lua_State* L, int index) {
	reset();

	LuaScript* owner = LuaScript::fromState(L);

	if (!owner)
		return false;

	lua_pushvalue(L, index);
	ref = luaL_ref(L, LUA_REGISTRYINDEX); // Pops the copy.
	life = owner->life;
	return true;
}

void LuaRegistryRef::reset() noexcept {
	if (valid())
		life->script->releaseRef(ref);

	life.reset();
	ref = LUA_NOREF;
}

} // namespace Blackthorn::Scripting
