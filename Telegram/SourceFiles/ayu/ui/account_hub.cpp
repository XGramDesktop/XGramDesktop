#include "ayu/ui/account_hub.h"

#include "dialogs/dialogs_selection.h"
#include "ui/widgets/selecting_scroll.h"
#include "ayu/ui/xgram_feature_text.h"
#include "apiwrap.h"
#include "base/weak_ptr.h"
#include "core/application.h"
#include "data/data_folder.h"
#include "data/data_session.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "dialogs/ui/dialogs_layout.h"
#include "history/history.h"
#include "lang_auto.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "styles/style_chat.h"
#include "styles/style_dialogs.h"
#include "styles/style_menu_icons.h"
#include "styles/style_window.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/widgets/elastic_scroll.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_controller.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

#include <QtGui/QMouseEvent>
#include <QtGui/QKeyEvent>
#include <unordered_map>

#include <algorithm>

namespace XGram {
namespace {

rpl::variable<bool> HubShown = false;
using HubKey = std::pair<uint64, uint64>;

struct HubViewport {
	std::optional<HubKey> anchor;
	int offset = 0;
	int top = 0;
	QString query;
};

struct HubSwitch {
	base::weak_ptr<Window::Controller> window;
	uint64 destination;
	HubViewport viewport;
};

std::optional<HubSwitch> PendingHubSwitch;

[[nodiscard]] std::optional<HubViewport> TakeHubViewport(
		not_null<Window::SessionController*> controller) {
	if (!PendingHubSwitch
		|| PendingHubSwitch->window.get() != &controller->window()
		|| PendingHubSwitch->destination != controller->session().uniqueId()) {
		return std::nullopt;
	}
	return base::take(PendingHubSwitch)->viewport;
}

struct HubRow {
	base::weak_ptr<Main::Session> session;
	uint64 accountId = 0;
	PeerId peerId;
	TimeId time;
	int accountNumber = 0;
	int top = 0;
	int height = 0;
	bool pinned = false;

	[[nodiscard]] HubKey key() const {
		return { accountId, peerId.value };
	}
};

[[nodiscard]] Dialogs::Row *ResolveRow(const HubRow &entry) {
	const auto session = entry.session.get();
	const auto history = session ? session->data().historyLoaded(entry.peerId) : nullptr;
	const auto links = history ? history->chatListLinks(FilterId()) : nullptr;
	return links ? links->main.get() : nullptr;
}

void RequestPendingChats(Main::Session &session) {
	auto &data = session.data();
	const auto archive = data.folder(Data::Folder::kId);
	for (const auto folder : { static_cast<Data::Folder*>(nullptr), archive.get() }) {
		if (!data.chatsListLoaded(folder)) {
			session.api().requestDialogs(folder);
		}
	}
}

} // namespace

bool AccountHubShown() {
	return HubShown.current();
}

rpl::producer<bool> AccountHubShownValue() {
	return HubShown.value();
}

void SetAccountHubShown(bool shown) {
	if (!shown) {
		PendingHubSwitch.reset();
	}
	HubShown = shown;
}

class AccountHubList final : public Ui::RpWidget {
public:
	AccountHubList(
		not_null<Ui::ElasticScroll*> scroll,
		not_null<Window::SessionController*> controller,
		std::optional<HubViewport> viewport,
		not_null<Ui::RpWidget*> parent,
		not_null<Ui::RpWidget*> header,
		Fn<void()> modeChanged)
	: Ui::RpWidget(scroll)
	, _controller(controller)
	, _scroll(scroll)
	, _query(viewport ? viewport->query : QString())
	, _initialViewport(std::move(viewport))
	, _selection(
		nullptr,
		controller,
		parent,
		header,
		[=](History *history) { return repaintCheck(history); },
		std::move(modeChanged)) {
		setMouseTracking(true);
		Ui::SetupSelectingScroll(this, [=](int pixels) {
			if (_pressed >= 0 && selecting()) {
				_scroll->scrollToY(std::max(0, _scroll->scrollTop() + pixels));
				updateDrag(mapFromGlobal(QCursor::pos()).y());
			}
		}, [=](QPoint global) {
			return (_pressed >= 0 && selecting())
				? Ui::SelectingScrollDelta(
					QRect(0, _scroll->scrollTop(), width(), _scroll->height()),
					mapFromGlobal(global).y())
				: 0;
		});
		watchAccounts();
		Core::App().domain().accountsChanges() | rpl::on_next([=] {
			watchAccounts();
		}, lifetime());
	}

