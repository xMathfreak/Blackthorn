#include "Blackthorn/Input/InputManager.hpp"

#include <algorithm>

#include "Blackthorn/Core/Settings.hpp"
#include "Blackthorn/Debug/Logger.hpp"

namespace Blackthorn::Input {

InputManager::InputManager() {
	mouseButtons.fill(ButtonState::Up);

	int count = 0;
	SDL_JoystickID* ids = SDL_GetGamepads(&count);

	if (ids) {
		for (int i = 0; i< count; ++i)
			openGamepad(ids[i]);

		SDL_free(ids);
	}
}

InputManager::~InputManager() {
	for (auto& gamepad : gamepads)
		SDL_CloseGamepad(gamepad.handle);
}

float InputManager::normalizeStickAxis(I16 value) const noexcept {
	if (value < 0)
		return static_cast<float>(value) / 32768.0f;

	return static_cast<float>(value) / 32767.0f;
}

void InputManager::setTargetWindow(SDL_Window* win) noexcept {
	targetWindow = win;
}

void InputManager::handleEvent(const SDL_Event& event) {
	switch (event.type) {
		case SDL_EVENT_KEY_DOWN:
			if (!event.key.repeat) {
				keyStates[event.key.key] = ButtonState::Pressed;
			}
			break;

		case SDL_EVENT_KEY_UP:
			keyStates[event.key.key] = ButtonState::Released;
			break;

		case SDL_EVENT_MOUSE_MOTION:
			mousePosition = { event.motion.x, event.motion.y };
			mouseDelta = { event.motion.xrel, event.motion.yrel };
			break;

		case SDL_EVENT_MOUSE_BUTTON_DOWN:
			if (event.button.button < mouseButtons.size())
				mouseButtons[event.button.button] = ButtonState::Pressed;

			break;

		case SDL_EVENT_MOUSE_BUTTON_UP:
			if (event.button.button < mouseButtons.size())
				mouseButtons[event.button.button] = ButtonState::Released;

			break;

		case SDL_EVENT_MOUSE_WHEEL:
			mouseWheel = { event.wheel.x, event.wheel.y };
			break;

		case SDL_EVENT_TEXT_INPUT:
			if (textInputEnabled)
				textInput += event.text.text;

			break;

		case SDL_EVENT_GAMEPAD_ADDED:
			openGamepad(event.gdevice.which);
			break;

		case SDL_EVENT_GAMEPAD_REMOVED:
			closeGamepad(event.gdevice.which);
			break;

		case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
			auto& state = gamepadButtonStates[event.gbutton.which];
			state.state[static_cast<SDL_GamepadButton>(event.gbutton.button)] = ButtonState::Pressed;
			break;
		}

		case SDL_EVENT_GAMEPAD_BUTTON_UP: {
			auto& state = gamepadButtonStates[event.gbutton.which];
			state.state[static_cast<SDL_GamepadButton>(event.gbutton.button)] = ButtonState::Released;
			break;
		}

		case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
			auto& state = gamepadButtonStates[event.gaxis.which];
			I16 val = abs(event.gaxis.value) < gamepadAxisDeadzone ? 0 : event.gaxis.value;

			switch (static_cast<SDL_GamepadAxis>(event.gaxis.axis)) {
				case SDL_GAMEPAD_AXIS_LEFTX:
					state.leftStick.x = normalizeStickAxis(val);
					break;

				case SDL_GAMEPAD_AXIS_LEFTY:
					state.leftStick.y = normalizeStickAxis(val);
					break;

				case SDL_GAMEPAD_AXIS_RIGHTX:
					state.rightStick.x = normalizeStickAxis(val);
					break;

				case SDL_GAMEPAD_AXIS_RIGHTY:
					state.rightStick.y = normalizeStickAxis(val);
					break;

				case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
					state.leftTrigger = normalizeStickAxis(val);
					break;

				case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
					state.rightTrigger = normalizeStickAxis(val);
					break;

				case SDL_GAMEPAD_AXIS_INVALID:
				default:
					break;
			}

			break;
		}

		default:
			break;
	}
}

void InputManager::update(float dt) {
	for (auto& [key, state] : keyStates)
		updateButtonState(state);

	for (auto& [id, gamepadState] : gamepadButtonStates) {
		for (auto& [button, state] : gamepadState.state)
			updateButtonState(state);
	}

	for (auto& state : mouseButtons)
		updateButtonState(state);

	mouseDelta = { 0, 0 };
	mouseWheel = { 0, 0 };
}

