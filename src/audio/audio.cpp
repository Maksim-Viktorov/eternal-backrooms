#include <audio/audio.h>

#include <miniaudio/miniaudio.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>

namespace {

// How long the mixing thread has spent mixing so far, in nanoseconds (the program has one engine at a time)
std::atomic<uint64_t> mixingNanoseconds(0);

// Keep the mix within [-1, 1], where the device can play it, without the harsh corner of clipping it there: samples
// within 0.8 pass unchanged, and louder ones are bent smoothly (by tanh) towards 1, which they never reach. Sounds that
// happen to peak together, as the strike and a heartbeat can, are squeezed a little instead of cut off.
void SoftClip(float *samples, size_t count) {
	const float knee = 0.8f;
	for (size_t i = 0; i < count; ++i) {
		const float x = std::fabs(samples[i]);
		if (x > knee) samples[i] = std::copysign(knee + (1.0f - knee) * std::tanh((x - knee) / (1.0f - knee)), samples[i]);
	}
}

// The device asks for its next frames, on the mixing thread: the engine mixes them, timed
void MixForDevice(ma_device *device, void *output, const void * /*input*/, ma_uint32 frames) {
	const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	ma_engine_read_pcm_frames((ma_engine *)device->pUserData, output, frames, NULL);
	SoftClip((float *)output, (size_t)frames * device->playback.channels);
	mixingNanoseconds += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
}

}

struct Audio::Engine {
	ma_context context;
	bool contextMade = false;
	ma_engine engine;

	// miniaudio keeps pointers to these, so each is made once on the heap and never moves
	struct Voice {
		ma_audio_buffer buffer;    // reads the sound's samples in place, without copying them
		bool hasBuffer = false;
		ma_sound sound;
	};
	struct Sound {
		std::vector<float> samples;
		std::vector<std::unique_ptr<Voice>> voices;
		bool placed = false;
		size_t next = 0;    // the voice to try first
	};
	std::vector<std::unique_ptr<Sound>> sounds;

	// The WAV file of Output::Offline, and the part of a frame carried over from one call to the next
	ma_encoder file;
	bool fileOpen = false, fileFailed = false;
	double framesOwed = 0.0;
	std::vector<float> frames;

	std::chrono::steady_clock::time_point loadSince;
	uint64_t loadFrom = 0;
};

Audio::Audio(Output output) : engine_(new Engine) {
	ma_engine_config config = ma_engine_config_init();
	config.channels = 2;
	config.sampleRate = sampleRate;
	// A volume that changes glides there over 10 ms instead of jumping, as a jump clicks
	config.defaultVolumeSmoothTimeInPCMFrames = sampleRate / 100;
	if (output == Output::Offline) {
		config.noDevice = MA_TRUE;
	} else {
		config.dataCallback = MixForDevice;
		if (output == Output::Null) {
			const ma_backend nullBackend[] = { ma_backend_null };
			if (ma_context_init(nullBackend, 1, NULL, &engine_->context) != MA_SUCCESS) {
				std::cerr << "No sound: could not make a null sound device" << std::endl;
				return;
			}
			engine_->contextMade = true;
			config.pContext = &engine_->context;
		}
	}
	if (ma_engine_init(&config, &engine_->engine) != MA_SUCCESS) {
		std::cerr << "No sound: could not start the sound engine (is there a sound device?)" << std::endl;
		return;
	}
	ok_ = true;
	engine_->loadSince = std::chrono::steady_clock::now();
	engine_->loadFrom = mixingNanoseconds;
}

Audio::~Audio() {
	if (ok_) {
		// The mixing thread stops first, so that it is not mixing a sound while the sound goes
		ma_engine_stop(&engine_->engine);
		for (std::unique_ptr<Engine::Sound> &sound : engine_->sounds) {
			for (std::unique_ptr<Engine::Voice> &voice : sound->voices) {
				ma_sound_uninit(&voice->sound);
				if (voice->hasBuffer) ma_audio_buffer_uninit(&voice->buffer);
			}
		}
		ma_engine_uninit(&engine_->engine);
		if (engine_->fileOpen) ma_encoder_uninit(&engine_->file);
	}
	if (engine_->contextMade) ma_context_uninit(&engine_->context);
}

int Audio::addSound(const std::vector<float> &samples, int voices, bool placed) {
	if (!ok_ || samples.empty()) return -1;
	std::unique_ptr<Engine::Sound> sound(new Engine::Sound);
	sound->samples = samples;
	sound->placed = placed;
	for (int v = 0; v < voices; ++v) {
		std::unique_ptr<Engine::Voice> voice(new Engine::Voice);
		ma_audio_buffer_config config = ma_audio_buffer_config_init(ma_format_f32, 1, sound->samples.size(), sound->samples.data(), NULL);
		config.sampleRate = sampleRate;
		if (ma_audio_buffer_init(&config, &voice->buffer) != MA_SUCCESS) break;
		voice->hasBuffer = true;
		if (ma_sound_init_from_data_source(&engine_->engine, &voice->buffer, placed ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION, NULL, &voice->sound) != MA_SUCCESS) {
			ma_audio_buffer_uninit(&voice->buffer);
			break;
		}
		if (placed) {
			// 1 / distance beyond 1.5 m (the inverse model), down to 1/40 at 60 m; no Doppler shift, as nothing in the
			// maze moves fast enough to bend a sound's pitch
			ma_sound_set_attenuation_model(&voice->sound, ma_attenuation_model_inverse);
			ma_sound_set_min_distance(&voice->sound, 1.5f);
			ma_sound_set_max_distance(&voice->sound, 60.0f);
			ma_sound_set_doppler_factor(&voice->sound, 0.0f);
		}
		sound->voices.push_back(std::move(voice));
	}
	if (sound->voices.empty()) return -1;
	engine_->sounds.push_back(std::move(sound));
	return (int)engine_->sounds.size() - 1;
}

