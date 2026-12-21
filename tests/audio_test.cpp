// Tests for the sound (src/audio/), without a sound device: the sounds made in code stay within range and are not
// silent, the ones that play once start and end at zero, and the loops join without a click.
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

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

int main() {
	TestSounds();
	if (failures > 0) {
		std::cerr << failures << " check(s) failed" << std::endl;
		return 1;
	}
	std::cout << "All audio tests passed" << std::endl;
	return 0;
}
