#pragma once

#include <vector>

// Sounds made in code, each an array of samples: mono, 48,000 a second, within -1 and 1. They are made once, at the
// start, and the sound engine (audio/audio.h) plays them as often as it needs. None of them is a recording.
//
// They are built from a few simple parts: sine waves and saw waves, white noise, filters that keep the low or the middle
// frequencies of a sound, and envelopes that shape how loud a sound is over time.
namespace Synth {

const int sampleRate = 48000;
typedef std::vector<float> Samples;

// The hum of the ceiling panels: their ballasts buzz at 100 Hz (twice the mains' 50 Hz) with a row of harmonics, over a
// faint hiss. It lasts exactly one second, and every part of it fits a whole number of cycles into that second, so it
// loops without a click.
Samples Hum();

// A failing panel's crackle: the arc in a dying tube, a burst of clicks and buzz, about a quarter of a second.
// Each variant is different.
Samples Crackle(int variant);

// A footstep on damp carpet: a soft thud, then the squelch of the water in it
Samples Footstep(int variant);

// A heartbeat: lub-dub, two low thumps, with the overtones that let small speakers play them
Samples Heartbeat();

// The Hollow's breath, in and then out with a rattle, 3 s. It starts and ends in silence, so it loops without a click.
Samples Breath();

// The Hollow's footfall: a heavy thud and the scrape of its foot
Samples HeavyStep(int variant);

// The sting when the Hollow sees the player: a dissonant chord that swells and dies away
Samples Sting();

// The blow when it strikes: a crack and a deep boom
Samples Strike();

// The largest size of a sample, and the root mean square (the loudness), for the tests
float Peak(const Samples &samples);
float Rms(const Samples &samples);

}
