#include <audio/soundscape.h>

#include <audio/synth.h>
#include <world/chunk.h>

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>

namespace {

const float pi = 3.14159265f;

// How loud each part is in the mix, at its loudest
const float humLoudness = 0.22f, musicLoudness = 0.5f, crackleLoudness = 0.7f;
const float footstepLoudness = 0.3f, runningFootstepLoudness = 0.5f;
const float breathLoudness = 1.0f, heavyStepLoudness = 1.0f, heartLoudness = 0.7f, stingLoudness = 0.7f, strikeLoudness = 0.8f;

bool Exists(const std::string &path) {
	std::ifstream file(path);
	return file.good();
}

// The share of the way to its target that a value goes in dt seconds, closing the gap to 37% every `seconds`
float Approach(float dt, float seconds) {
	return 1.0f - std::exp(-dt / seconds);
}

}

Soundscape::Soundscape(Audio &audio, const std::string &musicFolder) : audio_(audio) {
	hum_ = audio_.addSound(Synth::Hum(), 1, false);
	breath_ = audio_.addSound(Synth::Breath(), 1, true);
	heartbeat_ = audio_.addSound(Synth::Heartbeat(), 2, false);
	sting_ = audio_.addSound(Synth::Sting(), 1, false);
	strike_ = audio_.addSound(Synth::Strike(), 1, false);
	for (int i = 0; i < 3; ++i) crackles_[i] = audio_.addSound(Synth::Crackle(i), 3, true);
	for (int i = 0; i < 4; ++i) footsteps_[i] = audio_.addSound(Synth::Footstep(i), 2, false);
	for (int i = 0; i < 3; ++i) heavySteps_[i] = audio_.addSound(Synth::HeavyStep(i), 2, true);
	audio_.startLoop(hum_);
	audio_.startLoop(breath_);

	// The music, if it is there: the first of each layer's names with an extension that exists
	const char *names[2] = { "music_calm", "music_tense" };
	const char *extensions[3] = { ".mp3", ".flac", ".wav" };
	for (int layer = 0; layer < 2; ++layer) {
		for (const char *extension : extensions) {
			const std::string path = musicFolder + "/" + names[layer] + extension;
			if (!Exists(path)) continue;
			music_[layer] = audio_.addFile(path);
			if (music_[layer] >= 0) {
				audio_.startLoop(music_[layer]);
				std::cout << "Music: " << path << std::endl;
			} else {
				std::cerr << "Could not play the music file " << path << std::endl;
			}
			break;
		}
	}
	if (!hasMusic()) std::cout << "No music: put music_calm and music_tense (.mp3, .flac or .wav) in " << musicFolder << " to have it" << std::endl;
}

uint32_t Soundscape::random() {
	// xorshift (Marsaglia 2003)
	random_ ^= random_ << 13;
	random_ ^= random_ >> 17;
	random_ ^= random_ << 5;
	return random_;
}

