#pragma once

namespace XGram::Transfer {

enum class Mode {
	Blocked,
	Copy,
	Forward,
};

inline Mode Pick(bool allowed, bool channel, bool matched) {
	return !allowed ? Mode::Blocked
		: (channel && matched) ? Mode::Forward : Mode::Copy;
}

}
