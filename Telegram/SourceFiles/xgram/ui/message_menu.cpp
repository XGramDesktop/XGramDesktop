#include "xgram/ui/chat_tools.h"
#include "xgram/ui/pdf_viewer.h"
#include "xgram/ui/music_player.h"
#include "xgram/features/message_tools.h"
#include "ayu/ayu_settings.h"
#include "ayu/ui/context_menu/context_menu.h"
#include "ayu/ui/context_menu/menu_item_subtext.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/text/format_values.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_chat.h"
#include "styles/style_menu_icons.h"
#include <QtGui/QClipboard>
#include <QtGui/QCursor>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtCore/QDateTime>

namespace XGram::Tools {
namespace {

struct Entry {
	QString id;
	QString title;
	const style::icon *icon;
	Fn<void()> callback;
};

std::vector<Entry> Commands() {
	return {
		{ u"reply"_q, tr::lng_context_reply_msg(tr::now), &st::menuIconReply },
		{ u"copy"_q, tr::lng_context_copy_text(tr::now), &st::menuIconCopy },
		{ u"forward"_q, tr::lng_context_forward_msg(tr::now), &st::menuIconForward },
		{ u"edit"_q, tr::lng_context_edit_msg(tr::now), &st::menuIconEdit },
		{ u"pin"_q, tr::lng_context_pin_msg(tr::now), &st::menuIconPin },
		{ u"select"_q, tr::lng_context_select_msg(tr::now), &st::menuIconSelect },
		{ u"delete"_q, tr::lng_context_delete_msg(tr::now), &st::menuIconDelete },
	};
}

class Command final : public Ui::Menu::Action {
public:
	Command(not_null<Ui::PopupMenu*> menu, Entry entry, const style::icon *over)
	: Ui::Menu::Action(menu->menu(), menu->st().menu, entry.title,
		entry.callback, entry.icon, over)
	, entry(std::move(entry)) {
	}

	const Entry entry;
};

class Buttons final : public Ui::Menu::ItemBase {
public:
	Buttons(not_null<Ui::PopupMenu*> menu, std::vector<Entry> entries)
	: ItemBase(menu->menu(), menu->st().menu)
	, _st(menu->st().menu)
	, _entries(std::move(entries)) {
		setMinWidth(style::ConvertScale(42 * size() + 12));
		setMouseTracking(true);
		setPointerCursor(true);
		fitToMenuWidth();
		enableMouseSelecting();
		selects() | rpl::on_next([=](const Ui::Menu::CallbackData &data) {
			if (data.selected) {
				setMouseTracking(true);
				if (data.source == Ui::Menu::TriggeredSource::Mouse) {
					activate(at(mapFromGlobal(QCursor::pos()).x()));
				}
			}
		}, lifetime());
		setActionTriggered([=] {
			const auto index = (lastTriggeredSource() == Ui::Menu::TriggeredSource::Mouse)
				? at(mapFromGlobal(QCursor::pos()).x()) : _active;
			if (const auto run = _entries[index].callback) {
				run();
			}
		});
	}

	void handleKeyPress(not_null<QKeyEvent*> e) override {
		if (isSelected() && (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right)) {
			activate((_active + size() + (e->key() == Qt::Key_Left ? -1 : 1)) % size());
			e->accept();
		}
	}

	QString accessibilityName() override {
		return _entries[_active].title;
	}

protected:
	int contentHeight() const override {
		return style::ConvertScale(48);
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		activate(at(int(e->position().x())));
		ItemBase::mouseMoveEvent(e);
	}

	void paintEvent(QPaintEvent *) override {
		auto p = QPainter(this);
		auto smooth = PainterHighQualityEnabler(p);
		p.fillRect(rect(), _st.itemBg);
		const auto gap = style::ConvertScale(6);
		p.fillRect(gap, 0, width() - 2 * gap, st::lineWidth, st::windowBgOver);
		for (auto i = 0; i != size(); ++i) {
			const auto left = (width() * i) / size();
			const auto right = (width() * (i + 1)) / size();
			const auto bounds = QRect(left, 0, right - left, height());
			if (isSelected() && i == _active) {
				p.setPen(Qt::NoPen);
				p.setBrush(_st.itemBgOver);
				const auto radius = style::ConvertScale(9);
				p.drawRoundedRect(bounds.adjusted(3, gap, -3, -gap), radius, radius);
			}
			_entries[i].icon->paintInCenter(p, bounds);
		}
	}

private:
	int size() const { return int(_entries.size()); }

	int at(int x) const {
		return ActionIndex(x, width(), size());
	}

	void activate(int index) {
		if (_active == index && !toolTip().isEmpty()) {
			return;
		}
		_active = index;
		setToolTip(_entries[_active].title);
		update();
	}