	void setQuery(QString query) {
		query = query.trimmed();
		if (_query == query) {
			return;
		}
		clearSelection();
		_query = std::move(query);
		_initialViewport.reset();
		rebuild(false);
		_scroll->scrollToY(0);
	}

	[[nodiscard]] const QString &query() const { return _query; }

	void restoreInitialViewport() {
		if (!_initialViewport || _scroll->height() <= 0) {
			return;
		}
		restoreViewport(*base::take(_initialViewport));
	}

	void open(int index) {
		if (selecting() || index < 0 || index >= int(_rows.size())) {
			return;
		}
		const auto entry = _rows[index];
		const auto session = entry.session.get();
		const auto peer = session ? session->data().peerLoaded(entry.peerId) : nullptr;
		if (peer) {
			auto &window = _controller->window();
			if (session != &_controller->session()
				&& !Core::App().separateWindowFor(not_null(peer))
				&& !Core::App().separateWindowFor(not_null(&session->account()))) {
				PendingHubSwitch = HubSwitch{
					base::make_weak(&window),
					session->uniqueId(),
					captureViewport(),
				};
			}
			window.invokeForSessionController(&session->account(), peer,
				[=](not_null<Window::SessionController*> target) {
					if (const auto current = entry.session.get(); current && &target->session() == current) {
						target->showPeerHistory(peer);
					}
				});
		}
	}

	[[nodiscard]] bool selecting() const { return _selection.active(); }

	void clearSelection(anim::type animated = anim::type::normal) {
		_pressed = -1;
		_selection.clear(animated);
	}

	void showMenu() {
		if (selecting()) {
			_selection.showMenu();
		} else if (const auto index = currentIndex(); index >= 0) {
			const auto &entry = _rows[index];
			showRowMenu(index, mapToGlobal(QPoint(width() / 2,
				entry.top + entry.height / 2)));
		}
	}

	bool toggleChatByKey(Qt::KeyboardModifiers modifiers) {
		for (auto i = currentIndex(); i >= 0 && i < int(_rows.size()); ++i) {
			const auto history = historyAt(i);
			if (Dialogs::Selection::CanSelect(history)) {
				focusRow(i);
				_selection.toggle(rows(), history, _selection.contains(history)
					? Qt::NoModifier
					: modifiers);
				break;
			}
		}
		return true;
	}

	bool processKeyDispatch(QKeyEvent *event) {
		const auto key = event->key();
		if (key == Qt::Key_Space
			&& (selecting() || event->modifiers() == Qt::ShiftModifier)) {
			return event->isAutoRepeat() || toggleChatByKey(event->modifiers());
		}
		if (_rows.empty()) {
			return false;
		}
		const auto last = int(_rows.size()) - 1;
		const auto index = currentIndex();
		auto next = index;
		if (key == Qt::Key_Up || key == Qt::Key_Down) {
			next += (_hovered < 0) ? 0 : (key == Qt::Key_Up) ? -1 : 1;
		} else if (key == Qt::Key_Home || key == Qt::Key_End) {
			next = (key == Qt::Key_Home) ? 0 : last;
		} else if (key == Qt::Key_PageUp || key == Qt::Key_PageDown) {
			const auto delta = (key == Qt::Key_PageUp) ? -1 : 1;
			const auto y = _rows[index].top + delta * _scroll->height();
			next = indexAt(std::clamp(y, 0, _rows.back().top));
		} else {
			return false;
		}
		focusRow(std::clamp(next, 0, last));
		return true;
	}

