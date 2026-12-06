#include "Blackthorn/Input/InputManager.hpp"

#include "Blackthorn/Core/Settings.hpp"
#include "Blackthorn/Debug/Logger.hpp"

namespace Blackthorn::Input {

InputManager::InputManager() {
	mouseButtons.fill(ButtonState::Up);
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

		default:
			break;
	}
}

void InputManager::update(float dt) {
	for (auto& [key, state] : keyStates)
		updateButtonState(state);


	for (auto& state : mouseButtons)
		updateButtonState(state);

	mouseDelta = { 0, 0 };
	mouseWheel = { 0, 0 };
}

std::string InputManager::keyName(SDL_Keycode key) {
	if (key == SDLK_UNKNOWN)
		return "Unknown";

	const char* name = SDL_GetKeyName(key);
	return name ? name : "Unknown";
}

SDL_Keycode InputManager::keyFromName(std::string_view name) {
	if (name.empty() || name == "Unknown")
		return SDLK_UNKNOWN;

	return SDL_GetKeyFromName(std::string(name).c_str());
}

void InputManager::registerAction(std::string_view action, SDL_Keycode key, SDL_Keycode altKey) {
	actions.emplace(action, ActionBinding{.primary=key, .alternative=altKey});
}

void InputManager::registerAction(std::string_view action, std::string_view primaryKey, std::string_view altKey) {
	this->registerAction(action, keyFromName(primaryKey), keyFromName(altKey));
}

void InputManager::unregisterAction(std::string_view action) {
	actions.erase(action);
}

void InputManager::saveBindingsToSettings() const {
	auto& s = Core::Settings::instance();
	for (const auto& [action, binding] : actions) {
		s.set("input", action, keyName(binding.primary));
	}
}

void InputManager::loadBindingsFromSettings() {
	auto& s = Core::Settings::instance();
	for (auto& [action, binding] : actions) {
		if (!s.hasKey("input", action))
			continue;

		const auto name = s.get<std::string>("input", action);
		const SDL_Keycode key = keyFromName(*name);

		if (key == SDLK_UNKNOWN) {
			BT_WARN(
				"InputManager: unknown key name '{}' for action '{}', keeping default.",
				*name, action
			);
			continue;
		}

		binding.primary = key;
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
	if (it != actions.end()) {
		if (isKeyPressed(it->second.primary))
			return true;

		if (it->second.alternative != SDLK_UNKNOWN && isKeyPressed(it->second.alternative))
			return true;
	}

	return false;
}

bool InputManager::isActionDown(std::string_view action) const {
	auto it = actions.find(action);
	if (it != actions.end()) {
		if (isKeyDown(it->second.primary))
			return true;

		if (it->second.alternative != SDLK_UNKNOWN && isKeyDown(it->second.alternative))
			return true;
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

} // namespace Blackthorn::Input