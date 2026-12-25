#pragma once

#include <variant>

#include <SDL3/SDL.h>

#include "Blackthorn/Types/Numeric.hpp"

namespace Blackthorn::Input {

using InputCode = std::variant<
	SDL_Keycode,
	SDL_GamepadButton,
	SDL_GamepadAxis
>;

struct InputIdentifier {
	InputCode code;

	enum class Type : U8 {
		Key,
		Button,
		Axis
	};

	[[nodiscard]] Type type() const noexcept {
		return std::visit([](auto value) -> Type {
			using T = decltype(value);

			if constexpr(std::is_same_v<T, SDL_Keycode>) {
				return Type::Key;
			} else if constexpr(std::is_same_v<T, SDL_GamepadButton>) {
				return Type::Button;
			} else {
				return Type::Axis;
			}
		}, code);
	}
};

} // namespace Blackthorn::Input