	void submit() {
		if (selecting()) {
			toggleChatByKey(Qt::NoModifier);
		} else {
			open(std::max(0, _hovered));
		}
	}

protected:
	void paintEvent(QPaintEvent *event) override {
		auto p = QPainter(this);
		p.fillRect(event->rect(), st::dialogsBg);
		if (_rows.empty()) {
			p.setFont(st::normalFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(rect(), Qt::AlignTop | Qt::AlignHCenter, FeatureText(
				_query.isEmpty() ? u"No chats yet"_q : u"No results"_q,
				_query.isEmpty() ? u"Чаты ещё не загружены"_q : u"Ничего не найдено"_q));
			return;
		}
		for (auto i = std::max(0, indexAt(event->rect().top())); i != int(_rows.size()); ++i) {
			const auto &entry = _rows[i];
			if (entry.top > event->rect().bottom()) {
				break;
			}
			const auto row = ResolveRow(entry);
			if (!row) {
				continue;
			}
			const auto &rowStyle = Dialogs::Row::ComputeSt(row->entry(), FilterId());
			const auto active = _preview
				? (*_preview == entry.key())
				: (i == _hovered);
			const auto background = active ? st::dialogsBgOver : st::dialogsBg;
			p.fillRect(0, entry.top, width(), entry.height, background);
			p.save();
			p.translate(0, entry.top);
			Dialogs::Ui::RowPainter::Paint(p, row, nullptr, {
				.st = &rowStyle,
				.currentBg = background,
				.now = crl::now(),
				.width = width(),
				.selected = active,
				.paused = _controller->isGifPausedAtLeastFor(Window::GifPauseReason::Any),
				.displayUnreadInfo = true,
			});
			p.setRenderHint(QPainter::Antialiasing);
			p.setFont(st::normalFont);
			const auto number = QString::number(entry.accountNumber);
			const auto side = st::normalFont->height;
			const auto badge = style::rtlrect(rowStyle.padding.left(), entry.height - side - 3,
				qMax(side, st::normalFont->width(number) + 4), side, width());
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgActive);
			p.drawRoundedRect(badge, side / 2., side / 2.);
			p.setPen(st::windowFgActive);
			p.drawText(badge, Qt::AlignCenter, number);
			if (_selection.visible()) {
				_selection.paint(p, row->history(), width());
			}
			p.restore();
		}
	}

	void mousePressEvent(QMouseEvent *event) override {
		if (event->button() != Qt::LeftButton) {
			return;
		}
		event->accept();
		const auto index = indexAt(event->pos().y());
		if (event->modifiers() & Qt::AltModifier) {
			_pressed = -1;
			_selectionPress = false;
			if (const auto history = historyAt(index)) {
				const auto key = _rows[index].key();
				_controller->showChatPreview(
					{ history, FullMsgId() },
					crl::guard(this, [=](bool shown) {
						_preview = shown ? std::optional(key) : std::nullopt;
						update();
					}));
			}
			return;
		}
		_pressed = index;
		_selectionPress = selecting() || (event->modifiers() & Qt::ShiftModifier);
	}

	void mouseMoveEvent(QMouseEvent *event) override {
		const auto hovered = indexAt(event->pos().y());
		if (_hovered != hovered) {
			_hovered = hovered;
			setCursor(hovered >= 0 ? style::cur_pointer : style::cur_default);
			update();
		}
		if (event->buttons() & Qt::LeftButton) {
			updateDrag(event->pos().y());
		}
	}

	void mouseReleaseEvent(QMouseEvent *event) override {
		if (event->button() != Qt::LeftButton) {
			return;
		}
		const auto pressed = std::exchange(_pressed, -1);
		if (_selection.dragging()) {
			_selection.finishDrag();
		} else if (pressed >= 0 && pressed == indexAt(event->pos().y())) {
			if (_selectionPress) {
				_selection.toggle(rows(), historyAt(pressed), event->modifiers());
			} else {
				open(pressed);
			}
		}
	}

	void contextMenuEvent(QContextMenuEvent *event) override {
		event->accept();
		if (selecting()) {
			_selection.showMenu(event->globalPos());
		} else {
			showRowMenu(indexAt(event->pos().y()), event->globalPos());
		}
	}

	void leaveEventHook(QEvent *event) override {
		_hovered = -1;
		update();
		Ui::RpWidget::leaveEventHook(event);
	}

private:
	[[nodiscard]] HubViewport captureViewport() const {
		const auto top = _scroll->scrollTop();
		const auto index = indexAt(top);
		if (index < 0) {
			return { std::nullopt, 0, top, _query };
		}
		const auto &row = _rows[index];
		return { row.key(), top - row.top, top, _query };
	}

	void restoreViewport(const HubViewport &viewport) {
		auto top = viewport.top;
		if (viewport.anchor) {
			const auto row = std::ranges::find(_rows, *viewport.anchor, &HubRow::key);
			if (row != end(_rows)) {
				top = row->top + std::clamp(viewport.offset, 0, row->height - 1);
			}
		}
		_scroll->scrollToY(top);
	}

