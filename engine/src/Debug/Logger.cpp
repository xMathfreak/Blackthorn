#include "Blackthorn/Debug/Logger.hpp"

#include <chrono>
#include <ctime>
#include <filesystem>

#include <SDL3/SDL.h>

#include "Blackthorn/Threads/ThreadRegistry.hpp"

namespace Blackthorn::Debug {

Logger& Logger::instance() {
	static Logger logger;
	return logger;
}

Logger::Logger() = default;

Logger::~Logger() {
	shutdown();
}

void Logger::init(const PathResolver& pathResolver, const LoggerConfig& cfg) {
	std::lock_guard<std::mutex> lock(mutex);

	if (file.is_open())
		file.close();


	config = cfg;
	sdlMirror = cfg.mirrorToSDL;

	#ifdef BLACKTHORN_DEBUG
		currentLevel = LogLevel::Debug;
	#else
		currentLevel = LogLevel::Info;
	#endif

	openFile(pathResolver);

	if (file.is_open()) {
		initialized = true;
	}
}

void Logger::shutdown() {
	std::lock_guard<std::mutex> lock(mutex);

	if (!initialized)
		return;

	if (file.is_open()) {
		file.flush();
		file.close();
	}

	initialized = false;
}

void Logger::setLevel(LogLevel level) {
	currentLevel.store(level);
}

LogLevel Logger::getLevel() const {
	return currentLevel.load();
}

void Logger::setSDLMirrorEnabled(bool enabled) {
	sdlMirror.store(enabled);
}

bool Logger::isSDLMirrorEnabled() const {
	return sdlMirror.load();
}

bool Logger::isOpen() const {
	std::lock_guard<std::mutex> lock(mutex);
	return file.is_open();
}

void Logger::openFile(const PathResolver& pathResolver) {
	namespace fs = std::filesystem;

	auto resolvedDirectory = pathResolver.resolve(config.directory);

	std::error_code ec;
	fs::create_directories(resolvedDirectory, ec);

	if (ec) {
		SDL_LogError(
			SDL_LOG_CATEGORY_APPLICATION,
			"Logger: failed to create log directory '%ls': %s",
			resolvedDirectory.c_str(),
			ec.message().c_str()
		);
		return;
	}

	fs::path path = resolvedDirectory / config.filename;
	file.open(path, std::ios::out | std::ios::trunc);

	if (!file.is_open()) {
		SDL_LogError(
			SDL_LOG_CATEGORY_APPLICATION,
			"Logger: failed to open log file '%s'",
			path.string().c_str()
		);
	}
}

std::string Logger::formatEntry(LogTag tag, LogLevel level, std::string_view message,
	const char* srcFile, int srcLine) {
	auto now = std::chrono::system_clock::now();
	std::time_t t = std::chrono::system_clock::to_time_t(now);
	std::tm tm{};

	#ifdef _WIN32
		localtime_s(&tm, &t);
	#else
		localtime_r(&t, &tm);
	#endif

	char timeBuf[10]; // "HH:MM:SS\0"
	std::strftime(timeBuf, sizeof(timeBuf), "%H:%M:%S", &tm);

	std::string threadName = Threads::ThreadRegistry::instance().currentName();

	std::string entry = std::format("[{}] [{:<5}] ", timeBuf, levelTag(level));

	if (const char* name = tagName(tag))
		entry += std::format("[{}] ", name);

	entry += std::format("[{}] {}", threadName, message);

	if (srcFile && srcLine > 0)
		entry += std::format("  ({}:{})", stripPath(srcFile), srcLine);

	return entry;
}

const char* Logger::tagName(LogTag tag) {
	switch (tag) {
		case LogTag::Engine: return "ENGINE";
		case LogTag::Script: return "SCRIPT";
		case LogTag::Render: return "RENDER";
		case LogTag::Assets: return "ASSETS";
		case LogTag::None:   return nullptr;
	}
	return nullptr;
}

const char* Logger::levelTag(LogLevel level) {
	switch (level) {
		case LogLevel::Error:
			return "ERROR";
		case LogLevel::Warning:
			return "WARN";
		case LogLevel::Info:
			return "INFO";
		case LogLevel::Trace:
			return "TRACE";
		case LogLevel::Debug:
			return "DEBUG";
		default:
			return "UNKNOWN";
	}
}

const char* Logger::stripPath(const char* fullPath) {
	if (!fullPath)
		return "";

	const char* name = fullPath;

	for (const char* p = fullPath; *p != '\0'; ++p) {
		if (*p == '/' || *p == '\\')
			name = p + 1;
	}

	return name;
}

void Logger::forwardToSDL(LogLevel level, const char* entry) {
	switch (level) {
		case LogLevel::Error:
			SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", entry);
			break;
		case LogLevel::Warning:
			SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s", entry);
			break;
		case LogLevel::Debug:
			SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "%s", entry);
			break;
		default:
			SDL_Log("%s", entry);
			break;
	}
}

void Logger::logImpl(LogTag tag, LogLevel level, std::string_view message,
	const char* srcFile, int srcLine) {
	const bool mirror = sdlMirror.load(std::memory_order::relaxed);
	const std::string entry = formatEntry(tag, level, message, srcFile, srcLine);

	{
		std::lock_guard<std::mutex> lock(mutex);

		if (file.is_open()) {
			file << entry << '\n';

			if (level <= LogLevel::Warning)
				file.flush();
		}
	}

	if (mirror) {
		const char* name = tagName(tag);
		const std::string sdlText = name
			? std::format("[{}] {}", name, message)
			: std::string(message);
		forwardToSDL(level, sdlText.c_str());
	}
}

} // namespace Blackthorn::Debug