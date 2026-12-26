#pragma once

#include "Blackthorn/Core/Export.hpp"
#include "Blackthorn/Scripting/LuaConverter.hpp"
#include "Blackthorn/Scripting/LuaRegistryRef.hpp"
#include "Blackthorn/Scripting/LuaResult.hpp"

namespace Blackthorn::Scripting {

/**
 * @brief Owning handle to a Lua table, kept alive in the Lua registry.
 *
 * Unlike LuaValue, which copies a table into C++ data, this refers to the
 * table itself. C++ can hold it between calls and hand it back to a script,
 * and the script sees all of its own earlier changes, including values that
 * cannot be copied, such as entity handles. See LuaRegistryRef for lifetime rules.
 *
 * Use it as the return type of LuaScript::call() to take hold of a table a
 * script returns, and as an argument to pass it back.
 */
class BLACKTHORN_API LuaTableRef : public LuaRegistryRef {
public:
	LuaTableRef() noexcept = default;

	/**
	 * @brief References the table at @p index.
	 *
	 * Needs one free stack slot. Does not change the stack.
	 * @pre @p L belongs to a LuaScript.
	 * @return An invalid reference if the value is not a table.
	 */
	[[nodiscard]] static LuaTableRef capture(lua_State* L, int index);
};

/**
 * @brief Converts between Lua tables and LuaTableRef.
 *
 * push() pushes nil if the reference is invalid or belongs to another script.
 */
template <>
struct BLACKTHORN_API LuaConverter<LuaTableRef> {
	static LuaResult<LuaTableRef> fromLua(lua_State* L, int index);
	static void push(lua_State* L, const LuaTableRef& table);
};

} // namespace Blackthorn::Scripting
