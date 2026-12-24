#include <app/flythrough.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <utility>

bool Flythrough::load(const std::string &path, std::string &error) {
	std::ifstream file(path);
	if (!file) {
		error = "Could not read the flythrough's script, " + path;
		return false;
	}
	keys_.clear();
	actions_.clear();
	captions_.clear();
	length_ = 0.0f;

	std::vector<std::pair<float, std::string>> captions;    // when each caption line comes, and its text ("" to hide)
	const std::string keyNames[] = { "0", "1", "2", "3", "4", "5", "6", "9", "F", "P" };
	bool ended = false;
	float last = 0.0f;    // the time of the line before
	int number = 0;       // of the line read last
	std::string line;
	auto fail = [&](const std::string &what) {
		error = path + ":" + std::to_string(number) + ": " + what;
		return false;
	};
	while (std::getline(file, line)) {
		++number;
		if (!line.empty() && line.back() == '\r') line.pop_back();    // a file saved on Windows
		std::istringstream words(line);
		std::string first;
		if (!(words >> first) || first[0] == '#') continue;
		words.seekg(0);
		float time;
		std::string word;
		if (!(words >> time >> word)) return fail("a line starts with its time in seconds, then what happens");
		if (time < last) return fail("the lines must go in time order");
		if (ended) return fail("nothing can happen after the end");
		last = time;

		if (word == "camera") {
			Key key;
			std::string lookWord;
			key.time = time;
			if (!(words >> key.eye.x >> key.eye.y >> key.eye.z >> lookWord >> key.look.x >> key.look.y >> key.look.z) || lookWord != "look")
				return fail("a key is: time camera x y z look x y z");
			if (!keys_.empty() && time <= keys_.back().time) return fail("two keys at the same time");
			keys_.push_back(key);
		} else if (word == "caption") {
			std::string text;
			std::getline(words, text);
			text.erase(0, text.find_first_not_of(' '));
			text.erase(text.find_last_not_of(' ') + 1);
			for (size_t at = text.find(" | "); at != std::string::npos; at = text.find(" | ", at)) text.replace(at, 3, "\n");
			captions.push_back(std::make_pair(time, text));
		} else if (word == "key") {
			Action action{ Action::PressKey, time, "", glm::vec2(0.0f), 0.0f };
			if (!(words >> action.name) || std::find(std::begin(keyNames), std::end(keyNames), action.name) == std::end(keyNames))
				return fail("a key press is: time key k, where k is 0, 1, 2, 3, 4, 5, 6, 9, F or P");
			actions_.push_back(action);
		} else if (word == "view") {
			Action action{ Action::ShowView, time, "", glm::vec2(0.0f), 0.0f };
			if (!(words >> action.name)) return fail("a view is: time view name");
			actions_.push_back(action);
		} else if (word == "hollow") {
			Action action{ Action::SendHollow, time, "", glm::vec2(0.0f), 0.0f };
			if (!(words >> action.at.x >> action.at.y >> action.yaw)) return fail("the Hollow's entrance is: time hollow x z yaw");
			action.yaw = glm::radians(action.yaw);
			actions_.push_back(action);
		} else if (word == "end") {
			actions_.push_back(Action{ Action::End, time, "", glm::vec2(0.0f), 0.0f });
			length_ = time;
			ended = true;
		} else {
			return fail("not a line of a flythrough: " + word);
		}
	}
	if (keys_.size() < 2) return fail("a flight needs at least two camera keys");
	if (!ended) return fail("a flight needs its end");

	// Each caption lasts until the next caption line
	for (size_t i = 0; i < captions.size(); ++i) {
		const float to = i + 1 < captions.size() ? captions[i + 1].first : length_;
		if (!captions[i].second.empty() && to > captions[i].first) captions_.push_back(Caption{ captions[i].first, to, captions[i].second });
	}
	return true;
}

glm::vec3 Flythrough::along(float time, bool look) const {
	if (keys_.empty()) return glm::vec3(0.0f);
	auto at = [&](size_t k) { return look ? keys_[k].look : keys_[k].eye; };
	const size_t last = keys_.size() - 1;
	if (time <= keys_.front().time) return at(0);
	if (time >= keys_[last].time) return at(last);

	// The velocity at each key, in metres a second: Catmull-Rom's, per second; none at the ends and at stops
	auto velocity = [&](size_t k) {
		if (k == 0 || k == last || at(k) == at(k - 1) || at(k) == at(k + 1)) return glm::vec3(0.0f);
		return (at(k + 1) - at(k - 1)) / (keys_[k + 1].time - keys_[k - 1].time);
	};

	// The keys either side of the time, and the Hermite cubic between them, its velocities scaled from seconds to the
	// cubic's own parameter, which runs from 0 to 1 over the span
	const size_t i = std::upper_bound(keys_.begin(), keys_.end(), time, [](float t, const Key &key) { return t < key.time; }) - keys_.begin() - 1;
	const float span = keys_[i + 1].time - keys_[i].time, u = (time - keys_[i].time) / span, u2 = u * u, u3 = u2 * u;
	return (2.0f * u3 - 3.0f * u2 + 1.0f) * at(i) + (u3 - 2.0f * u2 + u) * span * velocity(i)
		+ (3.0f * u2 - 2.0f * u3) * at(i + 1) + (u3 - u2) * span * velocity(i + 1);
}

std::string Flythrough::caption(float time, float &opacity) const {
	for (const Caption &c : captions_) {
		if (time >= c.from && time < c.to) {
			opacity = glm::clamp(std::min(time - c.from, c.to - time) / 0.3f, 0.0f, 1.0f);
			return c.text;
		}
	}
	opacity = 0.0f;
	return "";
}
