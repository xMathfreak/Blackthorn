#include "Blackthorn/Fonts/BitmapFont.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <istream>
#include <sstream>

#include <SDL3_image/SDL_image.h>

#include "Blackthorn/Debug/Logger.hpp"
#include "Blackthorn/Fonts/FontConfig.hpp"
#include "Blackthorn/Resources/Resource.hpp"
#include "StringHelper.hpp"

namespace {

bool parseKeyValue(const std::string& line, const std::string& key, std::string& outValue) {
	std::istringstream iss(line);
	std::string token;

	while (iss >> token) {
		auto eq = token.find('=');

		if (eq != std::string::npos) {
			std::string k = token.substr(0, eq);
			Blackthorn::String::toLowerInPlace(k);

			std::string v = token.substr(eq + 1);

			if (k == key) {
				if (!v.empty()) {
					v.erase(v.find_last_not_of(" \t") + 1);
					outValue = v;
					return true;
				}

				return false;
			}
		}

		if (token == key) {
			std::string eqToken;
			if (!(iss >> eqToken) || eqToken != "=")
				continue;

			if (iss >> outValue)
				return false;
		}
	}

	return false;
}

int parseIntValue(const std::string& line, const std::string& key) {
	std::string value;
	if (!parseKeyValue(line, key, value))
		return 0;

	try {
		return std::stoi(value);
	} catch (std::invalid_argument&) {
		return 0;
	}
}

float parseFloatValue(const std::string& line, const std::string& key) {
	std::string value;
	if (!parseKeyValue(line, key, value))
		return 0.0f;

	try {
		return std::stof(value);
	} catch (std::invalid_argument&) {
		return 0.0f;
	}
}

}

