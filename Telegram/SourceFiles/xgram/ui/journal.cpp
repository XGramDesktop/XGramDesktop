#include "xgram/data/recorder.h"

#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include <QtCore/QDateTime>
#include <QtCore/QLocale>
#include <QtCore/QPointer>

namespace XGram::Log {
namespace {

using Controller = not_null<Window::SessionController*>;
using BoxPtr = not_null<Ui::GenericBox*>;

QString LocalTime(Id time) {
	return QLocale().toString(
		QDateTime::fromSecsSinceEpoch(time).toLocalTime(),
		QLocale::ShortFormat);
}

void ConfirmClear(Controller controller, Clear what, Id peer = 0, Fn<void()> after = nullptr) {
	controller->show(Ui::MakeConfirmBox({
		.text = tr::ayu_JournalConfirm(tr::rich),
		.confirmed = [=](Fn<void()> &&close) {
			controller->session().journal().clear(what, peer);
			close();
			if (after) {
				after();
			}
		},
		.confirmText = tr::ayu_JournalDelete(),
	}));
}

Ui::SettingsButton *Button(BoxPtr box, rpl::producer<QString> title, Fn<void()> click) {
	const auto b = box->addRow(object_ptr<Ui::SettingsButton>(box, std::move(title)));
	b->setClickedCallback(std::move(click));
	return b;
}

bool Ready(BoxPtr box, Recorder &log) {
	if (log.ready()) {
		return true;
	}
	box->addRow(object_ptr<Ui::FlatLabel>(box,
		log.failed() ? tr::ayu_JournalError() : tr::ayu_JournalLoading(),
		st::boxLabel));
	return false;
}

}

void Activity(Controller controller, Id peer) {
	controller->show(Box([=](BoxPtr box) {
		box->setTitle(tr::ayu_JournalActivity());
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
		auto &log = controller->session().journal();
		if (!Ready(box, log)) {
			return;
		}
		const auto guard = QPointer<Ui::GenericBox>(box.get());
		const auto id = peerToUser(PeerId(PeerIdHelper(uint64(peer))));
		const auto user = controller->session().data().userLoaded(id);
		const auto allowed = user && user->isContact() && !user->isSelf()
			&& !user->isBot() && !user->isServiceUser();
		const auto selected = log.settings().watched.contains(peer);
		const auto name = user ? user->name() : QString::number(qlonglong(id.bare));
		box->addRow(object_ptr<Ui::FlatLabel>(box, name, st::boxLabel));
		box->addRow(object_ptr<Ui::FlatLabel>(box,
			tr::ayu_JournalPresenceAbout(), st::boxLabel));
		if (allowed || selected) {
			const auto toggle = box->addRow(object_ptr<Ui::Checkbox>(
				box, tr::ayu_JournalWatch(), selected));
			const auto hint = box->addRow(object_ptr<Ui::FlatLabel>(box, st::boxLabel));
			const auto update = [=] {
				const auto &s = controller->session().journal().settings();
				hint->setText((!s.activity && s.watched.contains(peer))
					? tr::ayu_JournalPaused(tr::now) : QString());
			};
			update();
			toggle->checkedChanges() | rpl::on_next([=](bool enabled) {
				auto &log = controller->session().journal();
				auto settings = log.settings();
				const auto user = controller->session().data().userLoaded(id);
				if (enabled && user && user->isContact() && !user->isBot()) {
					if (settings.watched.empty()) {
						settings.activity = true;
					}
					settings.watched.insert(peer);
				} else {
					settings.watched.erase(peer);
				}
				log.save(settings);
				update();
				if (!enabled) {
					ConfirmClear(controller, Clear::Activity, peer, [=] {
						if (guard) {
							guard->closeBox();
						}
					});
				}
			}, toggle->lifetime());
		}
		Button(box, tr::ayu_JournalClearPerson(), [=] {
			ConfirmClear(controller, Clear::Activity, peer, [=] {
				if (guard) {
					guard->closeBox();
				}
			});
		});
		struct Page {
			Id cursor = 0;
			bool busy = false;
			QDate date;
			QPointer<Ui::RoundButton> more;
		};
		const auto state = box->lifetime().make_state<Page>();
		const auto next = [=] {
			if (state->busy) {
				return;
			}
			state->busy = true;
			controller->session().journal().page(peer, state->cursor, [=](
					std::vector<Event> events) {
				if (!guard) {
					return;
				}
				state->busy = false;
				if (events.empty() && !state->cursor) {
					box->addRow(object_ptr<Ui::FlatLabel>(
						box, tr::ayu_JournalEmpty(), st::boxLabel));
				}
				auto rows = QStringList();
				for (const auto &event : events) {
					state->cursor = event.row;
					const auto at = QDateTime::fromSecsSinceEpoch(event.at).toLocalTime();
					if (state->date != at.date()) {
						state->date = at.date();
						if (!rows.isEmpty()) {
							rows.push_back(QString());
						}
						rows.push_back(QLocale().toString(at.date(), QLocale::LongFormat));
					}
					rows.push_back(at.time().toString(u"HH:mm:ss"_q)
						+ u"   "_q + (event.online
							? tr::ayu_JournalOnline(tr::now)
							: tr::ayu_JournalOffline(tr::now)));
					if (event.last > 0) {
						rows.push_back(tr::ayu_JournalLast(tr::now)
							+ u" · "_q + LocalTime(event.last));
					}
				}
				if (!rows.isEmpty()) {
					box->addRow(object_ptr<Ui::FlatLabel>(
						box, rows.join(QChar('\n')), st::boxLabel));
				}
				if (state->more) {
					state->more->setVisible(events.size() == 50);
				}
			});
		};
		state->more = box->addLeftButton(tr::ayu_JournalMore(), next);
		state->more->hide();
		next();
	}));
}

void Preferences(Controller controller) {
	controller->show(Box([=](BoxPtr box) {
		box->setTitle(tr::ayu_JournalTitle());
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
		auto &log = controller->session().journal();
		if (!Ready(box, log)) {
			return;
		}
		box->addRow(object_ptr<Ui::FlatLabel>(
			box, controller->session().user()->name(), st::boxLabel));
		const auto read = box->addRow(object_ptr<Ui::Checkbox>(
			box, tr::ayu_JournalRead(), log.settings().read));
		box->addRow(object_ptr<Ui::FlatLabel>(
			box, tr::ayu_JournalReadAbout(), st::boxLabel));
		read->checkedChanges() | rpl::on_next([=](bool enabled) {
			auto &log = controller->session().journal();
			auto settings = log.settings();
			settings.read = enabled;
			log.save(settings);
			if (!enabled) {
				ConfirmClear(controller, Clear::Read);
			}
		}, read->lifetime());
		const auto activity = box->addRow(object_ptr<Ui::Checkbox>(
			box, tr::ayu_JournalManage(), log.settings().activity));
		box->addRow(object_ptr<Ui::FlatLabel>(
			box, tr::ayu_JournalPresenceAbout(), st::boxLabel));
		activity->checkedChanges() | rpl::on_next([=](bool enabled) {
			auto &log = controller->session().journal();
			auto settings = log.settings();
			settings.activity = enabled;
			log.save(settings);
			if (!enabled) {
				ConfirmClear(controller, Clear::Activity);
			}
		}, activity->lifetime());
		for (const auto peer : log.settings().watched) {
			const auto id = peerToUser(PeerId(PeerIdHelper(uint64(peer))));
			const auto user = controller->session().data().userLoaded(id);
			const auto name = user ? user->name() : QString::number(qlonglong(id.bare));
			Button(box, rpl::single(QString(name)), [=] {
				Activity(controller, peer);
			});
		}
		Button(box, tr::ayu_JournalClearActivity(), [=] {
			ConfirmClear(controller, Clear::Activity);
		});
		const auto keep = [](int days) {
			return tr::ayu_JournalKeep(tr::now) + u" · "_q
				+ (days ? QString::number(days) : tr::ayu_JournalForever(tr::now));
		};
		const auto title = box->lifetime().make_state<rpl::variable<QString>>(
			keep(log.settings().days));
		Button(box, title->value(), [=] {
			auto &log = controller->session().journal();
			auto settings = log.settings();
			const auto d = settings.days;
			settings.days = (d == 7) ? 30 : (d == 30) ? 90 : (d == 90) ? 0 : 7;
			log.save(settings);
			*title = keep(settings.days);
		});
		Button(box, tr::ayu_JournalClearRead(), [=] {
			ConfirmClear(controller, Clear::Read);
		});
		Button(box, tr::ayu_JournalClearAll(), [=] {
			ConfirmClear(controller, Clear::All);
		});
	}));
}

void AddReadTime(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item,
		Controller controller) {
	const auto user = item->history()->peer->asUser();
	if (!user || user->isBot() || user->isSelf() || user->isServiceUser()
		|| user->readDatesPrivate() || item->isService() || !item->out()
		|| !item->isRegular() || !IsServerMsgId(item->id) || item->isScheduled()
		|| &item->history()->session() != &controller->session()) {
		return;
	}
	auto &log = controller->session().journal();
	if (!log.ready() || !log.settings().read) {
		return;
	}
	const auto weak = base::make_weak(controller);
	const auto guard = QPointer<Ui::PopupMenu>(menu.get());
	const auto id = item->fullId();
	const auto peer = Id(user->id.value);
	log.readTime(peer, id.msg.bare, item->date(), [=](Stamp saved) {
		if (!guard || !weak || !saved.time) {
			return;
		}
		const auto current = weak->session().data().message(id);
		if (!current || current->history()->peer->asUser()->readDatesPrivate()) {
			return;
		}
		const auto title = (saved.exact
			? tr::ayu_JournalExact(tr::now)
			: tr::ayu_JournalObserved(tr::now))
			+ u" · "_q + LocalTime(saved.time);
		guard->addAction(title, [=] {
			if (!weak) {
				return;
			}
			weak->show(Box([=](BoxPtr box) {
				box->setTitle(tr::ayu_JournalRead());
				box->addRow(object_ptr<Ui::FlatLabel>(box, title, st::boxLabel));
				box->addRow(object_ptr<Ui::FlatLabel>(
					box, tr::ayu_JournalReadAbout(), st::boxLabel));
				Button(box, tr::ayu_JournalClearChat(), [=] {
					if (weak) {
						const auto guard = QPointer<Ui::GenericBox>(box.get());
						ConfirmClear(weak.get(), Clear::Read, peer, [=] {
							if (guard) {
								guard->closeBox();
							}
						});
					}
				});
				box->addButton(tr::lng_close(), [=] { box->closeBox(); });
			}));
		});
	});
}

}
