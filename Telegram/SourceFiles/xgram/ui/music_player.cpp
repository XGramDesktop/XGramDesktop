#include "xgram/ui/music_player.h"
#include "xgram/ui/tool_strip.h"
#include "ayu/ayu_settings.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_session.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "media/media_common.h"
#include "media/player/media_player_instance.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_media_player.h"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QCursor>

namespace XGram::Music {
namespace {

using Media::OrderMode;
using Media::RepeatMode;
using Media::Player::instance;

constexpr auto kSong = AudioMsgId::Type::Song;

bool Owns(not_null<Main::Session*> session) {
	const auto document = instance()->current(kSong).audio();
	return document && &document->session() == session
		&& AyuSettings::getInstance().audioQueue();
}

QString Name(not_null<DocumentData*> document) {
	if (const auto song = document->song(); song && !song->title.isEmpty()) {
		return song->performer.isEmpty()
			? song->title
			: song->performer + u"  —  "_q + song->title;
	}
	return document->filename();
}

QString TimerText(int minutes) {
	return (minutes < 0)
		? tr::ayu_QueueStopAfter(tr::now)
		: (minutes > 0)
		? QString::number(minutes) + u" "_q + tr::ayu_QueueMinutes(tr::now)
		: tr::ayu_QueueSleep(tr::now);
}

void SongRow(
		not_null<Ui::VerticalLayout*> list,
		not_null<Main::Session*> session,
		FullMsgId id,
		QString title,
		bool current,
		bool first,
		bool last) {
	const auto weak = base::make_weak(session.get());
	const auto row = list->add(object_ptr<Ui::FixedHeightWidget>(
		list, style::ConvertScale(46)));
	const auto button = Ui::CreateChild<Ui::SettingsButton>(row,
		rpl::single((current ? u"▶  "_q : QString()) + title));
	button->setToolTip(title.toHtmlEscaped());
	button->setClickedCallback([=] {
		if (!weak || !Owns(weak.get())) {
			return;
		}
		if (instance()->current(kSong).contextId() == id) {
			instance()->playPause(kSong);
		} else if (const auto track = Track(weak->data().message(id))) {
			instance()->playPause(AudioMsgId(track, id));
		}
	});
	const auto more = Ui::CreateChild<Ui::IconButton>(row, st::boxTitleMenu);
	more->setAccessibleName(tr::ayu_QueueTrack(tr::now));
	more->setToolTip(tr::ayu_QueueTrack(tr::now));
	more->setVisible(!current);
	row->widthValue() | rpl::on_next([=](int width) {
		button->resizeToWidth(std::max(width - (current ? 0 : more->width()), 1));
		button->moveToLeft(0, (row->height() - button->height()) / 2);
		more->moveToRight(0, (row->height() - more->height()) / 2);
	}, row->lifetime());
	more->setClickedCallback([=] {
		if (!weak || !Owns(weak.get())) {
			return;
		}
		const auto menu = Ui::CreateChild<Ui::PopupMenu>(row);
		menu->deleteOnHide(true);
		const auto add = [=](QString text, Edit action, const style::icon &icon) {
			menu->addAction(text, [=] {
				if (weak && Owns(weak.get())) {
					instance()->editQueue(id, action);
				}
			}, &icon);
		};
		add(tr::ayu_QueueNext(tr::now), Edit::Next, st::menuIconChangeOrder);
		if (!first) {
			add(tr::ayu_QueueUp(tr::now), Edit::Up, st::menuIconReorder);
		}
		if (!last) {
			add(tr::ayu_QueueDown(tr::now), Edit::Down, st::menuIconReorder);
		}
		add(tr::ayu_QueueRemove(tr::now), Edit::Remove, st::menuIconRemove);
		menu->popup(QCursor::pos());
	});
}

void Player(
		not_null<Ui::GenericBox*> box,
		not_null<Main::Session*> session) {
	const auto weak = base::make_weak(session.get());
	const auto valid = [=] { return weak && Owns(weak.get()); };
	const auto player = instance();
	const auto guard = QPointer<Ui::GenericBox>(box.get());
	struct PlayerState {
		AudioMsgId seeking;
		int length = 0;
		bool queued = false;
		rpl::variable<QString> timer;
	};
	const auto state = box->lifetime().make_state<PlayerState>();
	box->setTitle(tr::ayu_QueueMain());
	box->setWidth(style::ConvertScale(460));
	const auto header = box->addRow(object_ptr<Ui::FixedHeightWidget>(
		box, style::ConvertScale(128)));
	const auto name = Ui::CreateChild<Ui::FlatLabel>(header, st::boxLabel);
	name->setSelectable(true);
	const auto timeline = Ui::CreateChild<Ui::FilledSlider>(header, st::mediaPlayerPlayback);
	const auto elapsed = Ui::CreateChild<Ui::FlatLabel>(header, st::boxDividerLabel);
	const auto duration = Ui::CreateChild<Ui::FlatLabel>(header, st::boxDividerLabel);
	const auto play = UiTools::Play(header, tr::ayu_PlayToggle(tr::now),
		[=] { return valid() && player->isPlaying(kSong); });
	const auto previous = UiTools::Icon(header, tr::lng_shortcuts_media_previous(tr::now),
		st::mediaPlayerPreviousButton.icon);
	const auto next = UiTools::Icon(header, tr::lng_shortcuts_media_next(tr::now),
		st::mediaPlayerNextButton.icon);
	const auto shuffle = UiTools::Circle(header, tr::lng_audio_player_shuffle(tr::now),
		[](QPainter &p, QRect rect) {
			const auto active = Core::App().settings().playerOrderMode() == OrderMode::Shuffle;
			const auto &icon = active ? st::mediaPlayerOrderIconShuffleActive
				: st::mediaPlayerOrderIconShuffle;
			icon.paintInCenter(p, rect);
		});
	const auto repeat = UiTools::Circle(header, tr::ayu_QueueNormal(tr::now),
		[](QPainter &p, QRect rect) {
			const auto mode = Core::App().settings().playerRepeatMode();
			const auto &icon = (mode == RepeatMode::None) ? st::mediaPlayerRepeatDisabledIcon
				: (mode == RepeatMode::One) ? st::mediaPlayerRepeatOneIcon
				: st::mediaPlayerRepeatButton.icon;
			icon.paintInCenter(p, rect);
		});
	const auto layout = [=] {
		const auto w = std::max(header->width(), 1);
		const auto center = w / 2;
		const auto side = play->width();
		const auto top = header->height() - side;
		const auto step = std::min((w - side) / 4, side * 3 / 2);
		name->resizeToNaturalWidth(w);
		name->moveToLeft((w - name->width()) / 2, 0);
		timeline->setGeometry(0, style::ConvertScale(34), w, style::ConvertScale(16));
		elapsed->resizeToNaturalWidth(w / 2);
		duration->resizeToNaturalWidth(w / 2);
		elapsed->moveToLeft(0, style::ConvertScale(53));
		duration->moveToRight(0, style::ConvertScale(53));
		auto offset = -2;
		for (const auto button : { shuffle, previous, play, next, repeat }) {
			button->moveToLeft(center + offset++ * step - side / 2, top);
		}
	};
	header->widthValue() | rpl::on_next(layout, header->lifetime());
	const auto position = [=](float64 value) {
		elapsed->setText(UiTools::Time(int(value * state->length)));
		duration->setText(UiTools::Time(state->length));
		layout();
	};
	const auto tick = [=] {
		if (!valid()) {
			return;
		}
		const auto info = player->getState(kSong);
		if (!timeline->isChanging()) {
			state->length = (info.frequency > 0)
				? int(1000. * info.length / info.frequency)
				: 0;
			const auto value = (info.length > 0)
				? std::clamp(double(info.position) / info.length, 0., 1.)
				: 0.;
			timeline->setDisabled(state->length <= 0);
			timeline->setValue(value);
			position(value);
		}
		play->update();
	};
	timeline->setChangeProgressCallback([=](float64 progress) {
		if (valid() && state->length > 0) {
			if (!state->seeking) {
				state->seeking = player->current(kSong);
				player->startSeeking(kSong);
			}
			position(progress);
		}
	});
	timeline->setChangeFinishedCallback([=](float64 progress) {
		if (valid() && state->length > 0
			&& (!state->seeking || state->seeking == player->current(kSong))) {
			player->finishSeeking(kSong, progress);
		}
		state->seeking = AudioMsgId();
	});
	box->boxClosing() | rpl::on_next([=] {
		if (valid() && state->seeking && state->seeking == player->current(kSong)) {
			player->cancelSeeking(kSong);
		}
	}, box->lifetime());
	play->setClickedCallback([=] { if (valid()) player->playPause(kSong); });
	next->setClickedCallback([=] { if (valid()) player->next(kSong); });
	previous->setClickedCallback([=] { if (valid()) player->previous(kSong); });
	shuffle->setClickedCallback([=] {
		if (!valid()) {
			return;
		}
		auto &settings = Core::App().settings();
		settings.setPlayerOrderMode(settings.playerOrderMode() == OrderMode::Shuffle
			? OrderMode::Default : OrderMode::Shuffle);
		Core::App().saveSettingsDelayed();
	});
	repeat->setClickedCallback([=] {
		if (!valid()) {
			return;
		}
		auto &settings = Core::App().settings();
		const auto mode = settings.playerRepeatMode();
		settings.setPlayerRepeatMode((mode == RepeatMode::None)
			? RepeatMode::All : (mode == RepeatMode::All)
			? RepeatMode::One : RepeatMode::None);
		Core::App().saveSettingsDelayed();
	});
	const auto filter = box->addRow(object_ptr<Ui::InputField>(
		box, st::defaultInputField, tr::ayu_QueueSearch()));
	const auto list = box->addRow(object_ptr<Ui::VerticalLayout>(box), QMargins());
	const auto timer = box->addLeftButton(state->timer.value(), [=] {
		if (!valid()) {
			return;
		}
		const auto menu = Ui::CreateChild<Ui::PopupMenu>(box.get());
		menu->deleteOnHide(true);
		for (const auto minutes : { -1, 15, 30, 45, 60, 90, 0 }) {
			menu->addAction(minutes ? TimerText(minutes) : tr::ayu_QueueCancelSleep(tr::now), [=] {
				if (valid()) {
					player->setSleepTimer(minutes);
				}
			}, (minutes == player->sleepMinutes()) ? &st::menuIconSelect : nullptr);
		}
		menu->popup(QCursor::pos());
	});
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	const auto clear = box->addButton(tr::ayu_QueueClear(), [=] {
		if (valid()) {
			player->editQueue({}, Edit::ClearNext);
		}
	});
	const auto rebuild = [=] {
		state->queued = false;
		list->clear();
		const auto ready = valid();
		filter->setVisible(ready);
		header->setVisible(ready);
		timer->setVisible(ready);
		clear->hide();
		if (!ready) {
			list->add(object_ptr<Ui::FlatLabel>(
				list, tr::ayu_QueueEmpty(), st::boxLabel), st::boxRowPadding);
			return;
		}
		const auto current = player->current(kSong);
		const auto title = Name(current.audio()).simplified();
		name->setToolTip(title.toHtmlEscaped());
		name->setText(st::normalFont->elided(title, style::ConvertScale(338)));
		previous->setDisabled(!player->previousAvailable(kSong));
		next->setDisabled(!player->nextAvailable(kSong));
		const auto mode = Core::App().settings().playerRepeatMode();
		const auto repeatLabel = (mode == RepeatMode::None)
			? tr::ayu_QueueNormal(tr::now) : (mode == RepeatMode::One)
			? tr::ayu_QueueSingle(tr::now) : tr::ayu_QueueRepeat(tr::now);
		repeat->setToolTip(repeatLabel);
		repeat->setAccessibleName(repeatLabel);
		repeat->update();
		shuffle->update();
		state->timer = TimerText(player->sleepMinutes());
		tick();
		const auto queue = player->songQueue();
		const auto query = filter->getLastText().trimmed();
		auto count = 0;
		for (const auto id : queue) {
			const auto doc = Track(weak->data().message(id));
			if (!doc) {
				continue;
			}
			const auto playing = (id == current.contextId());
			if (playing && id != queue.back()) {
				clear->show();
			}
			const auto text = Name(doc).simplified();
			if (text.contains(query, Qt::CaseInsensitive)) {
				++count;
				SongRow(list, weak.get(), id, text, playing,
					id == queue.front(), id == queue.back());
			}
		}
		if (!count) {
			list->add(object_ptr<Ui::FlatLabel>(
				list, tr::ayu_NoMatches(), st::boxLabel), st::boxRowPadding);
		}
	};
	const auto schedule = [=] {
		if (!state->queued) {
			state->queued = true;
			crl::on_main([=] {
				if (guard) {
					rebuild();
				}
			});
		}
	};
	filter->changes() | rpl::on_next(schedule, filter->lifetime());
	player->trackChanged() | rpl::on_next(schedule, box->lifetime());
	player->tracksFinished() | rpl::on_next(schedule, box->lifetime());
	player->playlistChanges(kSong) | rpl::on_next(schedule, box->lifetime());
	Core::App().settings().playerRepeatModeChanges() | rpl::on_next(schedule, box->lifetime());
	Core::App().settings().playerOrderModeChanges() | rpl::on_next(schedule, box->lifetime());
	const auto ticker = new QTimer(header);
	QObject::connect(ticker, &QTimer::timeout, header, [=] {
		if (valid()) {
			tick();
			state->timer = TimerText(player->sleepMinutes());
		}
	});
	ticker->start(300);
	rebuild();
}

}

DocumentData *Track(HistoryItem *item) {
	const auto media = item ? item->media() : nullptr;
	const auto file = media ? media->document() : nullptr;
	return (file && file->isAudioFile() && !item->isDeleted()
		&& !media->ttlSeconds() && !media->hasSpoiler()) ? file : nullptr;
}

void Show(not_null<Window::SessionController*> controller) {
	if (AyuSettings::getInstance().audioQueue()) {
		controller->show(Box(Player, &controller->session()));
	} else {
		controller->showToast(tr::ayu_QueueDisabled(tr::now));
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