namespace Blackthorn::Fonts {

std::shared_ptr<Graphics::Shader> BitmapFont::shader = nullptr;

BitmapFont::BitmapFont()
	: cache(FontConfig::getCurrent().maxCachedText)
	, dynamicTextCache(FontConfig::getCurrent().maxCachedText)
{
	const FontConfig& cfg = FontConfig::getCurrent();

	MAX_TEXT_GLYPHS = cfg.maxTextGlyphs;
	MAX_VERTICES = cfg.maxTextGlyphs * 4;

	if (shader == nullptr)
		initializeShader();

	initBuffers();
	initDynamicBuffers();
}

BitmapFont::BitmapFont(BitmapFont&& other) noexcept
	: vao(std::move(other.vao))
	, vbo(std::move(other.vbo))
	, dynVAO(std::move(other.dynVAO))
	, dynVBO(std::move(other.dynVBO))
	, texture(std::move(other.texture))
	, glyphs(std::move(other.glyphs))
	, lineHeight(other.lineHeight)
	, spaceWidth(other.spaceWidth)
	, tabWidth(other.tabWidth)
	, cache(std::move(other.cache))
	, dynamicTextCache(std::move(other.dynamicTextCache))
{}

BitmapFont& BitmapFont::operator=(BitmapFont&& other) noexcept {
	if (this != &other) {
		vao = std::move(other.vao);
		vbo = std::move(other.vbo);
		dynVAO = std::move(other.dynVAO);
		dynVBO = std::move(other.dynVBO);
		texture = std::move(other.texture);
		glyphs = std::move(other.glyphs);
		lineHeight = other.lineHeight;
		spaceWidth = other.spaceWidth;
		tabWidth = other.tabWidth;
		cache = std::move(other.cache);
		dynamicTextCache = std::move(other.dynamicTextCache);
	}

	return *this;
}

void BitmapFont::initBuffers() {
	vao = std::make_unique<Graphics::VAO>(true);
	vbo = std::make_unique<Graphics::VBO>(true);

	vao->bind();
	vbo->bind();

	vbo->setData(nullptr, MAX_VERTICES * sizeof(Vertex), GL_DYNAMIC_DRAW);

	vao->enableAttrib(0, 2, GL_FLOAT, sizeof(Vertex), offsetof(Vertex, position));
	vao->enableAttrib(1, 2, GL_FLOAT, sizeof(Vertex), offsetof(Vertex, texCoord));
	vao->enableAttrib(2, 4, GL_FLOAT, sizeof(Vertex), offsetof(Vertex, color));

	Graphics::VBO::unbind();
	Graphics::VAO::unbind();
}

void BitmapFont::initDynamicBuffers() {
	dynVAO = std::make_unique<Graphics::VAO>(true);
	dynVBO = std::make_unique<Graphics::VBO>(true);

	dynVAO->bind();
	dynVBO->bind();

	dynVBO->setData(nullptr, MAX_TEXT_GLYPHS * sizeof(Text::GlyphInstance), GL_DYNAMIC_DRAW);
	size_t stride = sizeof(Text::GlyphInstance);

	dynVAO->enableAttrib(3, 2, GL_FLOAT, stride, offsetof(Text::GlyphInstance, position), 1);
	dynVAO->enableAttrib(4, 2, GL_FLOAT, stride, offsetof(Text::GlyphInstance, size), 1);
	dynVAO->enableAttrib(5, 4, GL_FLOAT, stride, offsetof(Text::GlyphInstance, uv), 1);
	dynVAO->enableAttrib(6, 4, GL_FLOAT, stride, offsetof(Text::GlyphInstance, color), 1);
	dynVAO->enableAttrib(7, 1, GL_FLOAT, stride, offsetof(Text::GlyphInstance, z), 1);
	dynVAO->enableAttrib(8, 1, GL_FLOAT, stride, offsetof(Text::GlyphInstance, rotation), 1);
	dynVAO->enableAttrib(9, 2, GL_FLOAT, stride, offsetof(Text::GlyphInstance, shadowOffset), 1);
	dynVAO->enableAttrib(10, 4, GL_FLOAT, stride, offsetof(Text::GlyphInstance, shadowColor), 1);
	dynVAO->enableAttrib(11, 1, GL_FLOAT, stride, offsetof(Text::GlyphInstance, shadowBlur), 1);
	dynVAO->enableAttrib(12, 2, GL_FLOAT, stride, offsetof(Text::GlyphInstance, shake), 1);

	Graphics::VAO::unbind();
	Graphics::VBO::unbind();
}

bool BitmapFont::loadFromFile(const std::filesystem::path& texturePath, const std::filesystem::path& metricsPath) {
	const auto texPathString = texturePath.string();
	const auto metPathString = metricsPath.string();

	texture = std::make_unique<Graphics::Texture>(texturePath);

	if (!texture->isValid()) {
		BT_ERROR("BitmapFont: Failed to load font texture: {}", texPathString);
		return false;
	}

	std::ifstream file(metricsPath);

	if (!file.is_open()) {
		BT_ERROR("BitmapFont: Failed to load font metrics: {}", metPathString);
		return false;
	}

	return parseMetricsText(file, metPathString);
}

bool BitmapFont::loadFromMemory(const U8* textureData, size_t textureSize, const U8* metricsData, size_t metricsSize) {
	if (!textureData || textureSize == 0 || !metricsData || metricsSize == 0) {
		BT_ERROR("BitmapFont: loadFromMemory called with empty data");
		return false;
	}

	SDL_IOStream* texStream = SDL_IOFromConstMem(textureData, static_cast<int>(textureSize));
	if (!texStream) {
		BT_ERROR("BitmapFont: SDL_IOFromConstMem failed for texture: {}", SDL_GetError());
		return false;
	}

	SDL_Surface* surface = IMG_Load_IO(texStream, true);
	if (!surface) {
		BT_ERROR("BitmapFont: Failed to load font texture from memory: {}", SDL_GetError());
		return false;
	}

	texture = std::make_unique<Graphics::Texture>();
	texture->loadFromSurface(surface);
	SDL_DestroySurface(surface);

	if (!texture->isValid()) {
		BT_ERROR("BitmapFont: Failed to create texture from in-memory font data");
		return false;
	}

	std::string metricsText(reinterpret_cast<const char*>(metricsData), metricsSize);
	std::istringstream metricsStream(metricsText);

	return parseMetricsText(metricsStream, "<memory>");
}

bool BitmapFont::parseMetricsText(std::istream& stream, const std::string& sourceLabel) {
	std::string line;
	int lineNum = 0;

	glyphs.clear();
	baseline = 0.0f;
	lineHeight = 0.0f;

	while (std::getline(stream, line)) {
		lineNum++;

		size_t commentPos = line.find('#');
		if (commentPos != std::string::npos)
			line.resize(commentPos);

		line.erase(0, line.find_first_not_of(" \t"));
		line.erase(line.find_last_not_of(" \t") + 1);

		if (line.empty())
			continue;

		std::istringstream iss(line);
		std::string command;
		iss >> command;
		String::toLowerInPlace(command);

		if (command == "common" || command == "global") {
			lineHeight = parseFloatValue(line, "lineheight");
			baseline = parseFloatValue(line, "baseline");

			if (baseline == 0.0f)
				baseline = parseFloatValue(line, "base");

		} else if (command == "char") {
			U32 id = parseIntValue(line, "id");

			if (id == 0) {
				BT_WARN("BitmapFont: Skipping glyph with missing/invalid id in {}", sourceLabel);
				continue;
			}

			Glyph glyph{};
			glyph.rect.x = parseFloatValue(line, "x");
			glyph.rect.y = parseFloatValue(line, "y");

			glyph.rect.w = parseFloatValue(line, "width");
			if (glyph.rect.w == 0.0f)
				glyph.rect.w = parseFloatValue(line, "w");

			glyph.rect.h = parseFloatValue(line, "height");
			if (glyph.rect.h == 0.0f)
				glyph.rect.h = parseFloatValue(line, "h");

			glyph.xOffset = parseIntValue(line, "xoffset");
			glyph.yOffset = parseIntValue(line, "yoffset");
			glyph.xAdvance = parseIntValue(line, "xadvance");

			glyphs[id] = glyph;
		} else {
			BT_WARN(
				"BitmapFont: Unknown command '{}' on line {} in {}",
				command, lineNum, sourceLabel
			);
		}
	}

	if (baseline == 0.0f && lineHeight > 0.0f) {
		for (const auto& [id, glyph] : glyphs)
			baseline = std::max(baseline, static_cast<float>(-glyph.yOffset));

		if (baseline == 0.0f)
			baseline = lineHeight * 0.25f;
	}

	if (glyphs.count(' ')) {
		spaceWidth = glyphs[' '].xAdvance;
	} else {
		spaceWidth = lineHeight * 0.25f;
	}

	tabWidth = spaceWidth * 4.0f;

	BT_DEBUG(
		"BitmapFont loaded\n"
		"    metrics source: {}\n"
		"    glyphs: {}\n"
		"    lineHeight: {:.1f}\n"
		"    baseline: {:.1f}\n"
		"    spaceWidth: {:.1f}",
		sourceLabel,
		glyphs.size(),
		lineHeight,
		baseline,
		spaceWidth
	);

	return true;
}

bool BitmapFont::loadFromBTFont(const std::filesystem::path& btfPath) {
	const auto pathStr = btfPath.string();
	std::ifstream file(btfPath, std::ios::binary);

	if (!file) {
		BT_ERROR("BitmapFont: Failed to open BTF file: {}", pathStr);
		return false;
	}

	return parseBTFontStream(file, pathStr);
}

bool BitmapFont::loadFromBTFontMemory(const U8* data, size_t size) {
	if (!data || size == 0) {
		BT_ERROR("BitmapFont: loadFromBTFontMemory called with empty data");
		return false;
	}

	std::string buffer(reinterpret_cast<const char*>(data), size);
	std::istringstream stream(buffer, std::ios::binary);

	return parseBTFontStream(stream, "<memory>");
}

bool BitmapFont::parseBTFontStream(std::istream& stream, const std::string& sourceLabel) {
	char sign[4];
	stream.read(sign, 4);
	if (sign[0] != 'B' || sign[1] != 'T' || sign[2] != 'F' || sign[3] != '\0') {
		BT_ERROR("BitmapFont: Invalid BTF file format: {}", sourceLabel);
		return false;
	}

	U16 version;
	stream.read(reinterpret_cast<char*>(&version), sizeof(version));

	if (version != 1) {
		BT_ERROR("BitmapFont: Unsupported BTF version {} in file: {}", version, sourceLabel);
		return false;
	}

	stream.read(reinterpret_cast<char*>(&lineHeight), sizeof(float));
	stream.read(reinterpret_cast<char*>(&baseline), sizeof(float));
	stream.read(reinterpret_cast<char*>(&spaceWidth), sizeof(float));

	U32 imageSize;
	stream.read(reinterpret_cast<char*>(&imageSize), sizeof(imageSize));

	std::vector<U8> imageData(imageSize);
	stream.read(reinterpret_cast<char*>(imageData.data()), imageSize);

	SDL_IOStream* rw = SDL_IOFromConstMem(imageData.data(), imageSize);
	if (!rw) {
		BT_ERROR("BitmapFont: Failed to create SDL_IOStream from image data");
		return false;
	}

	SDL_Surface* surface = IMG_Load_IO(rw, true);
	if (!surface) {
		BT_ERROR("BitmapFont: Failed to load image from BTF: {}", SDL_GetError());
		return false;
	}

	texture = std::make_unique<Graphics::Texture>();
	texture->loadFromSurface(surface);
	SDL_DestroySurface(surface);

	if (!texture->isValid()) {
		BT_ERROR("BitmapFont: Failed to create texture from BTF image data");
		return false;
	}

	U32 glyphCount;
	stream.read(reinterpret_cast<char*>(&glyphCount), sizeof(glyphCount));

	glyphs.clear();

	for (U32 i = 0; i < glyphCount; ++i) {
		U32 codePoint;

		Glyph glyph;

		stream.read(reinterpret_cast<char*>(&codePoint), sizeof(codePoint));
		stream.read(reinterpret_cast<char*>(&glyph.rect.x), sizeof(glyph.rect.x));
		stream.read(reinterpret_cast<char*>(&glyph.rect.y), sizeof(glyph.rect.y));
		stream.read(reinterpret_cast<char*>(&glyph.rect.w), sizeof(glyph.rect.w));
		stream.read(reinterpret_cast<char*>(&glyph.rect.h), sizeof(glyph.rect.h));
		stream.read(reinterpret_cast<char*>(&glyph.xOffset), sizeof(glyph.xOffset));
		stream.read(reinterpret_cast<char*>(&glyph.yOffset), sizeof(glyph.yOffset));
		stream.read(reinterpret_cast<char*>(&glyph.xAdvance), sizeof(glyph.xAdvance));

		glyphs[codePoint] = glyph;
	}

	tabWidth = spaceWidth * 4.0f;

	BT_DEBUG(
		"BitmapFont loaded\n"
		"    source: {}\n"
		"    glyphs: {}\n"
		"    lineHeight: {:.1f}\n"
		"    baseline: {:.1f}\n"
		"    spaceWidth: {:.1f}",
		sourceLabel,
		glyphs.size(),
		lineHeight,
		baseline,
		spaceWidth
	);

	return true;
}

Text::Metrics BitmapFont::measure(std::string_view text, float scale, float maxWidth, bool useMarkup) {
	std::string plain;
	std::string_view layoutText = text;

	if (useMarkup) {
		auto m = parseMarkup(text);
		plain = std::move(m.plainText);
		layoutText = plain;
	}

	const Layout layout = buildLayout(layoutText, scale, maxWidth);
	return {
		.width=layout.totalWidth,
		.height=layout.totalHeight,
		.lineCount=layout.lines.size()
	};
}

void BitmapFont::draw(std::string_view text, const glm::vec2& position, const Text::DrawParams& params) {
	if (!isLoaded() || text.empty())
		return;

	std::string plain;
	std::vector<TextStyle> markupStyles;
	std::string_view layoutText = text;

	if (params.useMarkup) {
		auto m = parseMarkup(text);
		plain = std::move(m.plainText);
		markupStyles = std::move(m.charStyles);
		layoutText = plain;
	}

	const Layout layout = buildLayout(layoutText, params.scale, params.maxWidth);
	vertexBuffer.clear();
	generateVertices(layout, params.scale, params.alignment, vertexBuffer, params.useMarkup ? &markupStyles : nullptr);

	if (vertexBuffer.empty())
		return;

	shader->bind();
	shader->setVec3("u_Offset", position.x, position.y, params.z);
	shader->setVec4("u_Color", params.color.r, params.color.g, params.color.b, params.color.a);

	vao->bind();
	vbo->waitFence();
	vbo->updateData(vertexBuffer);
	texture->bind();

	glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertexBuffer.size()));
	vbo->lockRange();
}

