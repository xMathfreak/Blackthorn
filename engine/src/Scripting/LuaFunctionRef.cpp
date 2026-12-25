#include "Blackthorn/Scripting/LuaFunctionRef.hpp"

#include <utility>

#include <lauxlib.h>

#include "Blackthorn/Scripting/LuaScript.hpp"

namespace Blackthorn::Scripting {

LuaFunctionRef::~LuaFunctionRef() {
	reset();
}

LuaFunctionRef::LuaFunctionRef(LuaFunctionRef&& other) noexcept
	: life(std::move(other.life)), ref(std::exchange(other.ref, LUA_NOREF)) {}

LuaFunctionRef& LuaFunctionRef::operator=(LuaFunctionRef&& other) noexcept {
	if (this != &other) {
		reset();
		life = std::move(other.life);
		ref = std::exchange(other.ref, LUA_NOREF);
	}

	return *this;
}

LuaFunctionRef LuaFunctionRef::capture(lua_State* L, int index) {
	LuaScript* script = LuaScript::fromState(L);

	if (!script || !lua_isfunction(L, index))
		return {};

	LuaFunctionRef result;
	lua_pushvalue(L, index);
	result.ref = luaL_ref(L, LUA_REGISTRYINDEX); // Pops the copy.
	result.life = script->life;
	return result;
}

bool LuaFunctionRef::valid() const noexcept {
	return life && life->script && ref != LUA_NOREF;
}

bool LuaFunctionRef::belongsTo(lua_State* L) const noexcept {
	return valid() && life->script == LuaScript::fromState(L);
}

bool LuaFunctionRef::push(lua_State* L) const {
	if (!belongsTo(L))
		return false;

	lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
	return true;
}

void LuaFunctionRef::reset() noexcept {
	if (valid())
		life->script->releaseRef(ref);

	life.reset();
	ref = LUA_NOREF;
}

} // namespace Blackthorn::Scripting
