#pragma once

#include <chrono>
#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>

#include <lua.h>
#include <lauxlib.h>

#include "Blackthorn/Core/Export.hpp"
#include "Blackthorn/Debug/Logger.hpp"
#include "Blackthorn/Scripting/LuaConverter.hpp"
#include "Blackthorn/Scripting/LuaFunctionRef.hpp"
#include "Blackthorn/Scripting/LuaResult.hpp"

namespace Blackthorn::Scripting {

/**
 * @brief Resource limits applied to a LuaScript.
 */
struct LuaScriptConfig {
	size_t memoryLimitBytes = static_cast<size_t>(8 * 1024 * 1024); ///< Hard cap on Lua heap usage after setup.
	std::chrono::milliseconds timeSlice{ 16 };                ///< Wall-clock budget per outermost call.
	unsigned int hookInterval = 10000;                              ///< VM instructions between deadline checks.

	///Receives each line printed by scripts. Null writes to stdout.
	std::function<void(std::string_view)> printSink = [](std::string_view line) {
		BT_TAGGED(Debug::LogTag::Script, Debug::LogLevel::Info, "{}", line);
	};

	/// Longest line passed to the sink. Longer output is truncated.
	size_t maxPrintBytes = 4096;
};

/**
 * @brief Owns one sandboxed Lua state and the environment its scripts run in.
 *
 * Scripts see only the environment table built by the sandbox and whatever
 * registerApi() adds. They cannot reach io, os, debug, package, load, or
 * bytecode loading.
 *
 * Thread-affine: create, use, and destroy on one thread.
 * Non-movable: the allocator and hook hold back-pointers to this object.
 */
class BLACKTHORN_API LuaScript {
public:
	/**
	 * @brief Creates a sandboxed state.
	 * @throws std::runtime_error if the Lua state cannot be created.
	 */
	explicit LuaScript(LuaScriptConfig config = {});

	/**
	 * @brief Closes the state. Finalizers run now, so engine objects they touch
	 *        must still be alive. Destroy LuaScript before the systems it uses.
	 *
	 * LuaFunctionRef objects that outlive the script become invalid and are
	 * safe to destroy afterwards.
	 */
	~LuaScript();

	LuaScript(const LuaScript&) = delete;
	LuaScript& operator=(const LuaScript&) = delete;
	LuaScript(LuaScript&&) = delete;
	LuaScript& operator=(LuaScript&&) = delete;

	/**
	 * @brief Reads a script file and runs it in the sandbox.
	 *
	 * The file's path is used as the chunk name, so error messages read
	 * "path:line: message". Bytecode is rejected.
	 *
	 * @param path Path to a text script file.
	 * @return An error if the file cannot be read, or whatever run() reports.
	 */
	[[nodiscard]] LuaResult<void> runFile(const std::string& path);

	/**
	 * @brief Adds engine API to the script environment.
	 *
	 * @p fn receives the lua_State with the environment table at the top of the
	 * stack. Typically it calls registerFunction() to add functions. The table is
	 * popped afterward, so @p fn should leave the stack as it found it.
	 *
	 * @section usage Usage
	 * @code
	 * int add(int a, int b) {
	 *   return a + b;
	 * }
	 *
	 * LuaScript srcipt;
	 * script.registerApi([](luaState* L) {
	 *   registerFunction<&add>(L, "add");
	 * });
	 * @endcode
	 */
	template <typename F>
	void registerApi(F&& fn) {
		assertOwningThread();
		pushEnvironment();
		std::forward<F>(fn)(state);
		lua_pop(state, 1);
	}

	/**
	 * @brief Compiles and runs a text chunk in the script environment.
	 *
	 * Bytecode is rejected. Runtime errors carry a traceback.
	 * @param chunkName Name used in error messages, for example "player.lua".
	 */
	[[nodiscard]] LuaResult<void> run(std::string_view chunkName, std::string_view source);

	/**
	 * @brief Calls a global function defined by a previously run chunk.
	 *
	 * @tparam R Return type. Use void or a type with a LuaConverter specialization.
	 * @tparam Args Argument types. Each must have a LuaConverter specialization.
	 */
	template <typename R = void, typename... Args>
	[[nodiscard]] LuaResult<R> call(std::string_view name, const Args&... args);

	/**
	 * @brief Calls a function held by a LuaFunctionRef.
	 *
	 * Same limits and error reporting as the overload that takes a name.
	 * Fails if @p fn is invalid or was issued by a different script.
	 */
	template <typename R = void, typename... Args>
	[[nodiscard]] LuaResult<R> call(const LuaFunctionRef& fn, const Args&... args);

	/// @return Bytes currently allocated by the Lua state.
	[[nodiscard]] size_t memoryUsed() const noexcept { return memBudget.used; }

	/**
	 * @brief Changes the wall-clock budget of each outermost call from now on.
	 *
	 * For example, a loader may allow a long slice while scripts register content
	 * and a short one for per-frame callbacks.
	 */
	void setTimeSlice(std::chrono::milliseconds slice) noexcept { config.timeSlice = slice; }

