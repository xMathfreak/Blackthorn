#include "Blackthorn/Core/Engine.hpp"

#include <SDL3_ttf/SDL_ttf.h>

#include "Blackthorn/Assets/BuiltinAssetTypes.hpp"
#include "Blackthorn/Core/Settings.hpp"
#include "Blackthorn/Debug/Logger.hpp"
#include "Blackthorn/Debug/Profiler.hpp"
#include "Blackthorn/Fonts/BitmapFont.hpp"
#include "Blackthorn/Fonts/TrueTypeFont.hpp"
#include "Blackthorn/Graphics/BlendMode.hpp"
#include "Blackthorn/Scene/ClientSceneManager.hpp"
#include "Scene/SceneContext.hpp"
#include "Blackthorn/Threads/Relax.hpp"
#include "Blackthorn/UI/UIManager.hpp"

#include "Blackthorn/Animation/SpriteClipLoader.hpp"
#include "Blackthorn/Audio/AudioLoader.hpp"
#include "Blackthorn/Fonts/BitmapFontLoader.hpp"
#include "Blackthorn/Fonts/TrueTypeFontLoader.hpp"
#include "Blackthorn/Graphics/ShaderLoader.hpp"
#include "Blackthorn/Graphics/TextureLoader.hpp"
#include "Blackthorn/Localization/LocalizationLoader.hpp"
#include "Blackthorn/Particles/ParticleEffectLoader.hpp"

namespace Blackthorn {

namespace {

inline std::string getSIMDInfo() {
	std::string simd = "scalar"; // default

#if defined(GLM_FORCE_INTRINSICS)
	// GCC / Clang
	#if defined(__AVX512F__)
		simd = "AVX-512";
	#elif defined(__AVX2__)
		simd = "AVX2";
	#elif defined(__AVX__)
		simd = "AVX";
	#elif defined(__SSE4_2__)
		simd = "SSE4.2";
	#elif defined(__SSE4_1__)
		simd = "SSE4.1";
	#elif defined(__SSSE3__)
		simd = "SSSE3";
	#elif defined(__SSE3__)
		simd = "SSE3";
	#elif defined(__SSE2__)
		simd = "SSE2";
	#else
		simd = "unknown SIMD";
	#endif

	// MSVC
	#ifdef _MSC_VER
		#if defined(__AVX512F__)
			simd = "AVX-512";
		#elif defined(__AVX2__)
			simd = "AVX2";
		#elif defined(__AVX__)
			simd = "AVX";
		#elif defined(__SSE4_2__)
			simd = "SSE4.2";
		#elif defined(__SSE4_1__)
			simd = "SSE4.1";
		#elif defined(__SSSE3__)
			simd = "SSSE3";
		#elif defined(__SSE3__)
			simd = "SSE3";
		#elif defined(__SSE2__) || defined(_M_IX86_FP) && _M_IX86_FP >= 2
			simd = "SSE2";
		#endif
	#endif

#endif // GLM_FORCE_INTRINSICS

	return simd;
}

} // anonymous namespace

Engine::Engine() = default;

Engine::~Engine() {
	shutdown();
}

Scene::ISceneContext& Engine::getSceneContext() {
	return static_cast<Scene::ISceneContext&>(*simContext);
}

Scene::ClientSceneManager& Engine::getSceneManager() {
	return static_cast<Scene::ClientSceneManager&>(*sceneManager);
}

Audio::AudioManager& Engine::getAudioManager() {
	return *audioManager;
}

Input::InputManager& Engine::getInputManager() {
	return inputManager;
}

Graphics::Renderer& Engine::getRenderer() {
	return *renderer;
}

Particles::ParticleRenderer& Engine::getParticleRenderer() {
	return *particleRenderer;
}

bool Engine::init(const EngineConfig& cfg) {
	if (!Runtime::init(cfg))
		return false;

	Fonts::FontConfig::setCurrent(cfg.fonts);

	sceneManager = std::make_unique<Scene::ClientSceneManager>();

	initGraphics(cfg);
	if (!window || !glContext) {
		shutdown();
		return false;
	}

	SDL_InitSubSystem(SDL_INIT_GAMEPAD);

	audioManager = std::make_unique<Audio::AudioManager>();
	audioManager->setAssetResolver(assetManager->resolver());

	initAssetLoaders();
	Particles::BehaviorFactory::instance().registerBuiltins();

	applyEngineSettings();

	if (!audioManager->init(cfg.audio)) {
		shutdown();
		return false;
	}

	try {
		renderer = std::make_unique<Graphics::Renderer>(cfg.render);
		renderer->setPostProcessingEnabled(
			*Core::Settings::instance().get<bool>("graphics", "post_processing")
		);

		particleRenderer = std::make_unique<Particles::ParticleRenderer>();
	} catch (const std::exception& e) {
		BT_ERROR("Renderer: Failed to initialize: {}", e.what());
		shutdown();
		return false;
	}

	int w, h;
	SDL_GetWindowSizeInPixels(window, &w, &h);
	renderer->onWindowResized(w, h);
	UI::UIManager::onWindowResize(w, h);

	inputManager.setTargetWindow(window);

	simContext = std::make_unique<Scene::SceneContextImpl>(
		*audioManager,
		*assetManager,
		*connectionManager,
		inputManager,
		*jobSystem,
		*sceneManager,
		*simClock,
		*renderer,
		*particleRenderer,
		*saveManager,
		localizationManager
	);

	sceneManager->setContext(*simContext);

	applyPostProcessing();
	logEngineInfo();

	BT_LOG("Engine: Core runtime ready");
	return true;
}

void Engine::initGraphics(const EngineConfig& cfg) {
	if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
		BT_ERROR("SDL: Failed to initialize video or audio subsystem(s): {}", SDL_GetError());
		return;
	}

