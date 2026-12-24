#pragma once

#include <glm/glm.hpp>

#include <string>
#include <vector>

// The flythrough (--demo): a script that flies the camera through the showcase level (world/showcase.h), changes the
// settings on the way and says in a caption what is on the screen. It is read from a text file
// (assets/demo/flythrough.txt), whose lines, besides comments (#) and empty lines, each start with a time in seconds
// from the start, in time order, then say what happens then:
//   camera x y z look x y z   a key of the camera's flight: where the eye is, and a point it looks at, in metres from
//                             the level's corner (x east, y up from the floor, z south)
//   caption text              the caption at the bottom from then until the next one, its lines split at " | ";
//                             "caption" alone takes it away
//   key k                     press a key, as the player would: 0, 1, 2, 3, 4, 5, 6, 9, F or P
//   view name                 show a debug view, named as --view names them
//   hollow x z yaw            the Hollow appears, standing at (x, z) metres, facing yaw degrees from +z towards +x
//   end                       the flight is over
//
// Between the keys, the eye follows a spline through them in time, and so does the point it looks at: from each key to
// the next, a Hermite cubic that leaves each key at the velocity of a Catmull-Rom spline (the lecture on animation),
// the difference between the keys before and after it, but divided by the time between those two keys. So the camera
// passes through every key, and its speed changes smoothly through each one, however the keys are spaced in time. A key
// at the same place as the one before or after it is a stop, where the camera comes to rest, easing in and out; so is
// the first key, and the last.
class Flythrough {
public:
	struct Key {
		float time;              // seconds from the start
		glm::vec3 eye, look;     // metres from the level's corner
	};
	struct Action {
		enum Kind { PressKey, ShowView, SendHollow, End };
		Kind kind;
		float time;
		std::string name;        // of the key, or of the view
		glm::vec2 at;            // where the Hollow stands, in metres from the level's corner
		float yaw;               // which way it faces, in radians
	};

	// Read the script; false, with what is wrong in `error`, if it cannot be read or is not a script as above
	bool load(const std::string &path, std::string &error);

	float length() const { return length_; }    // seconds, to the end
	const std::vector<Key> &keys() const { return keys_; }
	const std::vector<Action> &actions() const { return actions_; }    // in time order

	// Where the eye is at a time, and the point it looks at, in metres from the level's corner
	glm::vec3 eye(float time) const { return along(time, false); }
	glm::vec3 look(float time) const { return along(time, true); }

	// The caption at a time ("" if none), and how opaque it is: it fades in and out over its first and last 0.3 s
	std::string caption(float time, float &opacity) const;

private:
	struct Caption {
		float from, to;    // seconds
		std::string text;
	};
	glm::vec3 along(float time, bool look) const;

	std::vector<Key> keys_;
	std::vector<Action> actions_;
	std::vector<Caption> captions_;
	float length_ = 0.0f;
};
