// Tests for the sound (src/audio/), without a sound device: the sounds made in code stay within range and are not
// silent, the ones that play once start and end at zero and the loops join without a click; the engine places a sound
// to the left or right, quieter with distance, and limits a loud mix; the music's cross-fade keeps its power; a footstep
// falls once a step; and the whole soundscape, mixed offline through a scripted encounter, stays within range.
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <audio/audio.h>
#include <audio/soundscape.h>
#include <audio/synth.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

static int failures = 0;

// Not assert(), because the Release build turns assert() off
#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			std::cerr << __FILE__ << ":" << __LINE__ << ": failed: " #condition << std::endl; \
			++failures; \
		} \
	} while (0)

const float pi = 3.14159265f;

// Every sound: finite, its peak within (0.3, 1], not silent. A sound that plays once starts and ends at zero, as a jump
// from or to silence clicks; a loop's last sample leads into its first by a step no bigger than the steps within it.
static void TestSounds() {
	struct Named {
		std::string name;
		Synth::Samples samples;
		bool loop;
	};
	std::vector<Named> sounds = {
		{ "hum", Synth::Hum(), true },
		{ "breath", Synth::Breath(), true },
		{ "heartbeat", Synth::Heartbeat(), false },
		{ "sting", Synth::Sting(), false },
		{ "strike", Synth::Strike(), false },
	};
	for (int i = 0; i < 3; ++i) sounds.push_back({ "crackle " + std::to_string(i), Synth::Crackle(i), false });
	for (int i = 0; i < 4; ++i) sounds.push_back({ "footstep " + std::to_string(i), Synth::Footstep(i), false });
	for (int i = 0; i < 3; ++i) sounds.push_back({ "heavy step " + std::to_string(i), Synth::HeavyStep(i), false });

	std::cout << std::fixed << std::setprecision(3);
	for (const Named &s : sounds) {
		const Synth::Samples &x = s.samples;
		bool finite = true;
		float largestStep = 0.0f;
		for (size_t i = 0; i < x.size(); ++i) {
			finite = finite && std::isfinite(x[i]);
			if (i + 1 < x.size()) largestStep = std::max(largestStep, std::fabs(x[i + 1] - x[i]));
		}
		const float peak = Synth::Peak(x), rms = Synth::Rms(x);
		const float join = s.loop ? std::fabs(x.front() - x.back()) : std::max(std::fabs(x.front()), std::fabs(x.back()));
		CHECK(finite);
		CHECK(peak > 0.3f && peak <= 1.0f);
		CHECK(rms > 0.02f);
		if (s.loop) CHECK(join <= largestStep);
		else CHECK(join < 1e-3f);
		std::cout << "Sound " << s.name << ": " << (float)x.size() / Synth::sampleRate << " s, peak " << peak << ", loudness (RMS) "
		          << rms << (s.loop ? ", step across the loop's join " : ", first and last samples within ") << join
		          << (s.loop ? " against the largest step within " + std::to_string(largestStep) : std::string()) << std::endl;
	}
}

// The engine, without a device: a sound placed to the listener's left is louder in the left channel, and quieter 6 m
// away than 1.5 m away (as 1 / distance: a quarter); ten loud sounds at once stay within [-1, 1], bent by the limiter
static void TestEngine() {
	Audio audio(Audio::Output::Offline);
	CHECK(audio.ok());
	Synth::Samples tone(Synth::sampleRate);    // 1 s at 440 Hz
	for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.5f * std::sin(2.0f * pi * 440.0f * i / Synth::sampleRate);
	const int placed = audio.addSound(tone, 1, true), loud = audio.addSound(tone, 10, false);
	audio.setListener(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));    // looking along -z, so -x is to the left
	std::vector<float> mixed((size_t)2 * Audio::sampleRate / 2);
	// The loudness of each channel over the second half of half a second, after the gains have settled
	auto level = [&](glm::vec3 at) {
		audio.play(placed, 1.0f, 1.0f, at);
		audio.mix(mixed.data(), Audio::sampleRate / 2);
		glm::dvec2 sum(0.0);
		for (size_t i = mixed.size() / 2; i < mixed.size(); i += 2) sum += glm::dvec2(mixed[i] * mixed[i], mixed[i + 1] * mixed[i + 1]);
		return glm::vec2(glm::sqrt(sum / (mixed.size() / 4.0)));
	};
	const glm::vec2 nearLeft = level(glm::vec3(-1.5f, 0.0f, 0.0f)), farLeft = level(glm::vec3(-6.0f, 0.0f, 0.0f));
	const glm::vec2 nearRight = level(glm::vec3(1.5f, 0.0f, 0.0f));
	CHECK(nearLeft.x > 2.0f * nearLeft.y);
	CHECK(nearRight.y > 2.0f * nearRight.x);
	const float fall = (farLeft.x + farLeft.y) / (nearLeft.x + nearLeft.y);
	CHECK(fall > 0.2f && fall < 0.3f);
	for (int v = 0; v < 10; ++v) audio.play(loud, 1.0f, 1.0f);
	audio.mix(mixed.data(), Audio::sampleRate / 2);
	float peak = 0.0f;
	for (float x : mixed) peak = std::max(peak, std::fabs(x));
	CHECK(peak <= 1.0f && peak > 0.9f);
	std::cout << "Engine: 1.5 m to the left, left " << nearLeft.x << " and right " << nearLeft.y << "; to the right, left "
	          << nearRight.x << " and right " << nearRight.y << "; at 6 m " << fall << " as loud; ten at once peak at " << peak << std::endl;
}

