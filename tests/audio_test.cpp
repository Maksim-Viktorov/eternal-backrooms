// Tests for the sound (src/audio/), without a sound device: the sounds made in code stay within range and are not
// silent, the ones that play once start and end at zero and the loops join without a click; and the engine places a
// sound to the left or right, quieter with distance, and limits a loud mix.
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <audio/audio.h>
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

int main() {
	TestSounds();
	TestEngine();
	if (failures > 0) {
		std::cerr << failures << " check(s) failed" << std::endl;
		return 1;
	}
	std::cout << "All audio tests passed" << std::endl;
	return 0;
}