	if (!TTF_Init()) {
		BT_ERROR("SDL_ttf: Failed to initialize font subsystem: {}", SDL_GetError());
		return;
	}

	SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, cfg.render.openglMajor);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, cfg.render.openglMinor);

	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, cfg.render.depthBits);
	SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, cfg.render.stencilBits);

	auto& settings = Core::Settings::instance();

	int msaaSamples = *settings.get<int>("graphics", "msaa_samples");
	if (msaaSamples > 0) {
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, msaaSamples);
	}

	SDL_WindowFlags windowFlags = SDL_WINDOW_OPENGL;

	if (cfg.window.resizable)
		windowFlags |= SDL_WINDOW_RESIZABLE;

	window = SDL_CreateWindow(
		cfg.window.title.c_str(),
		cfg.window.width, cfg.window.height,
		windowFlags
	);

	if (!window) {
		BT_ERROR("Window: Failed to create SDL window: {}", SDL_GetError());
		return;
	}

	windowFlags = SDL_GetWindowFlags(window);
	windowFocused = (windowFlags & SDL_WINDOW_INPUT_FOCUS) != 0;
	windowMinimized = (windowFlags & SDL_WINDOW_MINIMIZED) != 0;

	glContext = SDL_GL_CreateContext(window);
	if (!glContext) {
		BT_ERROR("Renderer (OpenGL): Failed to create GL context: {}", SDL_GetError());
		return;
	}

	if (!SDL_GL_MakeCurrent(window, glContext)) {
		BT_ERROR("Renderer (OpenGL): Failed to make context current: {}", SDL_GetError());
		return;
	}

	if (gladLoadGL(SDL_GL_GetProcAddress) == 0) {
		BT_ERROR("Renderer (OpenGL): Failed to initialize GLAD");
		return;
	}

	Graphics::setBlendMode(Graphics::BlendMode::Alpha);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);

	if (msaaSamples > 0)
		glEnable(GL_MULTISAMPLE);
}