// The cross-fade: all calm at tension 0 and all tense at 1, the calm only falling and the tense only rising on the way,
// and their powers adding up to 1 throughout
static void TestCrossFade() {
	float worst = 0.0f;
	bool monotonic = true;
	glm::vec2 last = MusicLayers(0.0f);
	for (int i = 0; i <= 100; ++i) {
		const glm::vec2 g = MusicLayers(i / 100.0f);
		worst = std::max(worst, std::fabs(g.x * g.x + g.y * g.y - 1.0f));
		monotonic = monotonic && g.x <= last.x && g.y >= last.y;
		last = g;
	}
	CHECK(glm::length(MusicLayers(0.0f) - glm::vec2(1.0f, 0.0f)) < 1e-6f);
	CHECK(glm::length(MusicLayers(1.0f) - glm::vec2(0.0f, 1.0f)) < 1e-6f);
	CHECK(monotonic);
	CHECK(worst < 1e-5f);
	std::cout << "Cross-fade: the layers' powers add up to 1 within " << std::scientific << worst << std::fixed << std::endl;
}

// Footsteps: walking a hundred steps' worth of head-bob in frames of 1/60 s gives a hundred footsteps, also at a run
static void TestFootsteps() {
	for (float speed : { 1.4f, 3.5f }) {
		const float stepLength = speed > 2.0f ? 1.25f : 0.75f;    // as in app/player.cpp
		const float perFrame = pi * speed / 60.0f / stepLength;
		float phase = 0.0f;
		int steps = 0;
		for (int i = 0; i < (int)std::ceil(100.0f * pi / perFrame); ++i) {
			const float before = phase;
			phase += perFrame;
			if (FootstepBetween(before, phase)) ++steps;
		}
		CHECK(steps == 100);
		std::cout << "Footsteps at " << speed << " m/s: " << steps << " in 100 steps' worth of head-bob" << std::endl;
	}
}

// The whole soundscape, mixed offline in frames of 1/60 s through 30 s of a scripted encounter: the player walks past
// a flickering panel; an omen from 5 s; the Hollow from 9 s, coming nearer, after the player from 15 s; caught at 25 s,
// and the picture black. The mix never leaves [-1, 1], the limiter bends hardly any of it (beyond 0.8), and it is never
// silent for a whole second.
static void TestMix() {
	Audio audio(Audio::Output::Offline);
	CHECK(audio.ok());
	Soundscape soundscape(audio, "/nonexistent");    // no music: the music files are the user's own
	const int size = 64;
	std::vector<glm::vec4> panels((size_t)size * size, glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
	SoundFrame f;
	f.panels = panels.data();
	f.gridSize = size;
	f.gridCorner = glm::ivec2(-size / 2);
	f.eye = glm::vec3(1.25f, 1.6f, 1.25f);
	f.onFoot = true;

	const int framesPerStep = Audio::sampleRate / 60;
	std::vector<float> mixed((size_t)2 * framesPerStep);
	float peak = 0.0f, quietestSecond = 1e9f, highestTension = 0.0f;
	double sum = 0.0, secondSum = 0.0;
	size_t count = 0, bent = 0;
	bool finite = true;
	for (int i = 0; i < 30 * 60; ++i) {
		const float t = i / 60.0f;
		f.eye.x = 1.25f + 1.4f * t;
		f.stepPhase = pi * 1.4f * t / 0.75f;
		// The panel two cells along from the start blinks 14 times a second
		panels[(size_t)(size / 2) * size + size / 2 + 2].r = (int)(t * 14.0f) % 2 == 0 ? 1.0f : 0.0f;
		f.omen = t >= 5.0f && t < 9.0f;
		f.omenAt = glm::vec3(30.0f, 0.0f, 6.25f);
		f.hollow = t >= 9.0f && t < 25.0f;
		f.hollowHead = glm::vec3(f.eye.x + 20.0f - (t - 9.0f), 1.9f, 1.25f);
		f.hollowChasing = t >= 15.0f;
		f.hollowFootfalls = (int)(t * 2.0f);
		f.hollowLastFootfall = glm::vec3(f.hollowHead.x, 0.05f, 1.25f);
		f.caught = t >= 25.0f;
		f.brightness = f.caught ? 0.0f : 1.0f;
		soundscape.update(f, 1.0f / 60.0f);
		highestTension = std::max(highestTension, soundscape.tension());
		audio.mix(mixed.data(), framesPerStep);
		for (float s : mixed) {
			finite = finite && std::isfinite(s);
			peak = std::max(peak, std::fabs(s));
			if (std::fabs(s) > 0.8f) ++bent;
			sum += (double)s * s;
			secondSum += (double)s * s;
		}
		count += mixed.size();
		if ((i + 1) % 60 == 0) {
			quietestSecond = std::min(quietestSecond, (float)std::sqrt(secondSum / (2.0 * Audio::sampleRate)));
			secondSum = 0.0;
		}
	}
	const float rms = (float)std::sqrt(sum / count);
	CHECK(finite);
	CHECK(peak <= 1.0f);
	CHECK(bent < count / 1000);
	CHECK(rms > 0.02f);
	CHECK(quietestSecond > 0.002f);
	CHECK(highestTension > 0.95f);
	std::cout << "Mix of 30 s: peak " << peak << ", " << bent << " of " << count << " samples bent by the limiter, loudness (RMS) "
	          << rms << ", the quietest second " << quietestSecond << ", the tension up to " << highestTension << std::endl;
}

int main() {
	TestSounds();
	TestEngine();
	TestCrossFade();
	TestFootsteps();
	TestMix();
	if (failures > 0) {
		std::cerr << failures << " check(s) failed" << std::endl;
		return 1;
	}
	std::cout << "All audio tests passed" << std::endl;
	return 0;
}