	const style::Menu &_st;
	const std::vector<Entry> _entries;
	int _active = 0;
};

}

void Action(
		not_null<Ui::PopupMenu*> menu,
		QString label,
		Fn<void()> callback,
		const style::icon *icon,
		const style::icon *over) {
	const auto &prefs = AyuSettings::getInstance();
	if (prefs.quickActionBar()) {
		const auto selected = ActionIds(prefs.actionOrder());
		for (auto command : Commands()) {
			if (selected.contains(command.id)
				&& (command.icon == icon || (icon == &st::menuIconUnpin
					&& command.id == u"pin"_q))) {
				command.title = label;
				command.callback = std::move(callback);
				command.icon = icon;
				menu->addAction(base::make_unique_q<Command>(menu, std::move(command), over));
				return;
			}
		}
	}
	menu->addAction(label, std::move(callback), icon, over);
}

void FinishMenu(not_null<Ui::PopupMenu*> menu) {
	const auto &prefs = AyuSettings::getInstance();
	if (!prefs.quickActionBar()) {
		return;
	}
	auto selected = std::vector<Entry>();
	auto indices = std::vector<int>();
	for (const auto &id : ActionIds(prefs.actionOrder())) {
		for (auto i = 0; i < int(menu->items().size()); ++i) {
			const auto command = dynamic_cast<Command*>(menu->items()[i].get());
			if (command && command->isEnabled() && !command->hasSubmenu()
				&& command->entry.id == id) {
				selected.push_back(command->entry);
				indices.push_back(i);
				break;
			}
		}
	}
	if (selected.size() < 2) {
		return;
	}
	std::sort(indices.rbegin(), indices.rend());
	for (const auto index : indices) {
		menu->removeAction(index);
	}
	for (auto i = int(menu->items().size()); i > 0; --i) {
		if (menu->items()[i - 1]->isSeparator()
			&& (i == int(menu->items().size()) || i == 1
				|| menu->items()[i]->isSeparator())) {
			menu->removeAction(i - 1);
		}
	}
	menu->addAction(base::make_unique_q<Buttons>(menu, std::move(selected)));
}

void ConfigureActions(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(tr::ayu_ActionOrder());
		const auto selected = box->lifetime().make_state<QStringList>(
			ActionIds(AyuSettings::getInstance().actionOrder()));
		box->addRow(object_ptr<Ui::FlatLabel>(box, tr::ayu_QuickOrderHint(), st::boxLabel));
		const auto preview = box->addRow(object_ptr<Ui::FlatLabel>(box, st::boxLabel));
		const auto refresh = [=] {
			auto titles = QStringList();
			const auto all = Commands();
			for (const auto &id : *selected) {
				const auto it = ranges::find(all, id, &Entry::id);
				if (it != all.end()) {
					titles.push_back(it->title);
				}
			}
			preview->setText(titles.join(u"  ·  "_q));
		};
		refresh();
		for (const auto entry : Commands()) {
			const auto check = box->addRow(object_ptr<Ui::Checkbox>(
				box, entry.title, selected->contains(entry.id)));
			check->checkedChanges() | rpl::on_next([=](bool enabled) {
				if (!enabled) {
					selected->removeAll(entry.id);
				} else if (selected->size() >= 5) {
					check->setChecked(false);
					controller->showToast(tr::ayu_MaxQuick(tr::now));
				} else {
					selected->push_back(entry.id);
				}
				refresh();
			}, check->lifetime());
		}
		box->addButton(tr::lng_settings_save(), [=] {
			AyuSettings::getInstance().setActionOrder(selected->join(QChar(',')));
			box->closeBox();
		});
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

void MessageDetails(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item,
		not_null<Window::SessionController*> controller) {
	if (!item->isRegular() || item->isService() || item->isDeleted()
		|| &controller->session() != &item->history()->session()) {
		return;
	}
#ifdef Q_OS_WIN
	Pdf::AddAction(menu, item, controller);
#endif
	Music::AddActions(menu, item, controller);
	const auto &settings = AyuSettings::getInstance();
	const auto details = settings.showMessageDetailsInContextMenu();
	if (!settings.messageInfo() || item->isLocal()
		|| AyuUi::needToShowItem(details) || details == ContextMenuVisibility::Hidden) {
		return;
	}
	const auto id = item->fullId();
	const auto weak = base::make_weak(controller);
	const auto action = menu->addAction(
		tr::ayu_MessageInfo(tr::now),
		Fn<void()>(),
		&st::menuIconInfo);
	const auto sub = menu->ensureSubmenu(action, st::popupMenuWithIcons);
	const auto fileAllowed = [](not_null<HistoryItem*> message) {
		const auto media = message->media();
		return media && media->document() && !media->ttlSeconds()
			&& !media->hasSpoiler() && !message->forbidsSaving()
			&& !message->isAyuNoForwards()
			&& !message->history()->peer->isAyuNoForwards();
	};
	const auto row = [=](
			const style::icon &icon,
			const QString &label,
			const QString &value,
			bool file = false) {
		sub->addAction(Ui::ContextActionWithSubText(
			sub->menu(),
			icon,
			label,
			st::ttlItemTimerFont->elided(
				value,
				sub->st().menu.widthMax - sub->st().menu.itemPadding.left()
					- sub->st().menu.itemPadding.right()),
			[=] {
				const auto current = weak ? weak->session().data().message(id) : nullptr;
				if (current && !current->isDeleted() && (!file || fileAllowed(current))) {
					QGuiApplication::clipboard()->setText(value);
					weak->showToast(tr::ayu_InfoCopied(tr::now));
				}
			}));
	};
	row(st::menuIconInfo, tr::ayu_MessageIdLabel(tr::now),
		QString::number(id.msg.bare));
	row(st::menuIconChats, tr::ayu_ChatIdLabel(tr::now),
		QString::number(id.peer.value & PeerId::kChatTypeMask));
	if (const auto from = item->from()) {
		row(st::menuIconProfile, tr::ayu_AuthorIdLabel(tr::now),
			QString::number(from->id.value & PeerId::kChatTypeMask));
	}
	row(st::menuIconSchedule, tr::ayu_MessageDetailsDatePC(tr::now),
		QDateTime::fromSecsSinceEpoch(item->date()).toString(u"dd.MM.yyyy HH:mm:ss"_q));
	if (fileAllowed(item)) {
		const auto file = item->media()->document();
		if (!file->filename().isEmpty()) {
			row(st::menuIconFile, tr::ayu_FileLabel(tr::now), file->filename(), true);
		}
		row(st::menuIconDownload, tr::ayu_SizeLabel(tr::now),
			Ui::FormatSizeText(file->size), true);
	}
}

}
