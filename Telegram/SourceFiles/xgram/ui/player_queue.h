#pragma once

#include "data/data_audio_msg_id.h"

class DocumentData;
class HistoryItem;

namespace Main {
class Session;
} // namespace Main

namespace XGram::PlayerQueue {

struct Track {
	DocumentData *document = nullptr;
	FullMsgId id;

	friend inline bool operator==(const Track &, const Track &) = default;
};

[[nodiscard]] std::optional<Track> FromItem(HistoryItem *item);

[[nodiscard]] bool CanExport(const Track &track);
[[nodiscard]] bool Active();
[[nodiscard]] std::vector<Track> List();
[[nodiscard]] int CurrentIndex(const std::vector<Track> &list);
[[nodiscard]] QString Source();
[[nodiscard]] rpl::producer<> Changes();

void Prepare();
void Play(std::vector<Track> list, int index, const QString &source);
void PlayAt(int index);
void Add(const Track &track, bool next);
void Remove(int index);
void Move(int from, int to);
void ClearNext();
void ToggleShuffle();

[[nodiscard]] int SleepMinutes();
void SetSleep(int minutes);

} // namespace XGram::PlayerQueue
