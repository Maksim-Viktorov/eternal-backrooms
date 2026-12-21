#pragma once

#include <audio/audio.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

// What the game is doing this frame, as far as its sound goes (main.cpp fills it in). Places are in metres from the
// floating origin.
struct SoundFrame {
	// The camera, where the listener is
	glm::vec3 eye = glm::vec3(0.0f), forward = glm::vec3(0.0f, 0.0f, -1.0f);
	// The player's head-bob phase (app/player.h): a footstep sounds at each dip of the eye, while they walk on the floor
	float stepPhase = 0.0f;
	bool onFoot = false, running = false;
	// The light grid (render/light_grid.h) as the lighting pass used it this frame: its texels, each the cell's ceiling
	// panel (R: how brightly it shines now), `gridSize` x `gridSize` of them, and the cell of the first one
	const glm::vec4 *panels = nullptr;
	int gridSize = 0;
	glm::ivec2 gridCorner = glm::ivec2(0);
	// The Hollow, if it is in the maze: where its head is, whether it is after the player, and its footfalls so far
	// (creatures/monster.h)
	bool hollow = false;
	glm::vec3 hollowHead = glm::vec3(0.0f);
	bool hollowChasing = false;
	int hollowFootfalls = 0;
	glm::vec3 hollowLastFootfall = glm::vec3(0.0f);
	// The director (creatures/director.h): the omen, the panels failing where the Hollow will come; whether the Hollow
	// has caught the player; and how bright the picture is, as everything fades with it in the black after a catch
	bool omen = false;
	glm::vec3 omenAt = glm::vec3(0.0f);
	bool caught = false;
	float brightness = 1.0f;
};

// The sound of the maze, worked out from the game every frame:
//   - the hum of the lit panels near the player, which stutters with a flickering panel and drops away during an omen;
//   - a crackle from a panel near the player whenever it fails or comes back, at the panel;
//   - the player's footsteps, one at each dip of the head-bob;
//   - the Hollow's breath, at its head, faster when it chases, and its steps, at each footfall of its animation;
//   - during an omen, heavy steps where the Hollow will come;
//   - a sting when the Hollow first sees the player, and a boom when it strikes;
//   - a heartbeat that quickens with the tension: how near the Hollow is, and whether it is after the player;
//   - music in two layers, calm and tense, cross-faded by the tension, if their files are in the music folder.
class Soundscape {
public:
	// Make the sounds (audio/synth.h) and hold them in `audio`. Music comes from `musicFolder`, if it has
	// music_calm and music_tense (.mp3, .flac or .wav).
	Soundscape(Audio &audio, const std::string &musicFolder);

	// One frame of dt seconds
	void update(const SoundFrame &frame, float dt);

	float tension() const { return tension_; }
	bool hasMusic() const { return music_[0] >= 0 || music_[1] >= 0; }

private:
	uint32_t random();    // for picking a sound's variant and pitch

	Audio &audio_;
	int hum_, breath_, heartbeat_, sting_, strike_;
	int crackles_[3], footsteps_[4], heavySteps_[3];
	int music_[2] = { -1, -1 };    // calm, tense

	uint32_t random_ = 1;
	float tension_ = 0.0f, humVolume_ = 0.0f, breathVolume_ = 0.0f;
	float heartIn_ = 0.0f;                 // seconds until the next heartbeat
	float crackleQuiet_ = 0.0f;            // seconds until another crackle may sound
	float stingQuiet_ = 0.0f;              // seconds until another sting may sound
	float omenStepIn_ = 0.0f;              // seconds until the omen's next step
	float lastStepPhase_ = 0.0f;
	int lastFootfalls_ = 0;
	bool wasChasing_ = false, wasCaught_ = false;
	std::vector<float> lastPanels_;        // each panel's brightness last frame, for crackles
	glm::ivec2 lastCorner_ = glm::ivec2(0);
};

// Parts of the soundscape, for the tests:

// How tense the moment is, from 0 to 1, before it is smoothed: nothing without the Hollow (a little during an omen);
// with it, more the nearer it is, and most when it is after the player or has caught them
float TensionNow(const SoundFrame &frame);

// The music's two layers' volumes, calm and tense, at a tension from 0 to 1: an equal-power cross-fade, the cosine and
// sine of a quarter turn, so that their powers always add up to 1 and the music does not dip halfway through the fade
glm::vec2 MusicLayers(float tension);

// Whether a footstep fell between two head-bob phases: the eye is lowest (sin 2 phase = -1) at 3 pi / 4, then every pi
bool FootstepBetween(float phaseBefore, float phaseNow);
