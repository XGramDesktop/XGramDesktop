#pragma once

#include <algorithm>
#include <vector>

namespace XGram::Music {

enum class Edit {
	Next,
	Append,
	Up,
	Down,
	Remove,
	ClearNext,
};

template <typename Id>
bool Modify(std::vector<Id> &songs, Id current, Id track, Edit action) {
	auto at = std::find(songs.begin(), songs.end(), current);
	if (at == songs.end()) {
		return false;
	}
	if (action == Edit::ClearNext) {
		songs.erase(at + 1, songs.end());
		return true;
	}
	if (track == current) {
		return false;
	}
	const auto i = std::find(songs.begin(), songs.end(), track);
	if (action == Edit::Next || action == Edit::Append) {
		if (i != songs.end()) {
			songs.erase(i);
		}
		at = std::find(songs.begin(), songs.end(), current);
		songs.insert(action == Edit::Next ? (at + 1) : songs.end(), track);
		return true;
	}
	if (i == songs.end()) {
		return false;
	} else if (action == Edit::Remove) {
		songs.erase(i);
	} else if (action == Edit::Up && i != songs.begin()) {
		std::iter_swap(i, i - 1);
	} else if (action == Edit::Down && i + 1 != songs.end()) {
		std::iter_swap(i, i + 1);
	} else {
		return false;
	}
	return true;
}

template <typename Id>
bool MoveUpcoming(std::vector<Id> &songs, Id current, int from, int to) {
	const auto i = std::find(songs.begin(), songs.end(), current);
	const auto size = int(songs.size());
	const auto at = int(i - songs.begin());
	if (from <= at || to <= at || from >= size || to >= size || from == to) {
		return false;
	}
	if (from < to) {
		std::rotate(songs.begin() + from, songs.begin() + from + 1, songs.begin() + to + 1);
	} else {
		std::rotate(songs.begin() + to, songs.begin() + from, songs.begin() + from + 1);
	}
	return true;
}

inline int Neighbor(int index, int delta, int size, bool repeatAll) {
	if (index < 0 || index >= size || (delta != 1 && delta != -1)) {
		return -1;
	}
	const auto result = index + delta;
	if (repeatAll) {
		return (result + size) % size;
	}
	return (result < 0 || result >= size) ? -1 : result;
}

}