void Engine::initAssetLoaders() {
	assetManager->registerLoader<Audio::AudioClip>(
		Assets::TypeID::Audio,
		std::make_unique<Audio::AudioLoader>(),
		std::make_unique<Audio::AsyncAudioLoader>()
	);

	assetManager->registerLoader<Graphics::Texture>(
		Assets::TypeID::Texture,
		std::make_unique<Graphics::TextureLoader>(),
		std::make_unique<Graphics::AsyncTextureLoader>()
	);

	assetManager->registerLoader<Graphics::Shader>(
		Assets::TypeID::Shader,
		std::make_unique<Graphics::ShaderLoader>(),
		std::make_unique<Graphics::AsyncShaderLoader>()
	);

	assetManager->registerLoader<Fonts::BitmapFont>(
		Assets::TypeID::BitmapFont,
		std::make_unique<Fonts::BitmapFontLoader>(),
		std::make_unique<Fonts::AsyncBitmapFontLoader>()
	);

	assetManager->registerLoader<Fonts::TrueTypeFont>(
		Assets::TypeID::TrueTypeFont,
		std::make_unique<Fonts::TrueTypeFontLoader>(),
		std::make_unique<Fonts::AsyncTrueTypeFontLoader>()
	);

	assetManager->registerLoader<Animation::SpriteClip>(
		Assets::TypeID::SpriteClip,
		std::make_unique<Animation::SpriteClipLoader>(),
		std::make_unique<Animation::AsyncSpriteClipLoader>()
	);

	assetManager->registerLoader<Particles::ParticleEffect>(
		Assets::TypeID::ParticleEffect,
		std::make_unique<Particles::ParticleEffectLoader>(*assetManager),
		std::make_unique<Particles::AsyncParticleEffectLoader>()
	);

	assetManager->registerLoader<Localization::LocalizationSource>(
		Assets::TypeID::Localization,
		std::make_unique<Localization::LocalizationSourceLoader>(localizationManager),
		std::make_unique<Localization::AsyncLocalizationSourceLoader>(localizationManager)
	);
}

void Engine::shutdown() {
	if (!initialized)
		return;

	Fonts::TrueTypeFont::cleanupShader();
	Fonts::BitmapFont::cleanupShader();
	Particles::ParticleRenderer::cleanupShader();

	particleRenderer.reset();
	renderer.reset();
	audioManager.reset();

	assetManager.reset();
	cleanupGraphics();
	SDL_QuitSubSystem(SDL_INIT_GAMEPAD);

	Runtime::shutdown();
}