void BitmapFont::drawCached(std::string_view text, const glm::vec2& position, const Text::DrawParams& params) {
	if (!isLoaded() || text.empty())
		return;

	TextCacheKey key{ .text=std::string(text), .scale=params.scale, .maxWidth=params.maxWidth, .alignment=params.alignment, .markup=params.useMarkup };
	CachedText* cached = cache.get(key);

	if (!cached) {
		CachedText cacheEntry;

		std::string plain;
		std::vector<TextStyle> markupStyles;
		std::string_view layoutText = text;

		if (params.useMarkup) {
			auto m = parseMarkup(text);
			plain = std::move(m.plainText);
			markupStyles = std::move(m.charStyles);
			layoutText = plain;
		}

		const Layout layout = buildLayout(layoutText, params.scale, params.maxWidth);

		vertexBuffer.clear();
		generateVertices(layout, params.scale, params.alignment, vertexBuffer, params.useMarkup ? &markupStyles : nullptr);

		cacheEntry.vao.create();
		cacheEntry.vbo.create();

		cacheEntry.vao.bind();
		cacheEntry.vbo.setData(vertexBuffer.data(), vertexBuffer.size() * sizeof(Vertex), GL_STATIC_DRAW);
		cacheEntry.vao.enableAttrib(0, 2, GL_FLOAT, sizeof(Vertex), offsetof(Vertex, position));
		cacheEntry.vao.enableAttrib(1, 2, GL_FLOAT, sizeof(Vertex), offsetof(Vertex, texCoord));
		cacheEntry.vao.enableAttrib(2, 4, GL_FLOAT, sizeof(Vertex), offsetof(Vertex, color));

		cacheEntry.vertexCount = vertexBuffer.size();

		cache.put(key, std::move(cacheEntry));
		cached = cache.get(key);
	}

	shader->bind();
	shader->setVec3("u_Offset", position.x, position.y, params.z);
	shader->setVec4("u_Color", params.color.r, params.color.g, params.color.b, params.color.a);

	texture->bind();
	cached->vao.bind();

	glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(cached->vertexCount));
	Graphics::VAO::unbind();
	Graphics::Shader::unbind();
}

