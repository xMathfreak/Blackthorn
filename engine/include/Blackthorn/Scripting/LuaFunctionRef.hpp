#pragma once

#include "Blackthorn/Core/Export.hpp"
#include "Blackthorn/Scripting/LuaRegistryRef.hpp"

namespace Blackthorn::Scripting {

/**
 * @brief Owning handle to a Lua function, kept alive in the Lua registry.
 *
 * Lets C++ hold a script callback without a std::function. Call it with
 * LuaScript::call(), which applies the same time slice and error handling as
 * any other script call. See LuaRegistryRef for lifetime rules.
 */
class BLACKTHORN_API LuaFunctionRef : public LuaRegistryRef {
public:
	LuaFunctionRef() noexcept = default;

	/**
	 * @brief References the function at @p index.
	 *
	 * Needs one free stack slot. Does not change the stack.
	 * @pre @p L belongs to a LuaScript.
	 * @return An invalid reference if the value is not a function.
	 */
	[[nodiscard]] static LuaFunctionRef capture(lua_State* L, int index);
};

} // namespace Blackthorn::Scripting
