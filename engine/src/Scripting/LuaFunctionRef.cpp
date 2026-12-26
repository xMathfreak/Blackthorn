#include "Blackthorn/Scripting/LuaFunctionRef.hpp"

namespace Blackthorn::Scripting {

LuaFunctionRef LuaFunctionRef::capture(lua_State* L, int index) {
	LuaFunctionRef result;

	if (lua_isfunction(L, index))
		result.bind(L, index);

	return result;
}

} // namespace Blackthorn::Scripting