void BitmapFont::initializeShader() {
	if (!shader) {
		shader = std::make_shared<Graphics::Shader>();

		auto vertex = Resources::find("../resources/engine/shaders/font_bitmap.vert");
		auto frag = Resources::find("../resources/engine/shaders/font_bitmap.frag");

		shader->compileFromSource(
			{reinterpret_cast<const char*>(vertex->data), vertex->size},
			{reinterpret_cast<const char*>(frag->data), frag->size}
		);

		BT_DEBUG("BitmapFont: Shader initialized");
	}
}

void BitmapFont::cleanupShader() {
	shader.reset();
}

BitmapFont::Layout BitmapFont::buildLayout(std::string_view text, float scale, float maxWidth) const {
	Layout layout;
	auto& lines = layout.lines;
	auto& widths = layout.lineWidths;

	if (maxWidth <= 0.0f) {
		size_t start = 0;
		for (size_t i = 0; i < text.length(); ++i) {
			if (text[i] == '\n') {
				lines.push_back(text.substr(start, i - start));
				start = i + 1;
			}
		}

		if (start < text.length())
			lines.push_back(text.substr(start));
	} else {
		size_t lineStart = 0;
		size_t lastSpace = 0;
		float  currentWidth = 0.0f;

		for (size_t i = 0; i < text.length(); ++i) {
			char c = text[i];

			if (c == '\n') {
				lines.push_back(text.substr(lineStart, i - lineStart));
				lineStart = lastSpace = i + 1;
				currentWidth = 0.0f;
				continue;
			}

			float charWidth = 0.0f;
			if (c == ' ') {
				charWidth = spaceWidth * scale;
				lastSpace = i;
			} else if (c == '\t') {
				charWidth = tabWidth * scale;
			} else {
				auto it = glyphs.find(static_cast<U32>(c));
				if (it != glyphs.end())
					charWidth = it->second.xAdvance * scale;
			}

			currentWidth += charWidth;

			if (currentWidth > maxWidth) {
				if (lastSpace > lineStart) {
					lines.push_back(text.substr(lineStart, lastSpace - lineStart));
					lineStart = lastSpace + 1;
					i = lastSpace;
				} else {
					lines.push_back(text.substr(lineStart, i - lineStart));
					lineStart = i;
				}
				currentWidth = 0.0f;
			}
		}

		if (lineStart < text.length())
			lines.push_back(text.substr(lineStart));
	}

	widths.reserve(lines.size());
	for (const auto& line : lines) {
		float w = 0.0f;
		for (char c : line) {
			if (c == ' ') {
				w += spaceWidth * scale;
			} else if (c == '\t') {
				w += tabWidth   * scale;
			} else {
				auto it = glyphs.find(static_cast<U32>(c));
				if (it != glyphs.end())
					w += it->second.xAdvance * scale;
			}
		}

		widths.push_back(w);
		layout.totalWidth = std::max(layout.totalWidth, w);
	}

	layout.totalHeight = lineHeight * scale * static_cast<float>(lines.size());
	return layout;
}

