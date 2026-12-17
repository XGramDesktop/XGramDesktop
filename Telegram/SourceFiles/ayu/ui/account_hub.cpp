#include "ayu/ui/account_hub.h"

#include "ayu/ui/batch_actions.h"
#include "ayu/ui/xgram_feature_text.h"
#include "apiwrap.h"
#include "base/timer.h"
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
#include <QtWidgets/QApplication>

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
		std::optional<HubViewport> viewport)
	: Ui::RpWidget(scroll)
	, _controller(controller)
	, _scroll(scroll)
	, _query(viewport ? viewport->query : QString())
	, _initialViewport(std::move(viewport)) {
		setMouseTracking(true);
		new SelectionDrag(
			this,
			[=](QPoint position) -> uint64 {
				const auto point = mapFromGlobal(position);
				const auto index = visibleRegion().contains(point)
					? indexAt(point.y())
					: -1;
				return index < 0 ? 0 : _rowTokenBase + index;
			},
			[=] { return _selecting.current(); },
			[=](uint64 token) {
				const auto index = token - _rowTokenBase;
				return index < _rows.size() && _selection.contains(_rows[index].key());
			},
			[=](uint64 token, bool checked) {
				const auto index = token - _rowTokenBase;
				if (index < _rows.size()) {
					check(_rows[index], checked);
				}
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
		if (_selecting.current() || index < 0 || index >= int(_rows.size())) {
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

	[[nodiscard]] bool selecting() const { return _selecting.current(); }
	[[nodiscard]] int selectedCount() const { return _selectedCount.current(); }
	[[nodiscard]] auto selectingValue() const { return _selecting.value(); }
	[[nodiscard]] auto selectedCountValue() const { return _selectedCount.value(); }

	void clearSelection() {
		if (!_selecting.current()) {
			return;
		}
		_selection.clear();
		_fades.clear();
		_selectedCount = 0;
		_selecting = false;
		_slide.start([=] { update(); }, _slide.value(1.), 0.,
			crl::time(155), anim::easeOutCubic);
	}

	void apply(ChatAction action) {
		auto targets = std::vector<ChatTarget>();
		targets.reserve(_selection.size());
		for (const auto &[key, target] : _selection) {
			targets.push_back(target);
		}
		ApplyChatAction(_controller, action, std::move(targets),
			crl::guard(this, [=] { clearSelection(); }));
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
		const auto shown = _slide.value(_selecting.current() ? 1. : 0.);
		const auto offset = ChatSelectionOffset(shown);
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
			const auto chosen = _selection.contains(entry.key());
			const auto active = _selecting.current() ? chosen : (i == _hovered);
			const auto background = active ? st::dialogsBgOver : st::dialogsBg;
			p.fillRect(0, entry.top, width(), entry.height, background);
			p.save();
			p.translate(rtl() ? 0 : offset, entry.top);
			Dialogs::Ui::RowPainter::Paint(p, row, nullptr, {
				.st = &rowStyle,
				.currentBg = background,
				.now = crl::now(),
				.width = width() - offset,
				.selected = active,
				.paused = _controller->isGifPausedAtLeastFor(Window::GifPauseReason::Any),
				.displayUnreadInfo = true,
			});
			p.setRenderHint(QPainter::Antialiasing);
			p.setFont(st::normalFont);
			const auto number = QString::number(entry.accountNumber);
			const auto side = st::normalFont->height;
			const auto badge = style::rtlrect(2 * side, entry.height - side - 3,
				qMax(side, st::normalFont->width(number) + 4), side, width() - offset);
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgActive);
			p.drawRoundedRect(badge, side / 2., side / 2.);
			p.setPen(st::windowFgActive);
			p.drawText(badge, Qt::AlignCenter, number);
			p.restore();
			if (shown > 0.) {
				const auto fade = _fades.find(entry.key());
				const auto value = chosen ? 1. : 0.;
				const auto checked = (fade == end(_fades))
					? value
					: fade->second->value(value);
				p.save();
				p.translate(0, entry.top);
				PaintChatSelectionCheck(p, width(), entry.height, offset, shown, checked);
				p.restore();
			}
		}
	}

	void mousePressEvent(QMouseEvent *event) override {
		if (event->button() != Qt::LeftButton || _selecting.current()) {
			return;
		}
		const auto index = indexAt(event->pos().y());
		if (index < 0) {
			return;
		}
		const auto initial = event->globalPos();
		const auto entry = _rows[index];
		_selectionHold.setCallback([=] {
			if ((QApplication::mouseButtons() & Qt::LeftButton)
				&& (initial - QCursor::pos()).manhattanLength()
					< QApplication::startDragDistance()) {
				const auto line = indexAt(mapFromGlobal(initial).y());
				if (line >= 0 && _rows[line].key() == entry.key()) {
					startSelection(entry);
				}
			}
		});
		_selectionHold.callOnce(500);
		event->accept();
	}

	void mouseMoveEvent(QMouseEvent *event) override {
		const auto hovered = indexAt(event->pos().y());
		if (_hovered != hovered) {
			_hovered = hovered;
			setCursor(hovered >= 0 ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void mouseReleaseEvent(QMouseEvent *event) override {
		_selectionHold.cancel();
		if (event->button() == Qt::LeftButton) {
			open(indexAt(event->pos().y()));
		}
	}

	void contextMenuEvent(QContextMenuEvent *event) override {
		_selectionHold.cancel();
		if (_selecting.current()) {
			event->accept();
			return;
		}
		const auto index = indexAt(event->pos().y());
		const auto row = (index >= 0) ? ResolveRow(_rows[index]) : nullptr;
		const auto history = row ? row->history() : nullptr;
		if (!history) {
			return;
		}
		const auto entry = _rows[index];
		const auto position = event->globalPos();
		event->accept();
		_menu = base::make_unique_q<Ui::PopupMenu>(this, st::popupMenuExpandedSeparator);
		const auto addAction = Ui::Menu::CreateAddActionCallback(_menu);
		addAction(FeatureText(u"Select chats"_q, u"Выбрать чаты"_q),
			[=] { startSelection(entry); }, &st::menuIconSelect);
		Window::FillAccountHubEntryMenu(_controller, history, addAction);
		_menu->popup(position);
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

	void startSelection(const HubRow &entry) {
		if (!entry.session) {
			return;
		}
		const auto from = _slide.value(_selecting.current() ? 1. : 0.);
		_selecting = true;
		check(entry, true);
		_slide.start([=] { update(); }, from, 1., crl::time(190), anim::easeOutCubic);
	}

	void check(const HubRow &entry, bool checked) {
		const auto key = entry.key();
		const auto changed = checked
			? _selection.emplace(key, ChatTarget{ entry.session, entry.peerId.value }).second
			: _selection.remove(key);
		if (!changed) {
			return;
		}
		auto &fade = _fades[key];
		if (!fade) {
			fade = std::make_unique<Ui::Animations::Simple>();
		}
		fade->start([=] { update(); }, fade->value(checked ? 0. : 1.),
			checked ? 1. : 0., crl::time(155), anim::easeOutCubic);
		_selectedCount = int(_selection.size());
	}

	void watchAccounts() {
		_accounts.destroy();
		_menu = nullptr;
		for (const auto account : Core::App().domain().orderedAccounts()) {
			account->sessionChanges() | rpl::on_next([=] {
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
		_rowTokenBase += _rows.size() + 1;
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
		_hovered = -1;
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
	base::Timer _selectionHold;
	Ui::Animations::Simple _slide;
	rpl::variable<bool> _selecting = false;
	rpl::variable<int> _selectedCount = 0;
	base::flat_map<HubKey, ChatTarget> _selection;
	base::flat_map<HubKey, std::unique_ptr<Ui::Animations::Simple>> _fades;
	uint64 _rowTokenBase = 1;
	int _hovered = -1;
	bool _rebuildScheduled = false;
};

AccountHub::AccountHub(QWidget *parent, not_null<Window::SessionController*> controller)
: Ui::RpWidget(parent)
, _scroll(Ui::CreateChild<Ui::ElasticScroll>(this)) {
	_list = _scroll->setOwnedWidget(object_ptr<AccountHubList>(
		_scroll, controller, TakeHubViewport(controller))).data();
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

void AccountHub::openFirst() {
	_list->open(0);
}

bool AccountHub::selecting() const {
	return _list->selecting();
}

int AccountHub::selectedCount() const {
	return _list->selectedCount();
}

rpl::producer<bool> AccountHub::selectingValue() const {
	return _list->selectingValue();
}

rpl::producer<int> AccountHub::selectedCountValue() const {
	return _list->selectedCountValue();
}

void AccountHub::clearSelection() {
	_list->clearSelection();
}

void AccountHub::applyChatAction(ChatAction action) {
	_list->apply(action);
}

void AccountHub::resizeEvent(QResizeEvent *event) {
	_scroll->setGeometry(rect());
	_list->resize(width(), _list->height());
	_list->restoreInitialViewport();
	Ui::RpWidget::resizeEvent(event);
}

} // namespace XGram
