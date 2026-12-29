#pragma once

namespace XGram::Transfer {

enum class Mode {
	Blocked,
	Copy,
	Forward,
};

class Submission final {
public:
	[[nodiscard]] bool submitted() const { return _submitted; }

	[[nodiscard]] bool confirm(bool ready) {
		if (_submitted || !ready) {
			return false;
		}
		_submitted = true;
		return true;
	}

private:
	bool _submitted = false;
};

inline Mode Pick(bool allowed, bool channel, bool matched) {
	return !allowed ? Mode::Blocked
		: (channel && matched) ? Mode::Forward : Mode::Copy;
}

}