void BitmapFont::generateVertices(const Layout& layout, float scale, Text::Alignment alignment, std::vector<Vertex>& outVertices, const std::vector<TextStyle>* markup) const {
	outVertices.clear();
	outVertices.reserve(layout.totalWidth > 0 ? layout.lines.size() * 32 : 8);

	const float texWidth  = static_cast<float>(texture->getWidth());
	const float texHeight = static_cast<float>(texture->getHeight());

	auto snap = [](float n) { return std::floorf(n + 0.5f); };

	size_t globalChar = 0;

	float currentY = 0.0f;
	for (size_t li = 0; li < layout.lines.size(); ++li) {
		const auto& line = layout.lines[li];
		float currentX   = 0.0f;

		switch (alignment) {
			case Text::Alignment::Center:
				currentX -= layout.lineWidths[li] * 0.5f;
				break;
			case Text::Alignment::Right:
				currentX -= layout.lineWidths[li];
				break;
			default:
				break;
		}

		for (char c : line) {
			Math::Color glyphColor = Math::Colors::White;
			if (markup && globalChar < markup->size())
				glyphColor = (*markup)[globalChar].color;

			++globalChar;

			if (c == ' ') {
				currentX += spaceWidth * scale;
				continue;
			} else if (c == '\t') {
				currentX += tabWidth * scale;
				continue;
			}

			auto it = glyphs.find(static_cast<U32>(c));
			if (it == glyphs.end())
				continue;

			const Glyph& glyph = it->second;
			float glyphX = snap(currentX - glyph.xOffset * scale) - 1;
			float glyphY = snap(currentY - (glyph.yOffset - 2) * scale) - 1;
			float glyphW = glyph.rect.w * scale;
			float glyphH = glyph.rect.h * scale;

			float u0 = glyph.rect.x / texWidth;
			float v0 = glyph.rect.y / texHeight;
			float u1 = (glyph.rect.x + glyph.rect.w) / texWidth;
			float v1 = (glyph.rect.y + glyph.rect.h) / texHeight;

			auto push = [&](const glm::vec2& p, const glm::vec2& uv) {
				outVertices.push_back({.position=p, .texCoord=uv, .color=glyphColor});
			};

			push({glyphX,          glyphY        }, {u0, v0});
			push({glyphX + glyphW, glyphY        }, {u1, v0});
			push({glyphX + glyphW, glyphY + glyphH}, {u1, v1});
			push({glyphX,          glyphY        }, {u0, v0});
			push({glyphX + glyphW, glyphY + glyphH}, {u1, v1});
			push({glyphX,          glyphY + glyphH}, {u0, v1});

			currentX += glyph.xAdvance * scale;
		}

		currentY += lineHeight * scale;
	}
}