	[[nodiscard]] History *historyAt(int index) const {
		if (!base::in_range(index, 0, _rows.size())) {
			return nullptr;
		}
		const auto row = ResolveRow(_rows[index]);
		return row ? row->history() : nullptr;
	}

	[[nodiscard]] int indexOf(History *history) const {
		const auto i = _indices.find(history);
		return (i == _indices.end()) ? -1 : i->second;
	}

	[[nodiscard]] Dialogs::Selection::Rows rows() const {
		return {
			.count = int(_rows.size()),
			.at = [=](int index) { return historyAt(index); },
			.index = [=](History *history) { return indexOf(history); },
		};
	}

	[[nodiscard]] int currentIndex() const {
		return _rows.empty() ? -1 : (_hovered >= 0) ? _hovered
			: std::max(0, indexAt(_scroll->scrollTop()));
	}

	void focusRow(int index) {
		const auto &row = _rows[index];
		_hovered = index;
		_scroll->scrollToY(row.top, row.top + row.height);
		update();
	}

	bool repaintCheck(History *history) {
		if (!history) {
			update();
			return true;
		}
		const auto index = indexOf(history);
		if (index < 0) {
			return false;
		}
		const auto &entry = _rows[index];
		const auto top = _scroll->scrollTop();
		if (entry.top + entry.height <= top || entry.top >= top + _scroll->height()) {
			return false;
		}
		update(0, entry.top, width(), entry.height);
		return true;
	}

	void updateDrag(int y) {
		if (selecting() && _selectionPress && _pressed >= 0 && !_rows.empty()) {
			const auto index = indexAt(std::clamp(y, 0, _rows.back().top));
			_selection.updateDrag(rows(), _pressed, index);
		}
	}

	void showRowMenu(int index, QPoint position) {
		const auto history = historyAt(index);
		if (!history) {
			return;
		}
		_menu = base::make_unique_q<Ui::PopupMenu>(this, st::popupMenuExpandedSeparator);
		const auto addAction = Ui::Menu::CreateAddActionCallback(_menu);
		if (Dialogs::Selection::CanSelect(history)) {
			addAction(tr::lng_dialogs_select(tr::now), [=] {
				if (indexOf(history) >= 0 && !selecting()) {
					_selection.toggle(rows(), history);
				}
			}, &st::menuIconSelect);
		}
		Window::FillAccountHubEntryMenu(_controller, history, addAction);
		_menu->popup(position);
	}

	void watchAccounts() {
		clearSelection(anim::type::instant);
		_accounts.destroy();
		_menu = nullptr;
		for (const auto account : Core::App().domain().orderedAccounts()) {
			account->sessionChanges() | rpl::on_next([=] {
				clearSelection(anim::type::instant);
				_menu = nullptr;
				Ui::PostponeCall(this, [=] { watchAccounts(); });
			}, _accounts);
			if (const auto session = account->maybeSession()) {
				rpl::merge(
					session->data().chatsListChanges() | rpl::to_empty,
					session->data().chatListEntryRefreshes() | rpl::to_empty
				) | rpl::on_next([=] { scheduleRebuild(); }, _accounts);
				RequestPendingChats(*session);
			}
		}
		rebuild();
	}

	void scheduleRebuild() {
		if (_rebuildScheduled) {
			return;
		}
		_rebuildScheduled = true;
		Ui::PostponeCall(this, [=] {
			_rebuildScheduled = false;
			rebuild();
		});
	}