void Soundscape::update(const SoundFrame &f, float dt) {
	auto unit = [this]() { return (float)(random() >> 8) / 16777216.0f; };    // in [0, 1)
	audio_.setListener(f.eye, f.forward);
	const float shown = f.brightness;    // the loops fade with the picture; the heartbeat and the strike do not

	// The tension rises within about a second, and ebbs over about five
	const float target = TensionNow(f);
	tension_ += (target - tension_) * Approach(dt, target > tension_ ? 0.8f : 5.0f);

	const glm::vec2 layers = MusicLayers(tension_);
	for (int layer = 0; layer < 2; ++layer) audio_.setLoop(music_[layer], musicLoudness * layers[layer] * shown, 1.0f);

	// The panels within 4 cells of the eye: their hum, by how brightly each shines and how near it is; and a crackle
	// from the nearest that has just failed or come back
	float hum = 0.0f, nearestChange = 1e9f;
	glm::vec3 crackleAt(0.0f);
	if (f.panels != nullptr && f.gridSize > 0) {
		const int size = f.gridSize;
		const glm::ivec2 eyeCell = glm::ivec2(glm::floor(glm::vec2(f.eye.x, f.eye.z) / cellSize)) - f.gridCorner;
		// The grid moves with the player, a cell at a time: last frame, the panel of cell c was at c + moved. A bigger
		// jump (a teleport, a new maze) leaves nothing to compare with.
		const glm::ivec2 moved = f.gridCorner - lastCorner_;
		const bool compare = lastPanels_.size() == (size_t)size * size && std::abs(moved.x) <= 1 && std::abs(moved.y) <= 1;
		for (int dz = -4; dz <= 4; ++dz) {
			for (int dx = -4; dx <= 4; ++dx) {
				const glm::ivec2 c = eyeCell + glm::ivec2(dx, dz);
				if (c.x < 0 || c.y < 0 || c.x >= size || c.y >= size) continue;
				const float now = f.panels[c.y * size + c.x].r;
				const glm::vec3 panel((f.gridCorner.x + c.x + 0.5f) * cellSize, ceilingHeight, (f.gridCorner.y + c.y + 0.375f) * cellSize);
				const float distance = glm::length(panel - f.eye);
				hum += now / (1.0f + distance * distance / 4.0f);    // a panel 2 m away counts half
				const glm::ivec2 before = c + moved;
				if (!compare || before.x < 0 || before.y < 0 || before.x >= size || before.y >= size) continue;
				if (std::fabs(now - lastPanels_[before.y * size + before.x]) > 0.5f && distance < nearestChange) {
					nearestChange = distance;
					crackleAt = panel;
				}
			}
		}
		lastPanels_.resize((size_t)size * size);
		for (size_t i = 0; i < lastPanels_.size(); ++i) lastPanels_[i] = f.panels[i].r;
		lastCorner_ = f.gridCorner;
	}
	// The hum follows the panels within a few hundredths of a second, so it stutters with a flickering one; during an
	// omen it drops away, as if the place were holding its breath
	const float humTarget = (1.0f - std::exp(-hum)) * (f.omen ? 0.2f : 1.0f);
	humVolume_ += (humTarget - humVolume_) * Approach(dt, 0.03f);
	audio_.setLoop(hum_, humLoudness * humVolume_ * shown, 1.0f);
	crackleQuiet_ -= dt;
	if (nearestChange < 12.0f && crackleQuiet_ <= 0.0f) {
		audio_.play(crackles_[random() % 3], crackleLoudness, 0.85f + 0.3f * unit(), crackleAt);
		crackleQuiet_ = 0.06f;
	}

	// The player's footsteps
	if (f.onFoot && FootstepBetween(lastStepPhase_, f.stepPhase)) {
		audio_.play(footsteps_[random() % 4], f.running ? runningFootstepLoudness : footstepLoudness, 0.9f + 0.2f * unit());
	}
	lastStepPhase_ = f.stepPhase;

	// The Hollow: its breath, faster when it chases, and its steps
	const float breathTarget = f.hollow ? (f.hollowChasing ? 1.0f : 0.6f) : 0.0f;
	breathVolume_ += (breathTarget - breathVolume_) * Approach(dt, 0.4f);
	audio_.setLoop(breath_, breathLoudness * breathVolume_ * shown, f.hollowChasing ? 1.35f : 1.0f, f.hollowHead);
	if (f.hollow && f.hollowFootfalls != lastFootfalls_) {
		audio_.play(heavySteps_[random() % 3], heavyStepLoudness * (f.hollowChasing ? 1.0f : 0.7f), 0.9f + 0.2f * unit(), f.hollowLastFootfall);
	}
	lastFootfalls_ = f.hollowFootfalls;

	// The omen: something walking, where the Hollow will come
	if (f.omen) {
		omenStepIn_ -= dt;
		if (omenStepIn_ <= 0.0f) {
			audio_.play(heavySteps_[random() % 3], heavyStepLoudness, 0.8f + 0.1f * unit(), f.omenAt);
			omenStepIn_ = 0.7f;
		}
	} else {
		omenStepIn_ = 0.0f;
	}

	// The sting, when it first sees the player (at most once in 10 s), and the boom when it strikes
	stingQuiet_ -= dt;
	if (f.hollowChasing && !wasChasing_ && stingQuiet_ <= 0.0f) {
		audio_.play(sting_, stingLoudness, 1.0f);
		stingQuiet_ = 10.0f;
	}
	wasChasing_ = f.hollowChasing;
	if (f.caught && !wasCaught_) audio_.play(strike_, strikeLoudness, 1.0f);
	wasCaught_ = f.caught;

	// The heartbeat, from a tension of 0.35 up, louder and quicker the tenser: from 70 to 140 beats a minute
	if (tension_ > 0.35f) {
		heartIn_ -= dt;
		if (heartIn_ <= 0.0f) {
			const float strength = (tension_ - 0.35f) / 0.65f;
			audio_.play(heartbeat_, heartLoudness * (0.3f + 0.7f * strength), 1.0f);
			heartIn_ = 60.0f / (70.0f + 70.0f * strength);
		}
	} else {
		heartIn_ = 0.0f;
	}
}

float TensionNow(const SoundFrame &f) {
	if (f.caught) return 1.0f;
	if (!f.hollow) return f.omen ? 0.4f : 0.0f;
	const float distance = glm::length(glm::vec2(f.hollowHead.x - f.eye.x, f.hollowHead.z - f.eye.z));
	const float near = glm::clamp(1.0f - (distance - 3.0f) / 25.0f, 0.0f, 1.0f);    // 1 within 3 m, 0 beyond 28 m
	return glm::min(0.3f + 0.35f * near + (f.hollowChasing ? 0.35f : 0.0f), 1.0f);
}

glm::vec2 MusicLayers(float tension) {
	const float angle = 0.5f * pi * glm::clamp(tension, 0.0f, 1.0f);
	return glm::vec2(std::cos(angle), std::sin(angle));
}

bool FootstepBetween(float phaseBefore, float phaseNow) {
	return std::floor((phaseNow - 0.75f * pi) / pi) > std::floor((phaseBefore - 0.75f * pi) / pi);
}
