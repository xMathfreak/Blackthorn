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
 * Shared by a LuaScript and every reference it issued. The script clears the
 * pointer before it closes its state, so a reference that outlives it never
 * touches freed memory.
 */
struct ScriptLife {
	LuaScript* script = nullptr;
};

} // namespace Detail

/**
 * @brief Owning handle to a value kept alive in the Lua registry.
 *
 * Base of LuaFunctionRef and LuaTableRef. A reference refers to the very
 * object, not a copy, so changes made through Lua are seen by every holder.
 *
 * If the owning LuaScript is destroyed first, the reference becomes invalid
 * (valid() is false) and destroying it is still safe.
 *
 * Thread-affine: use and destroy on the owning script's thread while the
 * script is alive.
 */
class BLACKTHORN_API LuaRegistryRef {
public:
	~LuaRegistryRef();

	LuaRegistryRef(const LuaRegistryRef&) = delete;
	LuaRegistryRef& operator=(const LuaRegistryRef&) = delete;
	LuaRegistryRef(LuaRegistryRef&& other) noexcept;
	LuaRegistryRef& operator=(LuaRegistryRef&& other) noexcept;

	/// @return true if this refers to a value in a script that still exists.
	[[nodiscard]] bool valid() const noexcept;

	/// @return true if @p L belongs to the script that issued this reference.
	[[nodiscard]] bool belongsTo(lua_State* L) const noexcept;

	/// @return The script that issued this reference, or nullptr if it is gone.
	[[nodiscard]] LuaScript* script() const noexcept;

	/**
	 * @brief Pushes the value onto the stack of @p L.
	 *
	 * Needs one free stack slot.
	 * @return false, with nothing pushed, if the reference is invalid or
	 *         belongs to a different script.
	 */
	bool push(lua_State* L) const;

protected:
	LuaRegistryRef() noexcept = default;

	/**
	 * @brief Keeps the value at @p index.
	 *
	 * Needs one free stack slot. Does not change the stack.
	 * @pre @p L belongs to a LuaScript.
	 * @return false if @p L has no owning script.
	 */
	bool bind(lua_State* L, int index);

private:
	void reset() noexcept;

	std::shared_ptr<Detail::ScriptLife> life;
	int ref = LUA_NOREF;
};

} // namespace Blackthorn::Scripting