	void rebuild(bool keepViewport = true) {
		const auto viewport = (keepViewport && !_initialViewport && !_rows.empty())
			? std::optional(captureViewport())
			: std::nullopt;
		const auto hovered = historyAt(_hovered);
		const auto pressed = historyAt(_pressed);
		auto previous = std::move(_indices);
		_indices.clear();
		_rows.clear();
		auto accountNumber = 0;
		for (const auto account : Core::App().domain().orderedAccounts()) {
			const auto session = account->maybeSession();
			if (!session) {
				continue;
			}
			++accountNumber;
			const auto append = [&](not_null<Dialogs::MainList*> list) {
				for (const auto row : *list->indexed()) {
					const auto history = row->history();
					if (!history) {
						continue;
					}
					const auto peer = history->peer;
					const auto name = peer->isSelf() ? tr::lng_saved_messages(tr::now) : peer->name();
					if (_query.isEmpty() || name.contains(_query, Qt::CaseInsensitive)
							|| peer->username().contains(_query, Qt::CaseInsensitive)) {
						_rows.push_back({ base::make_weak(session),
							session->uniqueId(), peer->id, history->chatListTimeId(),
							accountNumber, 0, Dialogs::Row::ComputeSt(row->entry(), FilterId()).height,
							history->isPinnedDialog(FilterId()) });
					}
				}
			};
			append(session->data().chatsList());
			if (const auto archive = session->data().folderLoaded(Data::Folder::kId)) {
				append(archive->chatsList());
			}
		}
		std::ranges::stable_sort(_rows, std::greater<>(), [](const HubRow &entry) {
			return std::pair(entry.pinned, entry.time);
		});
		auto height = 0;
		for (auto &entry : _rows) {
			entry.top = height;
			height += entry.height;
		}
		_indices.reserve(_rows.size());
		for (auto i = 0; i != int(_rows.size()); ++i) {
			if (const auto history = historyAt(i)) {
				_indices.emplace(history, i);
			}
		}
		_hovered = indexOf(hovered);
		_pressed = indexOf(pressed);
		if (_selection.dragging() && previous != _indices) {
			_selection.cancelDrag();
			_pressed = -1;
		}
		if (_selection.visible()) {
			for (const auto &[history, index] : previous) {
				if (indexOf(history) < 0) {
					_selection.remove(history);
				}
			}
		}
		resize(width(), qMax(height, st::dialogsRowHeight));
		if (viewport) {
			restoreViewport(*viewport);
		}
		update();
	}

	[[nodiscard]] int indexAt(int y) const {
		if (_rows.empty() || y < 0 || y >= _rows.back().top + _rows.back().height) {
			return -1;
		}
		const auto next = std::ranges::upper_bound(_rows, y, std::less<>(), &HubRow::top);
		return int(next - _rows.begin()) - 1;
	}

	not_null<Window::SessionController*> _controller;
	not_null<Ui::ElasticScroll*> _scroll;
	std::vector<HubRow> _rows;
	QString _query;
	std::optional<HubViewport> _initialViewport;
	rpl::lifetime _accounts;
	base::unique_qptr<Ui::PopupMenu> _menu;
	std::unordered_map<History*, int> _indices;
	Dialogs::Selection _selection;
	std::optional<HubKey> _preview;
	int _pressed = -1;
	bool _selectionPress = false;
	int _hovered = -1;
	bool _rebuildScheduled = false;
};

AccountHub::AccountHub(
	not_null<Ui::RpWidget*> parent,
	not_null<Ui::RpWidget*> header,
	not_null<Window::SessionController*> controller,
	Fn<void()> modeChanged)
: Ui::RpWidget(parent)
, _scroll(Ui::CreateChild<Ui::ElasticScroll>(this)) {
	_list = _scroll->setOwnedWidget(object_ptr<AccountHubList>(
		_scroll,
		controller,
		TakeHubViewport(controller),
		parent,
		header,
		std::move(modeChanged))).data();
	_scroll->scrollTopChanges() | rpl::on_next([=](int top) {
		if (top + _scroll->height() < _scroll->scrollTopMax()) {
			return;
		}
		for (const auto account : Core::App().domain().orderedAccounts()) {
			if (const auto session = account->maybeSession()) {
				RequestPendingChats(*session);
			}
		}
	}, lifetime());
}

void AccountHub::setQuery(QString query) {
	_list->setQuery(std::move(query));
}

QString AccountHub::query() const {
	return _list->query();
}

void AccountHub::submit() {
	_list->submit();
}

bool AccountHub::selecting() const {
	return _list->selecting();
}

void AccountHub::clearSelection() {
	_list->clearSelection();
}

void AccountHub::showMenu() {
	_list->showMenu();
}

bool AccountHub::toggleChatByKey(Qt::KeyboardModifiers modifiers) {
	return _list->toggleChatByKey(modifiers);
}

bool AccountHub::processKeyDispatch(QKeyEvent *event) {
	return _list->processKeyDispatch(event);
}

void AccountHub::resizeEvent(QResizeEvent *event) {
	_scroll->setGeometry(rect());
	_list->resize(width(), _list->height());
	_list->restoreInitialViewport();
	Ui::RpWidget::resizeEvent(event);
}

} // namespace XGram