void Engine::cleanupGraphics() {
	if (glContext) {
		SDL_GL_DestroyContext(glContext);
		glContext = nullptr;
	}

	if (window) {
		SDL_DestroyWindow(window);
		window = nullptr;
	}

	TTF_Quit();
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

void Engine::run() {
	if (!initialized) {
		BT_ERROR("Cannot run: Engine not initialized");
		return;
	}

	installSignalHandlers();

	U64 lastTime = SDL_GetPerformanceCounter();
	float accumulated = 0.0f;
	const float freq = static_cast<float>(SDL_GetPerformanceFrequency());

	running = true;

	#ifdef BLACKTHORN_DEBUG
		auto& profiler = Debug::Profiler::instance();
	#endif

	while (running && !signalReceived.load(std::memory_order::relaxed)) {
		#ifdef BLACKTHORN_DEBUG
			profiler.beginFrame();
			PROFILE_SCOPE("Frame");
		#endif

		const U64 now = SDL_GetPerformanceCounter();
		float frameTime = static_cast<float>(now - lastTime) / freq;
		lastTime = now;

		{
			PROFILE_SCOPE("Events");
			processEvents();
		}

		if (frameTime > config.timing.maxDeltaTime) {
			BT_WARN(
				"Timing: Frame time capped {:.3f} -> {:.3f}",
				frameTime, config.timing.maxDeltaTime
			);

			frameTime = config.timing.maxDeltaTime;
		}

		accumulated += frameTime;

		int numFixed = 0;
		float accumulatedCopy = accumulated;

		while (accumulatedCopy >= config.timing.fixedDeltaTime
			 && numFixed < config.timing.maxFixedUpdates)
		{
			accumulatedCopy -= config.timing.fixedDeltaTime;
			++numFixed;
		}

		if (numFixed >= config.timing.maxFixedUpdates) {
			#ifdef BLACKTHORN_DEBUG
				BT_WARN("Timing: Fixed update count capped at {}", numFixed);
			#endif

			accumulated = 0.0f;
		} else {
			accumulated = accumulatedCopy;
		}

		{
			PROFILE_SCOPE("Fixed Update Loop");
			for (int i = 0; i < numFixed; ++i) {
				PROFILE_SCOPE("Fixed Update");
				fixedUpdate(config.timing.fixedDeltaTime);
			}
		}

		{
			PROFILE_SCOPE("Update");
			update(frameTime);
		}

		{
			PROFILE_SCOPE("Late Update");
			lateUpdate(frameTime);
		}

		jobSystem->flushMainThread();

		const float alpha = accumulated / config.timing.fixedDeltaTime;

		{
			PROFILE_SCOPE("Render");
			render(alpha);
		}

		const int fpsLimit = windowMinimized
			? minimizedFPS.get()
			: (!windowFocused
				? unfocusedFPS.get()
				: (frameCapEnabled.get() ? targetFPS.get() : 0));

		if (fpsLimit > 0 && !vsyncEnabled.get()) {
			const int fps = std::max(fpsLimit, 1);
			const float target = 1.0f / static_cast<float>(fps);

			constexpr float spinWindow = 0.001f;

			while (true) {
				const float elapsed = static_cast<float>(SDL_GetPerformanceCounter() - now) / freq;
				const float remaining = target - elapsed;

				if (remaining <= 0.0f)
					break;

				if (remaining > spinWindow)
					SDL_Delay(1);
				else
					Threads::relax();
			}
		}

		#ifdef BLACKTHORN_DEBUG
			static float logTimer = 0.0f;
			logTimer += frameTime;
			profiler.endFrame();

			if (logTimer >= config.debug.profilingLogInterval) {
				logProfilingInfo();
				logTimer = 0.0f;
			}
		#endif
	}
}

void Engine::render(float alpha) {
	const float fixedTime = static_cast<float>(simClock->getTotalSimulatedTime());
	const float smoothTime = fixedTime + alpha * simClock->getTickDuration();
	renderer->setTime(smoothTime, fixedTime);

	renderer->beginScene();
	getSceneManager().render(alpha);
	renderer->endScene();
	SDL_GL_SwapWindow(window);
}

void Engine::update(float dt) {
	Runtime::update(dt);
	audioManager->update();
	inputManager.update(dt);
}

void Engine::processEvents() {
	auto& settings = Core::Settings::instance();

	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		inputManager.handleEvent(event);

		switch (event.type) {
			case SDL_EVENT_QUIT:
				running = false;
				break;

			case SDL_EVENT_WINDOW_RESIZED: {
				int pw, ph;
				SDL_GetWindowSizeInPixels(window, &pw, &ph);

				if (pw != config.window.width || ph != config.window.height) {
					config.window.width = pw;
					config.window.height = ph;

					renderer->onWindowResized(pw, ph);
					UI::UIManager::onWindowResize(pw, ph);

					if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED)) {
						settings.set<int>("window", "width", pw);
						settings.set<int>("window", "height", ph);
					}
				}
				break;
			}

			case SDL_EVENT_WINDOW_FOCUS_GAINED:
				if (*settings.get<bool>("window", "fullscreen"))
					SDL_SetWindowFullscreen(window, true);

				windowFocused = true;

				break;

			case SDL_EVENT_WINDOW_FOCUS_LOST:
				if (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)
					SDL_SetWindowFullscreen(window, false);

				windowFocused = false;
				break;

			case SDL_EVENT_WINDOW_MAXIMIZED:
				settings.set<bool>("window", "maximized", true);
				windowMinimized = false;
				break;

			case SDL_EVENT_WINDOW_MINIMIZED:
				windowMinimized = true;
				break;

			case SDL_EVENT_WINDOW_RESTORED:
				settings.set<bool>("window", "maximized", false);
				windowMinimized = false;
				break;

			case SDL_EVENT_WINDOW_MOVED: {
				if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED)) {
					int x, y;
					SDL_GetWindowPosition(window, &x, &y);
					settings.set("window", "pos_x", x);
					settings.set("window", "pos_y", y);
				}
				break;
			}

			default:
				break;
		}
	}
}

