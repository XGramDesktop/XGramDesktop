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