int Audio::addFile(const std::string &path) {
	if (!ok_) return -1;
	std::unique_ptr<Engine::Sound> sound(new Engine::Sound);
	std::unique_ptr<Engine::Voice> voice(new Engine::Voice);
	if (ma_sound_init_from_file(&engine_->engine, path.c_str(), MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION, NULL, NULL, &voice->sound) != MA_SUCCESS) return -1;
	sound->voices.push_back(std::move(voice));
	engine_->sounds.push_back(std::move(sound));
	return (int)engine_->sounds.size() - 1;
}

void Audio::play(int number, float volume, float pitch, glm::vec3 position) {
	if (!ok_ || number < 0 || number >= (int)engine_->sounds.size()) return;
	Engine::Sound &sound = *engine_->sounds[number];
	const size_t count = sound.voices.size();
	size_t chosen = sound.next;
	for (size_t k = 0; k < count; ++k) {
		const size_t v = (sound.next + k) % count;
		if (!ma_sound_is_playing(&sound.voices[v]->sound)) {
			chosen = v;
			break;
		}
	}
	sound.next = (chosen + 1) % count;
	ma_sound *voice = &sound.voices[chosen]->sound;
	ma_sound_stop(voice);
	ma_sound_seek_to_pcm_frame(voice, 0);    // the mixing thread goes back to the start before it next mixes the voice
	ma_sound_set_volume(voice, volume);
	ma_sound_set_pitch(voice, pitch);
	if (sound.placed) ma_sound_set_position(voice, position.x, position.y, position.z);
	ma_sound_start(voice);
}

void Audio::startLoop(int number) {
	if (!ok_ || number < 0 || number >= (int)engine_->sounds.size()) return;
	ma_sound *voice = &engine_->sounds[number]->voices[0]->sound;
	ma_sound_set_looping(voice, MA_TRUE);
	ma_sound_set_volume(voice, 0.0f);
	ma_sound_start(voice);
}

void Audio::setLoop(int number, float volume, float pitch, glm::vec3 position) {
	if (!ok_ || number < 0 || number >= (int)engine_->sounds.size()) return;
	Engine::Sound &sound = *engine_->sounds[number];
	ma_sound *voice = &sound.voices[0]->sound;
	ma_sound_set_volume(voice, volume);
	ma_sound_set_pitch(voice, pitch);
	if (sound.placed) ma_sound_set_position(voice, position.x, position.y, position.z);
}

void Audio::setListener(glm::vec3 position, glm::vec3 forward) {
	if (!ok_) return;
	ma_engine_listener_set_position(&engine_->engine, 0, position.x, position.y, position.z);
	ma_engine_listener_set_direction(&engine_->engine, 0, forward.x, forward.y, forward.z);
}

void Audio::setMasterVolume(float volume) {
	if (ok_) ma_engine_set_volume(&engine_->engine, volume);
}

void Audio::mix(float *out, int frames) {
	if (ok_) {
		ma_engine_read_pcm_frames(&engine_->engine, out, (ma_uint64)frames, NULL);
		SoftClip(out, (size_t)2 * frames);
	} else {
		for (int i = 0; i < 2 * frames; ++i) out[i] = 0.0f;
	}
}

bool Audio::mixToFile(const std::string &path, float seconds) {
	if (!ok_ || engine_->fileFailed) return false;
	if (!engine_->fileOpen) {
		ma_encoder_config config = ma_encoder_config_init(ma_encoding_format_wav, ma_format_f32, 2, sampleRate);
		if (ma_encoder_init_file(path.c_str(), &config, &engine_->file) != MA_SUCCESS) {
			std::cerr << "Could not write the sound file " << path << std::endl;
			engine_->fileFailed = true;
			return false;
		}
		engine_->fileOpen = true;
	}
	// Whole frames only: a part of one waits for the next call
	engine_->framesOwed += (double)seconds * sampleRate;
	const int frames = (int)std::floor(engine_->framesOwed);
	engine_->framesOwed -= frames;
	engine_->frames.resize((size_t)2 * frames);
	mix(engine_->frames.data(), frames);
	return ma_encoder_write_pcm_frames(&engine_->file, engine_->frames.data(), (ma_uint64)frames, NULL) == MA_SUCCESS;
}

float Audio::load() {
	if (!ok_) return 0.0f;
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	const uint64_t busy = mixingNanoseconds;
	const double seconds = std::chrono::duration<double>(now - engine_->loadSince).count();
	const float share = seconds > 0.0 ? (float)((double)(busy - engine_->loadFrom) * 1e-9 / seconds) : 0.0f;
	engine_->loadSince = now;
	engine_->loadFrom = busy;
	return share;
}