std::optional<std::string> InputManager::keyName(SDL_Keycode key) {
	if (key == SDLK_UNKNOWN)
		return std::nullopt;

	const char* name = SDL_GetKeyName(key);
	return (name && *name) ? std::optional<std::string>(name) : std::nullopt;
}

std::optional<SDL_Keycode> InputManager::keyFromName(std::string_view name) {
	if (name.empty() || name == "Unknown")
		return std::nullopt;

	auto keyName = SDL_GetKeyFromName(std::string(name).c_str());
	return (keyName != SDLK_UNKNOWN) ? std::optional<SDL_Keycode>(keyName) : std::nullopt;
}

std::optional<std::string> InputManager::buttonName(SDL_GamepadButton button) {
	if (button == SDL_GAMEPAD_BUTTON_INVALID)
		return std::nullopt;

	const char* name = SDL_GetGamepadStringForButton(button);
	return (name && *name) ? std::optional<std::string>(name) : std::nullopt;
}

std::optional<SDL_GamepadButton> InputManager::buttonFromName(std::string_view name) {
	if (name.empty() || name == "Unknown")
		return std::nullopt;

	auto buttonName = SDL_GetGamepadButtonFromString(std::string(name).c_str());
	return (buttonName != SDL_GAMEPAD_BUTTON_INVALID) ? std::optional<SDL_GamepadButton>(buttonName) : std::nullopt;
}

std::optional<std::string> InputManager::axisName(SDL_GamepadAxis axis) {
	if (axis == SDL_GAMEPAD_AXIS_INVALID)
		return std::nullopt;

	const char* name = SDL_GetGamepadStringForAxis(axis);
	return (name && *name) ? std::optional<std::string>(name) : std::nullopt;
}

std::optional<SDL_GamepadAxis> InputManager::axisFromName(std::string_view name) {
	if (name.empty() || name == "Unknown")
		return std::nullopt;

	auto axisName = SDL_GetGamepadAxisFromString(std::string(name).c_str());
	return (axisName != SDL_GAMEPAD_AXIS_INVALID) ? std::optional<SDL_GamepadAxis>(axisName) : std::nullopt;
}

std::optional<InputIdentifier> InputManager::inputFromName(
	std::string_view name
) {
	if (name.starts_with("pad: ")) {
		const auto padName = name.substr(4);

		if (auto button = buttonFromName(padName))
			return InputIdentifier{*button};

		if (auto axis = axisFromName(padName))
			return InputIdentifier{*axis};

		return std::nullopt;
	}

	if (auto key = keyFromName(name))
		return InputIdentifier{*key};

	return std::nullopt;
}

std::optional<std::string> InputManager::inputName(
	const InputIdentifier& input
) {
	return std::visit([](auto value) -> std::optional<std::string> {
		using T = decltype(value);

		if constexpr (std::is_same_v<T, SDL_Keycode>) {
			return keyName(value);
		} else if constexpr (std::is_same_v<T, SDL_GamepadButton>) {
			if (auto button = buttonName(value))
				return "pad: " + *button;
		} else if constexpr (std::is_same_v<T, SDL_GamepadAxis>) {
			if (auto axis = axisName(value))
				return "pad: " + *axis;
		}

		return std::nullopt;
	}, input.code);
}

void InputManager::registerAction(std::string_view action, SDL_Keycode key) {
	if (auto it = actions.find(action); it != actions.end()) {
		it->second.keys.emplace_back(key);
	} else {
		ActionBinding binding{};
		binding.keys.emplace_back(key);
		actions.emplace(action, std::move(binding));
	}
}

void InputManager::registerAction(std::string_view action, SDL_GamepadButton button) {
	if (auto it = actions.find(action); it != actions.end()) {
		it->second.buttons.emplace_back(button);
	} else {
		ActionBinding binding{};
		binding.buttons.emplace_back(button);
		actions.emplace(action, std::move(binding));
	}
}

void InputManager::registerAction(std::string_view action, std::string_view input) {
	if (auto validInput = inputFromName(input)) {
		std::visit([&](auto value) {
			registerAction(action, value);
		}, validInput->code);
	}
}

void InputManager::replaceAction(std::string_view action, SDL_Keycode key) {
	if (auto it = actions.find(action); it != actions.end()) {
		it->second.keys = {key};
	}
}

void InputManager::replaceAction(std::string_view action, SDL_GamepadButton button) {
	if (auto it = actions.find(action); it != actions.end()) {
		it->second.buttons = {button};
	}
}

void InputManager::replaceAction(std::string_view action, std::string_view input) {
	if (auto validInput = inputFromName(input)) {
		std::visit([&](auto value) {
			replaceAction(action, value);
		}, validInput->code);
	}
}

