#pragma once

#include <string>

#include "Blackthorn/Core/Export.hpp"
#include "Blackthorn/Fonts/TextTypes.hpp"
#include "Blackthorn/Graphics/RenderLayers.hpp"
#include "Blackthorn/Math/Color.hpp"
#include "Blackthorn/UI/Widget.hpp"

namespace Blackthorn {

namespace Fonts {
	class Font;
}

namespace UI {

class BLACKTHORN_API Label : public Widget {
public:
	enum class Mode : U8 {
		Dynamic,
		Static
	};

protected:
	std::string text;
	Fonts::Font* font = nullptr;
	float zDepth = Graphics::RenderLayers::UI + 1.0f;
	Math::Color textColor = Math::Colors::White;
	float textScale = 1.0f;
	float maxWidth = 0.0f;
	Mode renderMode = Mode::Dynamic;
	Text::Alignment textAlignment = Text::Alignment::Left;

	mutable glm::vec2 cachedTextSize{0};
	mutable bool textSizeDirty = true;

	void updateTextSize() const;

public:
	Label(const std::string& text = "", Mode mode = Mode::Dynamic);
	~Label() override = default;

	void render(Graphics::Renderer& renderer) override;

	glm::vec2 getMinimumSize() const override;
	void updateLayout() override;

	void setText(const std::string& t);
	const std::string& getText() const { return text; }

	void setTextColor(const Math::Color& color);
	const Math::Color& getTextColor() const { return textColor; }

	void setFont(Fonts::Font* f);
	Fonts::Font* getFont() const { return font; }

	void setScale(float scale);
	float getScale() const { return textScale; }

	void setTextAlignment(Text::Alignment align);
	Text::Alignment getTextAlignment() const { return textAlignment; }

	void setMode(Mode mode);
	Mode getMode() const { return renderMode; }

	void setZDepth(float z);
	float getZDepth() const { return zDepth; }

	void setMaxWidth(float w);
	float getMaxWidth() const { return maxWidth; }

	void markLayoutDirty() override;
};

} // namespace UI

} // namespace Blackthorn