void Engine::registerDefaultSettings(Core::Settings& s) {
	Runtime::registerDefaultSettings(s);

	s.setDefault("window", "width", config.window.width);
	s.setDefault("window", "height", config.window.height);
	s.setDefault("window", "fullscreen", false);
	s.setDefault("window", "vsync", true);
	s.setDefault("window", "minimized_fps", 10);
	s.setDefault("window", "unfocused_fps", 15);
	s.setDefault("window", "maximized", false);
	s.setDefault("window", "pos_x", SDL_WINDOWPOS_CENTERED);
	s.setDefault("window", "pos_y", SDL_WINDOWPOS_CENTERED);

	s.setDefault("graphics", "frame_cap", false);
	s.setDefault("graphics", "target_fps", 60);
	s.setDefault("graphics", "msaa_samples", 0);
	s.setDefault("graphics", "post_processing", true);
	s.setDefault("graphics", "brightness", 1.0f);
	s.setDefault("graphics", "contrast", 1.0f);
	s.setDefault("graphics", "saturation", 1.0f);
	s.setDefault("graphics", "gamma", 1.0f);
	s.setDefault("graphics", "vignette", false);
	s.setDefault("graphics", "vignette_intensity", 0.5f);

	s.setDefault("ui", "scale", 1.0f);

	s.setDefault("audio", "master_volume", 1.0f);
	s.setDefault("audio", "music_volume", 1.0f);
	s.setDefault("audio", "sfx_volume", 1.0f);
}

void Engine::applyEngineSettings() {
	Runtime::applyCoreSettings();

	auto& s = Core::Settings::instance();

	UI::UIManager::setGlobalUIScale(s.getOr<float>("ui", "scale", 1.0f));

	bool fullscreen = s.getOr<bool>("window", "fullscreen", false);
	bool maximized = s.getOr<bool>("window", "maximized", false);

	int width = *s.get<int>("window", "width");
	int height = *s.get<int>("window", "height");
	int posX = s.getOr<int>("window", "pos_x", SDL_WINDOWPOS_CENTERED);
	int posY = s.getOr<int>("window", "pos_y", SDL_WINDOWPOS_CENTERED);

	if (posX != SDL_WINDOWPOS_CENTERED && posY != SDL_WINDOWPOS_CENTERED) {
		int numDisplays;

		if (auto* displays = SDL_GetDisplays(&numDisplays)) {
			int displayIndex = 0;

			for (int i = 0; i < numDisplays; ++i) {
				SDL_Rect bounds;
				if (SDL_GetDisplayBounds(i, &bounds)) {
					if (posX >= bounds.x && posX < bounds.x + bounds.w &&
						posY >= bounds.y && posY < bounds.y + bounds.h
					) {
						displayIndex = i;
						break;
					}
				}
			}

			SDL_Rect usable;
			if (SDL_GetDisplayUsableBounds(displayIndex, &usable)) {
				const int margin = 50;
				posX = std::max(usable.x - width + margin, std::min(posX, usable.x + usable.w - margin));
				posY = std::max(usable.y - height + margin, std::min(posY, usable.y + usable.h - margin));
			}

			SDL_free(displays);
		}
	}

	SDL_SetWindowFullscreen(window, false);
	SDL_RestoreWindow(window);
	SDL_SetWindowSize(window, width, height);
	SDL_SetWindowPosition(window, posX, posY);

	if (fullscreen) {
		SDL_SetWindowFullscreen(window, true);
	} else if (maximized) {
		SDL_MaximizeWindow(window);
	}

	SDL_GL_SetSwapInterval(*s.get<bool>("window", "vsync") ? 1 : 0);

	audioManager->setCategoryVolume(Audio::AudioCategory::Master,
		*s.get<float>("audio", "master_volume"));
	audioManager->setCategoryVolume(Audio::AudioCategory::Music,
		*s.get<float>("audio", "music_volume"));
	audioManager->setCategoryVolume(Audio::AudioCategory::SFX,
		*s.get<float>("audio", "sfx_volume"));

	inputManager.loadSettings();
}