void InputManager::unregisterAction(std::string_view action) {
	actions.erase(action);
}

void InputManager::saveSettings() const {
	auto& s = Core::Settings::instance();
	// Currently only sets the first saved keybind for now.
	for (const auto& [action, binding] : actions) {
		if (!binding.keys.empty()) {
			if (auto name = keyName(binding.keys.front()))
				s.set("input", action, *name);
		}

		if (!binding.buttons.empty()) {
			if (auto name = buttonName(binding.buttons.front()))
				s.set("gamepad", action, *name);
		}
	}
}

void InputManager::loadSettings() {
	auto& s = Core::Settings::instance();

	gamepadAxisDeadzone = s.getOr<I16>("input", "stick_deadzone", 8000);

	for (auto& [action, binding] : actions) {
		if (!s.hasKey("input", action))
			continue;

		const auto name = s.get<std::string>("input", action);
		const auto input = inputFromName(*name);

		if (!input) {
			BT_WARN(
				"InputManager: unknown key name '{}' for action '{}', keeping default.",
				*name, action
			);
			continue;
		}

		replaceAction(action, *name);
	}
}

bool InputManager::isKeyDown(SDL_Keycode key) const {
	auto it = keyStates.find(key);
	if (it == keyStates.end())
		return false;

	return it->second == ButtonState::Down
		|| it->second == ButtonState::Pressed;
}

bool InputManager::isKeyPressed(SDL_Keycode key) const {
	auto it = keyStates.find(key);
	return it != keyStates.end() && it->second == ButtonState::Pressed;
}

bool InputManager::isKeyReleased(SDL_Keycode key) const {
	auto it = keyStates.find(key);
	return it != keyStates.end() && it->second == ButtonState::Released;
}

bool InputManager::isKeyUp(SDL_Keycode key) const {
	auto it = keyStates.find(key);
	return it == keyStates.end() || it->second == ButtonState::Up;
}

glm::vec2 InputManager::getMousePosition() const {
	return mousePosition;
}

glm::vec2 InputManager::getMouseWorldPosition(const glm::vec2& cameraPos, float cameraZoom, const glm::vec2& screenSize) const {
	glm::vec2 offset = mousePosition - screenSize * 0.5f;
	return cameraPos + offset / cameraZoom;
}

glm::vec2 InputManager::getMouseDelta() const {
	return mouseDelta;
}

glm::vec2 InputManager::getMouseWheel() const {
	return mouseWheel;
}

bool InputManager::isMouseButtonDown(U8 button) const {
	if (button >= mouseButtons.size())
		return false;

	return mouseButtons[button] == ButtonState::Down
		|| mouseButtons[button] == ButtonState::Pressed;
}

bool InputManager::isMouseButtonPressed(U8 button) const {
	if (button >= mouseButtons.size())
		return false;

	return mouseButtons[button] == ButtonState::Pressed;
}

bool InputManager::isMouseButtonReleased(U8 button) const {
	if (button >= mouseButtons.size())
		return false;

	return mouseButtons[button] == ButtonState::Released;
}

bool InputManager::isActionPressed(std::string_view action) const {
	auto it = actions.find(action);
	if (it == actions.end())
		return false;

	for (auto key : it->second.keys) {
		if (isKeyPressed(key))
			return true;
	}

	for (const auto& gamepad : gamepads) {
		for (auto button : it->second.buttons) {
			if (isButtonPressed(gamepad.instanceID, button))
				return true;
		}
	}

	return false;
}

bool InputManager::isActionReleased(std::string_view action) const {
	auto it = actions.find(action);
	if (it == actions.end())
		return false;

	for (auto key : it->second.keys) {
		if (isKeyReleased(key))
			return true;
	}

	for (const auto& gamepad : gamepads) {
		for (auto button : it->second.buttons) {
			if (isButtonReleased(gamepad.instanceID, button))
				return true;
		}
	}

	return false;
}

bool InputManager::isActionDown(std::string_view action) const {
	auto it = actions.find(action);
	if (it == actions.end())
		return false;

	for (auto key : it->second.keys) {
		if (isKeyDown(key))
			return true;
	}

	for (const auto& gamepad : gamepads) {
		for (auto button : it->second.buttons) {
			if (isButtonDown(gamepad.instanceID, button))
				return true;
		}
	}

	return false;
}

void InputManager::updateButtonState(ButtonState& state) {
	if (state == ButtonState::Pressed) {
		state = ButtonState::Down;
	} else if (state == ButtonState::Released) {
		state = ButtonState::Up;
	}
}