	/**
	 * @brief Finds the script that owns @p L.
	 * @pre @p L is a state created by a LuaScript, or a thread of one.
	 */
	[[nodiscard]] static LuaScript* fromState(lua_State* L) noexcept;

private:
	friend class LuaRegistryRef;

	/// Heap accounting shared with the Lua allocator. Must outlive state.
	struct MemoryBudget {
		size_t used = 0;
		size_t limit = 0;   ///< 0 means unlimited. Only used during setup.
	};

	static void* allocate(void* ud, void* ptr, size_t osize, size_t nsize);
	static void hook(lua_State* L, lua_Debug* ar);
	static int traceback(lua_State* L);
	static std::string errorMessage(lua_State* L);
	static int print(lua_State* L);

	void buildSandbox();
	void pushEnvironment() const;
	int protectedCall(int nargs, int nresults, int handler);
	void assertOwningThread() const noexcept;

	/// Releases a registry slot held by a LuaFunctionRef.
	void releaseRef(int ref) noexcept;

	/**
	 * @brief Shared body of both call() overloads.
	 * @param locate   Pushes the callee. Returns false if it cannot.
	 * @param describe Builds the error text for that failure. Runs only then.
	 */
	template <typename R, typename Locate, typename Describe, typename... Args>
	LuaResult<R> invoke(Locate&& locate, Describe&& describe, const Args&... args);

	/// Runs the body of invoke() from inside lua_pcall. The body is passed as light userdata at index 1.
	template <typename Body>
	static int callTrampoline(lua_State* L) {
		return (*static_cast<Body*>(lua_touserdata(L, 1)))(L);
	}

	LuaScriptConfig config;
	MemoryBudget memBudget;
	lua_State* state = nullptr;
	int envRef = LUA_NOREF; ///< Registry reference to the environment table.
	std::thread::id owningThread;
	std::chrono::steady_clock::time_point deadline{};
	int activeCalls = 0; ///< Depth of protected calls in progress.
	std::shared_ptr<Detail::ScriptLife> life; ///< Shared with every LuaFunctionRef.
};

template <typename R, typename... Args>
LuaResult<R> LuaScript::call(std::string_view name, const Args&... args) {
	return invoke<R>(
		[&] {
			// Look up the function with a raw get. A plain gettable could run a
			// metamethod that a script installed on its own environment, and an
			// error raised there would be unprotected.
			pushEnvironment();
			lua_pushlstring(state, name.data(), name.size());
			lua_rawget(state, -2);
			lua_remove(state, -2);
			return lua_isfunction(state, -1) != 0;
		},
		[&] {
			return "'" + std::string(name) + "' is not a function";
		},
		args...
	);
}

template <typename R, typename... Args>
LuaResult<R> LuaScript::call(const LuaFunctionRef& fn, const Args&... args) {
	return invoke<R>(
		[&] {
			return fn.push(state);
		},
		[&] {
			return std::string("function reference is no longer valid");
		},
		args...
	);
}

template <typename R, typename Locate, typename Describe, typename... Args>
LuaResult<R> LuaScript::invoke(Locate&& locate, Describe&& describe, const Args&... args) {
	assertOwningThread();

	const int top = lua_gettop(state);

	// Looking up the callee, pushing the arguments, the call, and reading the
	// result can all allocate in the Lua state, and a failed allocation raises
	// an error. With no protected call active that error aborts the process, so
	// a script that has used up its memory could take the game down with it.
	// Everything therefore runs inside one protected call, in `body`.
	if (!lua_checkstack(state, 4))
		return LuaError{ .message="Lua stack overflow", .argIndex=0 };

	bool found = true;
	std::string failure; // Set when a C++ exception is caught in `body`.
	std::optional<LuaResult<R>> converted;

	// `body` holds no objects with destructors at the points where Lua can raise an error.
	auto body = [&](lua_State* L) -> int {
		try {
			luaL_checkstack(L, static_cast<int>(sizeof...(Args)) + 4, "too many arguments");

			if (!locate()) {
				found = false;
				return 0;
			}

			(LuaConverter<std::decay_t<Args>>::push(L, args), ...);
			lua_call(L, static_cast<int>(sizeof...(Args)), std::is_void_v<R> ? 0 : 1);

			if constexpr (!std::is_void_v<R>)
				converted = LuaConverter<R>::fromLua(L, -1);
		} catch (const std::exception& e) {
			failure = e.what();

			if (failure.empty())
				failure = "C++ exception";
		}

		// Raised outside the try block, once nothing is left to unwind.
		return failure.empty() ? 0 : luaL_error(L, "%s", failure.c_str());
	};

	using Body = decltype(body);

	lua_pushcfunction(state, traceback);
	const int handler = top + 1;
	lua_pushcfunction(state, &callTrampoline<Body>);
	lua_pushlightuserdata(state, &body);

	const int status = protectedCall(1, 0, handler);

	if (status != LUA_OK) {
		LuaError error{ .message=errorMessage(state), .argIndex=0 };
		lua_settop(state, top);
		return error;
	}

	lua_settop(state, top);

	if (!found)
		return LuaError{ .message=describe(), .argIndex=0 };

	if constexpr (std::is_void_v<R>)
		return {};
	else
		return std::move(*converted);
}

} // namespace Blackthorn::Scripting
