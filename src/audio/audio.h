#pragma once

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

// The sound engine: miniaudio (Reid), which mixes every sound that is playing on a thread of its own and sends the mix
// to the speakers. The listener is the camera, so a sound placed in the maze is heard from its direction, and fades
// with distance: as 1 / distance beyond 1.5 m, as sound spreads out in the open (walls do not muffle it).
//
// A sound plays on voices: each voice plays one copy of it, so a sound with four voices can be heard four times at
// once, as footsteps overlap. Sounds made in code (audio/synth.h) are held in memory; music is streamed from a file.
// The mix goes through a soft limiter, so that it never leaves [-1, 1] however many sounds peak together.
class Audio {
public:
	// Where the mix goes: to the speakers; to a null device, which takes the mix in real time as the speakers would but
	// plays nothing (for the flight test, which times the mixing thread); or nowhere until mix() or mixToFile() asks for
	// it, in step with a hidden window's frames
	enum class Output { Speakers, Null, Offline };
	static const int sampleRate = 48000;    // frames a second, each of two samples (left and right)

	explicit Audio(Output output);
	~Audio();
	Audio(const Audio &) = delete;
	Audio &operator=(const Audio &) = delete;

	// False if the engine could not start (no sound device): then nothing is heard, and everything else still works
	bool ok() const { return ok_; }

	// Hold a sound made in code (mono, at sampleRate), with `voices` voices. A `placed` sound is heard from a place in
	// the maze; any other inside the listener's head. Returns the sound's number, or -1 if the engine is not ok.
	int addSound(const std::vector<float> &samples, int voices, bool placed);
	// Stream a sound from a file (MP3, FLAC or WAV), heard inside the listener's head; -1 if it cannot be read
	int addFile(const std::string &path);

	// Play a sound once, on its next free voice (or on its oldest, if all are busy), at `volume` (1 as made) and `pitch`
	// (1 as made, 2 an octave higher and twice as fast), from `position` (metres from the floating origin) if it is placed
	void play(int sound, float volume, float pitch, glm::vec3 position = glm::vec3(0.0f));

	// A loop: the sound's first voice, playing round and round from now on, at a volume, pitch and position that can
	// change every frame
	void startLoop(int sound);
	void setLoop(int sound, float volume, float pitch, glm::vec3 position = glm::vec3(0.0f));

	// The listener: the camera's eye and the way it looks
	void setListener(glm::vec3 position, glm::vec3 forward);
	// The volume of everything: 0 is silence (mute), 1 as mixed
	void setMasterVolume(float volume);

	// Output::Offline only: mix the next `frames` frames into `out`, 2 floats a frame (left, right)
	void mix(float *out, int frames);
	// Output::Offline only: mix the sound of the next `seconds` of the game, and add it to the WAV file `path`, which
	// the first call creates. Returns false if the file cannot be written.
	bool mixToFile(const std::string &path, float seconds);

	// How busy the mixing thread has been since the last call: the share of real time it spent mixing (0 for Offline)
	float load();

private:
	struct Engine;
	std::unique_ptr<Engine> engine_;
	bool ok_ = false;
};