void InputManager::setTextInputEnabled(bool enabled) {
	if (enabled) {
		SDL_StartTextInput(targetWindow);
		textInputEnabled = true;
	} else {
		SDL_StopTextInput(targetWindow);
		textInputEnabled = false;
	}
}

std::string_view InputManager::getTextInput() const {
	return textInput;
}

void InputManager::clearTextInput() {
	textInput.clear();
}

void InputManager::openGamepad(SDL_JoystickID instanceID) {
	if (findGamepad(instanceID))
		return;

	SDL_Gamepad* gamepad = SDL_OpenGamepad(instanceID);

	if (!gamepad)
		return;

	gamepads.push_back({
		.handle = gamepad,
		.instanceID = instanceID,
	});
}

void InputManager::closeGamepad(SDL_JoystickID instanceID) {
	auto it = std::ranges::find_if(gamepads, [instanceID](const Gamepad& gamepad) {
		return gamepad.instanceID == instanceID;
	});

	if (it == gamepads.end())
		return;

	SDL_CloseGamepad(it->handle);
	gamepadButtonStates.erase(instanceID);

	gamepads.erase(it);
}

std::vector<SDL_JoystickID> InputManager::getGamepads() const {
	return gamepads
		| std::views::transform(&Gamepad::instanceID)
		| std::ranges::to<std::vector<SDL_JoystickID>>();
}

const InputManager::Gamepad* InputManager::findGamepad(SDL_JoystickID id) const {
	auto it = std::ranges::find(gamepads, id, &Gamepad::instanceID);
	return it != gamepads.end() ? &*it : nullptr;
}

bool InputManager::isButtonDown(SDL_JoystickID id, SDL_GamepadButton button) const {
	auto gamepadIt = gamepadButtonStates.find(id);

	if (gamepadIt == gamepadButtonStates.end())
		return false;

	auto buttonIt = gamepadIt->second.state.find(button);

	return buttonIt != gamepadIt->second.state.end()
		&& (buttonIt->second == ButtonState::Down
			|| buttonIt->second == ButtonState::Pressed);
}

bool InputManager::isButtonPressed(SDL_JoystickID id, SDL_GamepadButton button) const {
	auto gamepadIt = gamepadButtonStates.find(id);

	if (gamepadIt == gamepadButtonStates.end())
		return false;

	auto buttonIt = gamepadIt->second.state.find(button);

	return buttonIt != gamepadIt->second.state.end()
		&& buttonIt->second == ButtonState::Pressed;
}

bool InputManager::isButtonReleased(SDL_JoystickID id, SDL_GamepadButton button) const {
	auto gamepadIt = gamepadButtonStates.find(id);

	if (gamepadIt == gamepadButtonStates.end())
		return false;

	auto buttonIt = gamepadIt->second.state.find(button);

	return buttonIt != gamepadIt->second.state.end()
		&& buttonIt->second == ButtonState::Released;
}

bool InputManager::isButtonUp(SDL_JoystickID id, SDL_GamepadButton button) const {
	auto gamepadIt = gamepadButtonStates.find(id);

	if (gamepadIt == gamepadButtonStates.end())
		return true;

	auto buttonIt = gamepadIt->second.state.find(button);

	return buttonIt == gamepadIt->second.state.end()
		|| buttonIt->second == ButtonState::Up;
}

glm::vec2 InputManager::getLeftStick(SDL_JoystickID id) const {
	auto it = gamepadButtonStates.find(id);
	return it != gamepadButtonStates.end() ? it->second.leftStick : glm::vec2{0.0f};
}

glm::vec2 InputManager::getRightStick(SDL_JoystickID id) const {
	auto it = gamepadButtonStates.find(id);
	return it != gamepadButtonStates.end() ? it->second.rightStick : glm::vec2{0.0f};
}

float InputManager::getLeftTrigger(SDL_JoystickID id) const {
	auto it = gamepadButtonStates.find(id);
	return it != gamepadButtonStates.end() ? it->second.leftTrigger : 0.0f;
}

float InputManager::getRightTrigger(SDL_JoystickID id) const {
	auto it = gamepadButtonStates.find(id);
	return it != gamepadButtonStates.end() ? it->second.rightTrigger : 0.0f;
}

void InputManager::setGamepadAxisDeadzone(I16 deadzone) {
	if (deadzone == gamepadAxisDeadzone)
		return;

	gamepadAxisDeadzone = deadzone;
	Core::Settings::instance().set<I16>("input", "stick_deadzone", gamepadAxisDeadzone);
}

} // namespace Blackthorn::Input