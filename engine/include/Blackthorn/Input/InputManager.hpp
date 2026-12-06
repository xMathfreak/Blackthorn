#pragma once

#include <array>
#include <string>
#include <string_view>
#include <unordered_map>

#include <glm/glm.hpp>
#include <SDL3/SDL.h>

#include "Blackthorn/Core/Export.hpp"
#include "Blackthorn/Types/Numeric.hpp"
#include "Blackthorn/Types/StringHash.hpp"

namespace Blackthorn::Input {

/**
 * @brief Represents the current state of an input button.
 *
 * Button states are updated by InputManager::update() and are used to
 * distinguish between the initial press/release frame and subsequent
 * frames where the button remains in the same state.
 */
enum class ButtonState : U8 {
	Up,      ///< Button is not pressed.
	Pressed, ///< Button was pressed during the current frame.
	Down,    ///< Button is being held down.
	Released ///< Button was released during the current frame.
};

class BLACKTHORN_API InputManager {
private:
	std::unordered_map<SDL_Keycode, ButtonState> keyStates;

	glm::vec2 mousePosition{0, 0};
	glm::vec2 mouseDelta{0, 0};
	glm::vec2 mouseWheel{0, 0};
	std::array<ButtonState, 6> mouseButtons{};

	struct ActionBinding {
		SDL_Keycode primary;
		SDL_Keycode alternative;
	};

	std::unordered_map<std::string, ActionBinding, StringHash, std::equal_to<>> actions;

	bool textInputEnabled = false;
	std::string textInput;

public:
	InputManager();

	InputManager(const InputManager&) = delete;
	InputManager& operator=(const InputManager&) = delete;

	/** @brief Returns the human readable name of an SDL_Keycode. */
	static std::string keyName(SDL_Keycode key);

	/** @brief Resolves a human readable key name to an SDL_Keycode. */
	static SDL_Keycode keyFromName(std::string_view name);


	/**
	 * @brief Processes an SDL input event and updates the corresponding
	 *        input state.
	 *
	 * Handles keyboard events, mouse movement, mouse button events,
	 * mouse wheel events, and text input events.
	 *
	 * Keyboard and mouse button press/release events update their
	 * corresponding ButtonState values.
	 *
	 * @param event SDL event to process.
	 *
	 * @note Repeated keyboard key-down events are ignored.
	 * @note Text input events are only collected when text input is enabled.
	 */
	void handleEvent(const SDL_Event& event);

	/**
	 * @brief Advances input states for the next frame.
	 *
	 * Converts transient button states into persistent states:
	 * - Pressed becomes Down.
	 * - Released becomes Up.
	 *
	 * @param dt Frame delta time.
	 *
	 * @note Call once per frame after processing the frame's SDL events.
	 */
	void update(float dt);


	/**
	 * @brief Checks whether a keyboard key is currently held down.
	 *
	 * @param key SDL keyboard keycode.
	 * @return true if the key is Pressed or Down; false otherwise.
	 */
	bool isKeyDown(SDL_Keycode key) const;

	/**
	 * @brief Checks whether a keyboard key was pressed during the current
	 *        frame.
	 *
	 * @param key SDL keyboard keycode.
	 * @return true if the key is in the Pressed state; false otherwise.
	 */
	bool isKeyPressed(SDL_Keycode key) const;

	/**
	 * @brief Checks whether a keyboard key was released during the current
	 *        frame.
	 *
	 * @param key SDL keyboard keycode.
	 * @return true if the key is in the Released state; false otherwise.
	 */
	bool isKeyReleased(SDL_Keycode key) const;

	/**
	 * @brief Checks whether a keyboard key is currently up.
	 *
	 * @param key SDL keyboard keycode.
	 * @return true if the key is Up or has no recorded state; false otherwise.
	 */
	bool isKeyUp(SDL_Keycode key) const;


	/**
	 * @brief Returns the current mouse position in screen coordinates.
	 *
	 * The position is relative to the window's coordinate system.
	 *
	 * @return Mouse position as an (x, y) vector.
	 */
	glm::vec2 getMousePosition() const;

	/**
	 * @brief Converts the current mouse screen position into world coordinates.
	 *
	 * Calculates the mouse position relative to a camera positioned at
	 * cameraPos, taking the camera zoom and screen dimensions into account.
	 *
	 * @param cameraPos Camera position in world coordinates.
	 * @param cameraZoom Camera zoom factor.
	 * @param screenSize Screen dimensions in pixels.
	 * @return Mouse position in world coordinates.
	 *
	 * @note Assumes the camera is centered on the screen.
	 * @note cameraZoom must be non-zero.
	 */
	glm::vec2 getMouseWorldPosition(
		const glm::vec2& cameraPos,
		float cameraZoom,
		const glm::vec2& screenSize
	) const;

	/**
	 * @brief Returns the mouse movement since the previous mouse motion event.
	 *
	 * @return Relative mouse movement as an (x, y) vector.
	 */
	glm::vec2 getMouseDelta() const;

