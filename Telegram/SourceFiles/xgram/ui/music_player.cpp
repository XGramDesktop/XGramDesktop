#include "xgram/ui/music_player.h"
#include "xgram/ui/full_player.h"
#include "xgram/ui/player_queue.h"
#include "ayu/ayu_settings.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "media/media_common.h"
#include "media/player/media_player_instance.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_menu_icons.h"

namespace XGram::Music {
namespace {

using Media::Player::instance;
constexpr auto kSong = AudioMsgId::Type::Song;

bool Owns(not_null<Main::Session*> session) {
	const auto document = instance()->current(kSong).audio();
	return document && &document->session() == session
		&& AyuSettings::getInstance().audioQueue();
}

}

DocumentData *Track(HistoryItem *item) {
	const auto media = item ? item->media() : nullptr;
	const auto file = media ? media->document() : nullptr;
	return (file && file->isAudioFile() && !item->isDeleted()
		&& !media->ttlSeconds() && !media->hasSpoiler()) ? file : nullptr;
}

void Show(not_null<Window::SessionController*> controller) {
	if (!AyuSettings::getInstance().audioQueue()) {
		controller->showToast(tr::ayu_QueueDisabled(tr::now));
	} else if (instance()->current(kSong).audio() && !Owns(&controller->session())) {
		controller->showToast(tr::ayu_PlayerOtherAccount(tr::now));
	} else {
		FullPlayer::Show(controller);
	}
}

void AddActions(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item,
		not_null<Window::SessionController*> controller) {
	if (!AyuSettings::getInstance().audioQueue() || !Track(item)) {
		return;
	}
	const auto weak = base::make_weak(controller);
	const auto id = item->fullId();
	const auto active = Owns(&controller->session());
	if (active && id != instance()->current(kSong).contextId()) {
		const auto add = [=](Edit action) {
			if (weak && Owns(&weak->session()) && Track(weak->session().data().message(id))) {
				instance()->editQueue(id, action);
				weak->showToast(tr::ayu_QueueAdded(tr::now));
			}
		};
		menu->addAction(tr::ayu_QueueNext(tr::now), [=] {
			add(Edit::Next);
		}, &st::menuIconChangeOrder);
		menu->addAction(tr::ayu_QueueAdd(tr::now), [=] {
			add(Edit::Append);
		}, &st::menuIconSoundAdd);
	}
	menu->addAction(active ? tr::ayu_OpenQueue(tr::now) : tr::ayu_QueuePlay(tr::now), [=] {
		if (!weak || !AyuSettings::getInstance().audioQueue()) {
			return;
		}
		const auto file = Track(weak->session().data().message(id));
		if (!file) {
			return;
		}
		if (!active) {
			instance()->play(AudioMsgId(file, id));
		}
		Show(weak.get());
	}, &st::menuIconSoundSelect);
}

}

namespace XGram::PlayerQueue {
namespace {

using Media::Player::instance;

constexpr auto kSong = AudioMsgId::Type::Song;

bool Valid(const Track &track) {
	return track.document && Music::Track(
		track.document->owner().message(track.id)) == track.document;
}

}

std::optional<Track> FromItem(HistoryItem *item) {
	if (const auto document = Music::Track(item)) {
		return Track{ document, item->fullId() };
	}
	return std::nullopt;
}

bool CanExport(const Track &track) {
	if (!Valid(track)) {
		return false;
	}
	const auto item = track.document->owner().message(track.id);
	return !item->forbidsSaving()
		&& !item->isAyuNoForwards()
		&& !item->history()->peer->isAyuNoForwards();
}

bool Active() {
	return instance()->hasSongQueue();
}

std::vector<Track> List() {
	auto result = std::vector<Track>();
	const auto current = instance()->current(kSong);
	if (const auto document = current.audio()) {
		for (const auto id : instance()->songQueue()) {
			if (const auto track = FromItem(document->owner().message(id))) {
				result.push_back(*track);
			}
		}
		if (CurrentIndex(result) < 0 && current.contextId()) {
			result.push_back({ document, current.contextId() });
		}
	}
	return result;
}

int CurrentIndex(const std::vector<Track> &list) {
	const auto current = instance()->current(kSong);
	const auto i = ranges::find(list, Track{ current.audio(), current.contextId() });
	return (i == list.end()) ? -1 : int(i - list.begin());
}

QString Source() {
	return instance()->queueSource();
}

rpl::producer<> Changes() {
	return instance()->playlistChanges(kSong);
}

void Prepare() {
	if (!Active() && Core::App().settings().playerOrderMode() == Media::OrderMode::Shuffle) {
		instance()->replaceQueue(instance()->songQueue(), QString());
	}
}

void Play(std::vector<Track> list, int index, const QString &source) {
	if (index < 0 || index >= int(list.size()) || !Valid(list[index])) {
		return;
	}
	const auto track = list[index];
	auto ids = std::vector<FullMsgId>();
	auto seen = base::flat_set<FullMsgId>();
	for (const auto &entry : list) {
		if (Valid(entry) && &entry.document->session() == &track.document->session()
			&& seen.emplace(entry.id).second) {
			ids.push_back(entry.id);
		}
	}
	const auto player = instance();
	player->play(AudioMsgId(track.document, track.id));
	const auto now = player->current(kSong);
	if (now.audio() == track.document && now.contextId() == track.id) {
		player->replaceQueue(std::move(ids), source);
	}
}

void PlayAt(int index) {
	const auto list = List();
	if (index >= 0 && index < int(list.size()) && Valid(list[index])) {
		instance()->play(AudioMsgId(list[index].document, list[index].id));
	}
}

void Add(const Track &track, bool next) {
	if (!Valid(track)) {
		return;
	}
	const auto current = instance()->current(kSong).audio();
	if (!current) {
		Play({ track }, 0, QString());
	} else if (&current->session() == &track.document->session()) {
		instance()->editQueue(track.id, next ? Music::Edit::Next : Music::Edit::Append);
	}
}

void Remove(int index) {
	const auto list = List();
	if (index >= 0 && index < int(list.size())) {
		instance()->editQueue(list[index].id, Music::Edit::Remove);
	}
}

void Move(int from, int to) {
	instance()->moveQueuedSong(from, to);
}

void ClearNext() {
	instance()->editQueue(FullMsgId(), Music::Edit::ClearNext);
}

void ToggleShuffle() {
	auto &settings = Core::App().settings();
	const auto shuffle = settings.playerOrderMode() != Media::OrderMode::Shuffle;
	if (shuffle && !Active()) {
		instance()->replaceQueue(instance()->songQueue(), QString());
	}
	settings.setPlayerOrderMode(shuffle ? Media::OrderMode::Shuffle : Media::OrderMode::Default);
	Core::App().saveSettingsDelayed();
}

int SleepMinutes() {
	return instance()->sleepMinutes();
}

void SetSleep(int minutes) {
	instance()->setSleepTimer(minutes);
}

}