void Engine::applyPostProcessing() {
	if (!renderer)
		return;

	auto& s = Core::Settings::instance();

	renderer->setPostProcessingEnabled(
		s.getOr<bool>("graphics", "post_processing", true)
	);

	auto& shader = renderer->getScreenShader();
	shader.setFloat("u_Brightness", s.getOr<float>("graphics", "brightness", 1.0f));
	shader.setFloat("u_Contrast", s.getOr<float>("graphics", "contrast", 1.0f));
	shader.setFloat("u_Saturation", s.getOr<float>("graphics", "saturation", 1.0f));
	shader.setFloat("u_GammaCorrect", s.getOr<float>("graphics", "gamma", 1.0f));
	shader.setBool ("u_Vignette", s.getOr<bool> ("graphics", "vignette", false));
	shader.setFloat("u_VignetteIntensity", s.getOr<float>("graphics", "vignette_intensity", 0.5f));
}

void Engine::registerEngineCallbacks(Core::Settings& s) {
	Runtime::registerEngineCallbacks(s);

	vsyncEnabled.attach();
	minimizedFPS.attach();
	unfocusedFPS.attach();

	s.onChange<float>("ui", "scale", [](float v) {
		UI::UIManager::setGlobalUIScale(v);
	});

	s.onChange<bool>("window", "vsync", [](bool val) {
		SDL_GL_SetSwapInterval(val);
	});

	s.onChange<float>("audio", "master_volume", [this](float val) {
		audioManager->setCategoryVolume(Audio::AudioCategory::Master, val);
	});

	s.onChange<float>("audio", "music_volume", [this](float val) {
		audioManager->setCategoryVolume(Audio::AudioCategory::Music, val);
	});

	s.onChange<float>("audio", "sfx_volume", [this](float val) {
		audioManager->setCategoryVolume(Audio::AudioCategory::SFX, val);
	});

	auto applyPP = [this](bool) { applyPostProcessing(); };
	for (const char* key : {
		"post_processing", "brightness", "contrast",
		"saturation", "gamma", "vignette", "vignette_intensity"
	}) {
		s.onChange<bool>("graphics", key, applyPP);
	}
}

void Engine::logEngineInfo() {
	std::string glVersion =
		reinterpret_cast<const char*>(glGetString(GL_VERSION));
	std::string rd =
		reinterpret_cast<const char*>(glGetString(GL_RENDERER));

	GLint maxTex = 0, maxAttribs = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
	glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &maxAttribs);

	int depthBits = 0, stencilBits = 0, msaaSamples = 0;
	SDL_GL_GetAttribute(SDL_GL_DEPTH_SIZE, &depthBits);
	SDL_GL_GetAttribute(SDL_GL_STENCIL_SIZE, &stencilBits);
	SDL_GL_GetAttribute(SDL_GL_MULTISAMPLESAMPLES, &msaaSamples);

	BT_LOG(
		"Engine: Graphics Info\n"
		" OpenGL: {}\n"
		" Renderer: {}\n"
		" Max Texture Size: {}\n"
		" Max Vertex Attributes: {}\n"
		" Depth: {} bits | Stencil: {} bits | MSAA: {}x\n"
		" SIMD: {}",
		glVersion, rd, maxTex, maxAttribs,
		depthBits, stencilBits, msaaSamples,
		getSIMDInfo()
	);
}

} // namespace Blackthorn