	/**
	 * @brief Returns the accumulated mouse wheel movement.
	 *
	 * @return Mouse wheel movement as an (x, y) vector.
	 */
	glm::vec2 getMouseWheel() const;


	/**
	 * @brief Checks whether a mouse button is currently held down.
	 *
	 * @param button SDL mouse button identifier (1-based), such as
	 *               SDL_BUTTON_LEFT, SDL_BUTTON_MIDDLE, or
	 *               SDL_BUTTON_RIGHT.
	 *
	 * @return true if the button is Pressed or Down; false otherwise.
	 *
	 * @note The SDL button identifier is used directly as an array index.
	 *       Index 0 is unused by standard SDL mouse button identifiers.
	 * @note Invalid button identifiers return false.
	 */
	bool isMouseButtonDown(U8 button) const;

	/**
	 * @brief Checks whether a mouse button was pressed during the current
	 *        frame.
	 *
	 * @param button SDL mouse button identifier (1-based).
	 * @return true if the button is in the Pressed state; false otherwise.
	 *
	 * @note Invalid button identifiers return false.
	 */
	bool isMouseButtonPressed(U8 button) const;

	/**
	 * @brief Checks whether a mouse button was released during the current
	 *        frame.
	 *
	 * @param button SDL mouse button identifier (1-based).
	 * @return true if the button is in the Released state; false otherwise.
	 *
	 * @note Invalid button identifiers return false.
	 */
	bool isMouseButtonReleased(U8 button) const;


	/**
	 * @brief Registers a named input action using keyboard keycodes.
	 *
	 * An action can be triggered by either its primary or alternative key.
	 * The alternative key is optional.
	 *
	 * @param action Name identifying the action.
	 * @param key Primary SDL keyboard keycode.
	 * @param altKey Alternative SDL keyboard keycode.
	 *                Defaults to SDLK_UNKNOWN (no alternative).
	 *
	 * @note Existing actions are not overwritten by this overload because
	 *       it uses emplace().
	 */
	void registerAction(
		std::string_view action,
		SDL_Keycode key,
		SDL_Keycode altKey = SDLK_UNKNOWN
	);

	/**
	 * @brief Registers a named input action using human-readable key names.
	 *
	 * Resolves the supplied key names into SDL keyboard keycodes.
	 *
	 * @param action Name identifying the action.
	 * @param primaryKey Human-readable name of the primary key.
	 * @param altKey Human-readable name of the alternative key.
	 *               Optional; an empty string means no alternative.
	 */
	void registerAction(
		std::string_view action,
		std::string_view primaryKey,
		std::string_view altKey = ""
	);

	/**
	 * @brief Removes a registered input action.
	 *
	 * @param action Name of the action to remove.
	 */
	void unregisterAction(std::string_view action);


	/**
	 * @brief Checks whether a registered action is currently held down.
	 *
	 * An action is considered down if either its primary or alternative
	 * key is Pressed or Down.
	 *
	 * @param action Name of the registered action.
	 * @return true if either bound key is held down; false otherwise.
	 *
	 * @note Returns false if the action is not registered.
	 */
	bool isActionDown(std::string_view action) const;

	/**
	 * @brief Checks whether a registered action was triggered during the
	 *        current frame.
	 *
	 * An action is considered pressed if either its primary or alternative
	 * key is in the Pressed state.
	 *
	 * @param action Name of the registered action.
	 * @return true if either bound key was pressed; false otherwise.
	 *
	 * @note Returns false if the action is not registered.
	 */
	bool isActionPressed(std::string_view action) const;


	/**
	 * @brief Enables or disables SDL text input for a window.
	 *
	 * When enabled, SDL text input events are collected by handleEvent()
	 * and appended to the internal text input buffer.
	 *
	 * @param enabled true to start text input; false to stop text input.
	 *
	 * @note Requires a valid target window to be set via InputManager::setTargetWindow().
	 */
	void setTextInputEnabled(bool enabled);

	/**
	 * @brief Returns the text input collected since the last buffer clear.
	 *
	 * @return Read-only view of the accumulated text input.
	 *
	 * @note The returned string view is only valid while the underlying
	 *       text input buffer remains unchanged.
	 */
	std::string_view getTextInput() const;

	/**
	 * @brief Clears the accumulated text input buffer.
	 *
	 * Does not enable or disable SDL text input.
	 */
	void clearTextInput();


	/**
	 * @brief Saves the registered input action bindings to the settings.
	 */
	void saveBindingsToSettings() const;

	/**
	 * @brief Loads input action bindings from the settings.
	 */
	void loadBindingsFromSettings();

	void setTargetWindow(SDL_Window* win) noexcept;

private:
	void updateButtonState(ButtonState& state);

	SDL_Window* targetWindow = nullptr;
};

} // namespace Blackthorn::Input