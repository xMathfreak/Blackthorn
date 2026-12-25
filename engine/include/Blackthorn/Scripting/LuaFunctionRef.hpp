#pragma once

#include <memory>

#include <lua.h>
#include <lauxlib.h>

#include "Blackthorn/Core/Export.hpp"

namespace Blackthorn::Scripting {

class LuaScript;

namespace Detail {

/**
 * @brief Tells references whether the script that issued them still exists.
 *
 * Shared by a LuaScript and every LuaFunctionRef it issued. The script clears
 * the pointer before it closes its state, so a reference that outlives it
 * never touches freed memory.
 */
struct ScriptLife {
	LuaScript* script = nullptr;
};

} // namespace Detail

/**
 * @brief Owning handle to a Lua function, kept alive in the Lua registry.
 *
 * Lets C++ hold a script callback without a std::function. Call it with
 * LuaScript::call(), which applies the same time slice and error handling as
 * any other script call.
 *
 * If the owning LuaScript is destroyed first, the reference becomes invalid
 * (valid() is false) and destroying it is still safe.
 *
 * Thread-affine: use and destroy on the owning script's thread while the
 * script is alive.
 */
class BLACKTHORN_API LuaFunctionRef {
public:
	LuaFunctionRef() noexcept = default;
	~LuaFunctionRef();

	LuaFunctionRef(const LuaFunctionRef&) = delete;
	LuaFunctionRef& operator=(const LuaFunctionRef&) = delete;
	LuaFunctionRef(LuaFunctionRef&& other) noexcept;
	LuaFunctionRef& operator=(LuaFunctionRef&& other) noexcept;

	/**
	 * @brief References the function at @p index.
	 *
	 * Needs one free stack slot. Does not change the stack.
	 * @pre @p L belongs to a LuaScript.
	 * @return An invalid reference if the value is not a function.
	 */
	[[nodiscard]] static LuaFunctionRef capture(lua_State* L, int index);

	/// @return true if this refers to a function in a script that still exists.
	[[nodiscard]] bool valid() const noexcept;

	/// @return true if @p L belongs to the script that issued this reference.
	[[nodiscard]] bool belongsTo(lua_State* L) const noexcept;

	/**
	 * @brief Pushes the function onto the stack of @p L.
	 *
	 * Needs one free stack slot.
	 * @return false, with nothing pushed, if the reference is invalid or
	 *         belongs to a different script.
	 */
	bool push(lua_State* L) const;

private:
	void reset() noexcept;

	std::shared_ptr<Detail::ScriptLife> life;
	int ref = LUA_NOREF;
};

} // namespace Blackthorn::Scripting