void BitmapFont::generateInstances(const Layout& layout, float scale, Text::Alignment alignment, std::vector<Text::GlyphInstance>& out, const std::vector<TextStyle>* markup) const {
	out.clear();
	out.reserve(layout.totalWidth > 0 ? layout.lines.size() * 8 : 8);

	const float texWidth = static_cast<float>(texture->getWidth());
	const float texHeight = static_cast<float>(texture->getHeight());

	auto snap = [](float n) { return std::floorf(n + 0.5f); };

	size_t globalChar = 0;

	float currentY = 0.0f;
	for (size_t li = 0; li < layout.lines.size(); ++li) {
		const auto& line = layout.lines[li];
		float currentX = 0.0f;

		switch (alignment) {
			case Text::Alignment::Center:
				currentX -= layout.lineWidths[li] * 0.5f;
				break;
			case Text::Alignment::Right:
				currentX -= layout.lineWidths[li];
				break;
			default:
				break;
		}

		for (char c : line) {
			Math::Color glyphColor = Math::Colors::White;
			glm::vec2 shake(0.0f, 0.0f);

			if (markup && globalChar < markup->size()) {
				const TextStyle& style = (*markup)[globalChar];
				glyphColor = style.color;
				shake = glm::vec2(style.shakeStrength, style.shakeSpeed);
			}

			++globalChar;

			if (c == ' ') {
				currentX += spaceWidth * scale;
				continue;
			} else if (c == '\t') {
				currentX += tabWidth * scale;
				continue;
			}

			auto it = glyphs.find(static_cast<U32>(c));
			if (it == glyphs.end())
				continue;

			const Glyph& glyph = it->second;
			float glyphX = snap(currentX - glyph.xOffset * scale) - 1;
			float glyphY = snap(currentY - (glyph.yOffset - 2) * scale) - 1;
			float glyphW = glyph.rect.w * scale;
			float glyphH = glyph.rect.h * scale;

			float u0 = glyph.rect.x / texWidth;
			float v0 = glyph.rect.y / texHeight;
			float u1 = (glyph.rect.x + glyph.rect.w) / texWidth;
			float v1 = (glyph.rect.y + glyph.rect.h) / texHeight;

			Text::GlyphInstance inst{};
			inst.position = glm::vec2(glyphX, glyphY);
			inst.size = glm::vec2(glyphW, glyphH);
			inst.uv = glm::vec4(u0, v0, u1, v1);
			inst.color = glyphColor;
			inst.z = 0.0f;
			inst.scale = 1.0f;
			inst.rotation = 0.0f;
			inst.shadowOffset = glm::vec2(0.0f, 0.0f);
			inst.shadowColor = Math::Color(0.0f, 0.0f, 0.0f, 0.0f);
			inst.shadowBlur = 0.0f;
			inst.shake = shake;

			out.push_back(inst);

			currentX += glyph.xAdvance * scale;
		}

		currentY += lineHeight * scale;
	}
}

