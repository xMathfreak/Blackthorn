#include "Blackthorn/Particles/ParticleEffectInstance.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "Blackthorn/Animation/SpriteClipPlayback.hpp"
#include "Blackthorn/Math/Color.hpp"
#include "Blackthorn/Particles/IBehavior.hpp"

namespace Blackthorn::Particles {

ParticleEffectInstance::ParticleEffectInstance(const ParticleEffect& effectRef, glm::vec2 wpos)
	: effect(&effectRef)
	, worldPosition(wpos)
{
	const auto configs = effect->getEmitters();

	emitters.resize(configs.size());

	U32 totalCapacity = 0;
	for (std::size_t i = 0; i < configs.size(); ++i) {
		const U32 capacity = configs[i].resolveCapacity();

		emitters[i].begin = totalCapacity;
		emitters[i].capacity = capacity;

		totalCapacity += capacity;
	}

	particles.resize(totalCapacity);
}

std::span<const Particle> ParticleEffectInstance::getParticles(U32 emitterIndex) const {
	const EmitterRuntime& runtime = emitters[emitterIndex];
	return {particles.data() + runtime.begin, runtime.count};
}

bool ParticleEffectInstance::isFinished() const {
	return std::ranges::all_of(
		emitters,
		[](const EmitterRuntime& emitter) {
			return emitter.emissionComplete && emitter.count == 0;
		}
	);
}

void ParticleEffectInstance::update(float dt, Math::Random& rng) {
	const auto configs = effect->getEmitters();

	for (std::size_t i = 0; i < configs.size(); ++i)
		updateEmitter(configs[i], emitters[i], dt, rng);
}

void ParticleEffectInstance::updateEmitter(const EmitterConfig& config, EmitterRuntime& runtime, float dt, Math::Random& rng) {
	// Behaviors operate on the full live set at once.
	{
		std::span<Particle> live(particles.data() + runtime.begin, runtime.count);

		for (const auto& behavior : config.behaviors)
			behavior->update(live, dt);
	}

	// Apply motion, age and culling within emitter's own range.
	glm::vec2 boundsMin(std::numeric_limits<float>::max());
	glm::vec2 boundsMax(std::numeric_limits<float>::lowest());

	for (U32 i = 0; i < runtime.count; ) {
		Particle& p = particles[runtime.begin + i];

		p.position += p.velocity * dt;
		p.age += dt;

		if (p.age >= p.lifetime) {
			// Move the last live particle into the dead slot, shrink the range
			// and re-check the same slot on the next iteration because it now
			// contains an unprocessed particle.
			particles[runtime.begin + i] = particles[runtime.begin + runtime.count - 1];
			--runtime.count;
			continue;
		}

		if (config.clip && config.clip->isValid()) {
			bool playing = true;
			Animation::advanceClip(*config.clip, p.currentFrame, p.frameElapsed, p.pingPongDir, playing, dt);
			p.sourceRect = config.clip->frames[p.currentFrame].sourceRect;
		}

		boundsMin = glm::min(boundsMin, p.position);
		boundsMax = glm::max(boundsMax, p.position);

		++i;
	}
	// Initial Burst
	if (!runtime.burstEmitted) {
		runtime.burstEmitted = true;

		for (U32 i = 0; i < config.burstCount; ++i) {
			if (!emitParticle(config, runtime, rng, boundsMin, boundsMax))
				break;
		}
	}

	// Determine how much of this frame is inside the emission window.
	float emissionDt = dt;

	if (config.emissionDuration.has_value()) {
		const float remaining = std::max(0.0f, *config.emissionDuration - runtime.emissionElapsed);
		emissionDt = std::min(dt, remaining);
	}

	runtime.emissionElapsed += emissionDt;

	if (emissionDt > 0.0f) {
		// Emit new particles up for this frame's dt, up to capacity
		runtime.emissionAccumulator += config.rate * emissionDt;

		while (runtime.emissionAccumulator >= 1.0f) {
			if (!emitParticle(config, runtime, rng, boundsMin, boundsMax))
				break;

			runtime.emissionAccumulator -= 1.0f;
		}
	}

	// Clamp to prevent burst of particles on when slots get freed.
	if (runtime.count >= runtime.capacity)
		runtime.emissionAccumulator = std::min(runtime.emissionAccumulator, 1.0f);

	runtime.bounds = (runtime.count == 0)
		? SDL_FRect{.x=0.0f, .y=0.0f, .w=0.0f, .h=0.0f}
		: SDL_FRect{
			.x=boundsMin.x, .y=boundsMin.y,
			.w=boundsMax.x - boundsMin.x, .h=boundsMax.y - boundsMin.y
		};

	runtime.emissionComplete =
		runtime.burstEmitted &&
		(config.rate <= 0.0f ||
		 (config.emissionDuration.has_value() &&
		  runtime.emissionElapsed >= *config.emissionDuration));
}

void ParticleEffectInstance::spawnParticle(Particle& p, const EmitterConfig& config, Math::Random& rng) {
	const float speed = config.speedRange.sample(rng);
	auto sampled = config.sampleEmission(rng);

	p.position = worldPosition + sampled.position;
	p.velocity = { std::cos(sampled.rotation) * speed, std::sin(sampled.rotation) * speed };
	p.color = Math::Colors::White;
	p.size = config.sizeRange.sample(rng);
	p.rotation = sampled.rotation;
	p.age = 0.0f;
	p.lifetime = config.lifetimeRange.sample(rng);
	p.sourceRect = SDL_FRect{.x=0.0f, .y=0.0f, .w=0.0f, .h=0.0f};
	p.currentFrame = 0;
	p.frameElapsed = 0.0f;
	p.pingPongDir = 1;

	if (config.clip && config.clip->isValid())
		p.sourceRect = config.clip->frames[0].sourceRect;
}

bool ParticleEffectInstance::emitParticle(const EmitterConfig& config, EmitterRuntime& runtime, Math::Random& rng, glm::vec2& boundsMin, glm::vec2& boundsMax) {
	if (runtime.count >= runtime.capacity)
		return false;

	Particle& p = particles[runtime.begin + runtime.count];
	spawnParticle(p, config, rng);

	boundsMin = glm::min(boundsMin, p.position);
	boundsMax = glm::max(boundsMax, p.position);

	++runtime.count;
	return true;
}

} // namespace Blackthorn::Particles