BitmapFont::DynamicText BitmapFont::buildDynamic(std::string_view text, float maxWidth, Text::Alignment alignment, bool useMarkup, float scale) {
	DynamicText result;

	if (!isLoaded() || text.empty())
		return result;

	std::string plain;
	std::vector<TextStyle> markupStyles;
	std::string_view layoutText = text;

	if (useMarkup) {
		auto m = parseMarkup(text);
		plain = std::move(m.plainText);
		markupStyles = std::move(m.charStyles);
		layoutText = plain;
	}

	const Layout layout = buildLayout(layoutText, scale, maxWidth);
	generateInstances(layout, scale, alignment, result.instances, useMarkup ? &markupStyles : nullptr);

	result.width = layout.totalWidth;
	result.height = layout.totalHeight;

	return result;
}

void BitmapFont::renderDynamic(const std::vector<Text::GlyphInstance>& instances, const glm::vec2& position, float z, const Math::Color& color) {
	if (instances.empty())
		return;

	std::vector<Text::GlyphInstance> ordered = instances;
	auto shadowEnd = std::partition(ordered.begin(), ordered.end(), [](const Text::GlyphInstance& inst) {
		return inst.shadowColor.a > 0.01f;
	});

	const GLsizei shadowCount = static_cast<GLsizei>(std::distance(ordered.begin(), shadowEnd));
	const GLsizei totalCount = static_cast<GLsizei>(ordered.size());

	shader->bind();
	shader->setVec3("u_Offset", position.x, position.y, z);
	shader->setVec4("u_Color", color.r, color.g, color.b, color.a);
	shader->setBool("u_DynamicMode", true);
	shader->setInt("u_Texture", 0);

	texture->bind();

	dynVAO->bind();
	dynVBO->bind();

	dynVBO->waitFence();
	dynVBO->updateData(ordered);

	if (shadowCount > 0) {
		shader->setBool("u_ShadowPass", true);
		glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, shadowCount);
	}

	shader->setBool("u_ShadowPass", false);
	glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, totalCount);
	dynVBO->lockRange();

	Graphics::VAO::unbind();
	Graphics::Shader::unbind();
}

void BitmapFont::drawDynamic(const DynamicText& dyn, const glm::vec2& position, [[maybe_unused]] float scale, float z, const Math::Color& color) {
	if (dyn.instances.empty())
		return;

	renderDynamic(dyn.instances, position, z, color);
}

void BitmapFont::drawDynamic(std::string_view text, const glm::vec2& position, const Text::DrawParams& params) {
	if (!isLoaded() || text.empty())
		return;

	TextCacheKey key { .text=std::string(text), .scale=params.scale, .maxWidth=params.maxWidth, .alignment=params.alignment, .markup=params.useMarkup };

	DynamicText* cached = dynamicTextCache.get(key);
	if (!cached) {
		DynamicText built = buildDynamic(text, params.maxWidth, params.alignment, params.useMarkup, params.scale);
		dynamicTextCache.put(key, std::move(built));
		cached = dynamicTextCache.get(key);
	}

	drawDynamic(*cached, position, params.scale, params.z, params.color);
}

} // namespace Blackthorn
