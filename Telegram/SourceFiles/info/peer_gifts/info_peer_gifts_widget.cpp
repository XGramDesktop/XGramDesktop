/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/peer_gifts/info_peer_gifts_widget.h"

#include "api/api_credits.h"
#include "api/api_hash.h"
#include "api/api_premium.h"
#include "apiwrap.h"
#include "ayu/ui/xgram_feature_text.h"
#include "base/event_filter.h"
#include "base/timer.h"
#include "boxes/share_box.h"
#include "boxes/star_gift_box.h"
#include "core/ui_integration.h"
#include "data/components/recent_shared_media_gifts.h"
#include "data/stickers/data_custom_emoji.h"
#include "data/data_credits.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "info/peer_gifts/info_peer_gifts_collections.h"
#include "info/peer_gifts/info_peer_gifts_common.h"
#include "info/peer_gifts/info_peer_gifts_filters.h"
#include "info/peer_gifts/info_peer_gifts_selection.h"
#include "info/info_controller.h"
#include "info/info_memento.h"
#include "lang/lang_keys.h"
#include "main/main_app_config.h"
#include "main/main_session.h"
#include "mtproto/sender.h"
#include "settings/settings_common.h"
#include "settings/settings_credits_graphics.h"
#include "ui/boxes/confirm_box.h"
#include "ui/controls/sub_tabs.h"
#include "ui/effects/animations.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/box_content_divider.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/ui_utility.h"
#include "window/window_session_controller.h"

#include "styles/style_credits.h" // giftBoxPadding
#include "styles/style_info.h"
#include "styles/style_layers.h" // boxRadius
#include "styles/style_media_player.h" // mediaPlayerMenuCheck
#include "styles/style_menu_icons.h"

#include <QtCore/QRegularExpression>
#include <QtGui/QClipboard>
#include <QtGui/QKeyEvent>
#include <QtGui/QShortcut>
#include <QtWidgets/QApplication>

namespace Info::PeerGifts {
namespace {

constexpr auto kPreloadPages = 2;
constexpr auto kPerPage = 50;
constexpr auto kSearchPageSize = 100;
constexpr auto kSearchDelay = crl::time(320);
constexpr auto kSearchPageDelay = crl::time(150);
constexpr auto kScrollFactor = 0.05;
constexpr auto kPreloadButtonRows = 2;

using GiftKey = std::pair<Data::SavedStarGiftId, QString>;

enum class GiftField {
	All,
	Title,
	Model,
	Backdrop,
	Pattern,
};

struct GiftQuery {
	QStringList words;
	QString number;
	GiftField field = GiftField::All;

	[[nodiscard]] bool active() const {
		return !words.isEmpty() || !number.isEmpty();
	}
};

[[nodiscard]] QString GiftSearchText(const QString &value) {
	auto result = QString();
	result.reserve(value.size());
	for (const auto ch : value) {
		if (ch.isLetterOrNumber()) {
			result += ch.toCaseFolded();
		}
	}
	return result;
}

[[nodiscard]] GiftQuery ParseGiftQuery(QString text, GiftField field) {
	static const auto link = QRegularExpression(
		u"^(?:https?://)?(?:www\\.)?(?:t\\.me|telegram\\.me)/nft/"_q,
		QRegularExpression::CaseInsensitiveOption);
	static const auto serial = QRegularExpression(
		u"(?:[#№]\\s*|(?:^|[-\\s])(?=\\d+\\s*$))(\\d+)\\b"_q);
	static const auto split = QRegularExpression(u"\\s+"_q);
	text = text.trimmed();
	if (text.contains(link)) {
		text = text.remove(link).section('?', 0, 0).section('#', 0, 0);
		if (text.endsWith('/')) {
			text.chop(1);
		}
	}
	auto result = GiftQuery{ .field = field };
	const auto match = serial.match(text);
	if (match.hasMatch()) {
		result.number = match.captured(1);
		text.remove(match.capturedStart(), match.capturedLength());
	}
	for (const auto &part : text.split(split, Qt::SkipEmptyParts)) {
		if (auto word = GiftSearchText(part); !word.isEmpty()) {
			result.words.push_back(std::move(word));
		}
	}
	return result;
}

[[nodiscard]] bool MatchesGift(
		const Data::SavedStarGift &gift,
		const GiftQuery &query) {
	const auto &info = gift.info;
	const auto &unique = info.unique;
	if (!query.number.isEmpty()) {
		const auto number = unique ? unique->number : gift.giftNum;
		if (number <= 0 || QString::number(number) != query.number) {
			return false;
		}
	}
	if (query.words.isEmpty()) {
		return true;
	}
	const auto field = query.field;
	auto text = QString();
	const auto add = [&](const QString &value) {
		if (!value.isEmpty()) {
			text += GiftSearchText(value) + ' ';
		}
	};
	if (field == GiftField::All || field == GiftField::Title) {
		add(info.resellTitle);
		add(info.auctionSlug);
		if (unique) {
			add(unique->title);
			add(unique->slug.section('-', 0, 0));
		}
	}
	if (unique) {
		if (field == GiftField::All || field == GiftField::Model) {
			add(unique->model.name);
		}
		if (field == GiftField::All || field == GiftField::Backdrop) {
			add(unique->backdrop.name);
		}
		if (field == GiftField::All || field == GiftField::Pattern) {
			add(unique->pattern.name);
		}
	}
	return ranges::all_of(query.words, [&](const QString &word) {
		return text.contains(word);
	});
}

[[nodiscard]] GiftKey KeyForGift(const Data::SavedStarGift &gift) {
	return { gift.manageId, gift.info.unique ? gift.info.unique->slug : QString() };
}

struct GiftVisibilityBatch {
	not_null<PeerData*> peer;
	std::shared_ptr<ChatHelpers::Show> show;
	std::vector<Data::SavedStarGiftId> ids;
	base::flat_set<Data::SavedStarGiftId> remaining;
	bool save = false;
	int processed = 0;
	Fn<void(bool)> progress;
};

void SendNextGift(const std::shared_ptr<GiftVisibilityBatch> &batch) {
	const auto finish = [=](bool flood) {
		const auto total = int(batch->ids.size());
		const auto changed = total - int(batch->remaining.size());
		auto text = (batch->save
			? XGram::FeatureText(
				u"Shown %1 of %2 gifts."_q,
				u"Показано %1 из %2."_q)
			: XGram::FeatureText(
				u"Hidden %1 of %2 gifts."_q,
				u"Скрыто %1 из %2."_q)
		).arg(changed).arg(total);
		if (flood) {
			text += ' ' + tr::lng_flood_error(tr::now);
		}
		batch->progress(true);
		batch->show->showToast(text);
	};
	if (batch->processed == batch->ids.size()
		|| !batch->peer->canManageGifts()) {
		finish(false);
		return;
	}
	batch->progress(false);
	const auto id = batch->ids[batch->processed];
	Api::SetStarGiftSaved(&batch->peer->session(), id, batch->save, [=] {
		batch->remaining.remove(id);
		++batch->processed;
		SendNextGift(batch);
	}, [=](const MTP::Error &error) {
		if (MTP::IsFloodError(error)) {
			finish(true);
			return;
		}
		++batch->processed;
		SendNextGift(batch);
	});
}

[[nodiscard]] GiftDescriptor DescriptorForGift(
		not_null<PeerData*> to,
		const Data::SavedStarGift &gift) {
	const auto unique = (gift.info.unique != nullptr);
	auto sender = unique
		? nullptr
		: ((gift.anonymous || !gift.fromId)
			? nullptr
			: to->owner().peer(gift.fromId).get());
	if (unique
		&& !gift.message.empty()
		&& !gift.anonymous
		&& gift.fromId) {
		const auto loaded = to->owner().peerLoaded(gift.fromId);
		sender = (loaded && !loaded->isServiceUser()) ? loaded : nullptr;
	}
	return GiftTypeStars{
		.info = gift.info,
		.from = sender,
		.date = gift.date,
		.userpic = unique ? (sender != nullptr) : true,
		.pinned = gift.pinned,
		.hidden = gift.hidden,
		.mine = to->isSelf(),
	};
}

[[nodiscard]] Data::GiftCollection FromTL(
		not_null<Main::Session*> session,
		const MTPStarGiftCollection &collection) {
	const auto &data = collection.data();
	return {
		.id = data.vcollection_id().v,
		.count = data.vgifts_count().v,
		.title = qs(data.vtitle()),
		.icon = (data.vicon()
			? session->data().processDocument(*data.vicon()).get()
			: nullptr),
		.hash = data.vhash().v,
	};
}

[[nodiscard]] std::vector<Data::GiftCollection> FromTL(
		not_null<Main::Session*> session,
		const MTPDpayments_starGiftCollections &data) {
	auto result = std::vector<Data::GiftCollection>();

	const auto &list = data.vcollections().v;
	result.reserve(list.size());
	for (const auto &collection : list) {
		result.push_back(FromTL(session, collection));
	}
	return result;
}

} // namespace

class InnerWidget final : public Ui::BoxContentDivider {
public:
	InnerWidget(
		QWidget *parent,
		not_null<Window::SessionController*> window,
		not_null<PeerData*> peer,
		rpl::producer<Descriptor> descriptor,
		Ui::ScrollArea *scroll = nullptr);

	[[nodiscard]] not_null<PeerData*> peer() const {
		return _peer;
	}
	[[nodiscard]] rpl::producer<bool> notifyEnabled() const {
		return _notifyEnabled.events();
	}
	[[nodiscard]] rpl::producer<Descriptor> descriptorChanges() const {
		return _descriptorChanges.events();
	}
	[[nodiscard]] rpl::producer<> scrollToTop() const {
		return _scrollToTop.events();
	}

	[[nodiscard]] rpl::producer<Data::GiftsUpdate> changes() const {
		return _collectionChanges.value();
	}

	[[nodiscard]] rpl::producer<bool> collectionEmptyValue() const {
		return _collectionEmpty.value();
	}

	void setScrollRequest(Fn<void(int, int)> request) {
		_scrollRequest = std::move(request);
	}
	void reloadCollection(int id);
	void editCollectionGifts(int id);
	void shareCollectionLink(const QString &username, int id);
	void editCollectionName(int id);
	void confirmDeleteCollection(int id);
	void collectionAdded(MTPStarGiftCollection result);
	void fillMenu(const Ui::Menu::MenuCallback &addAction);
	void reorderCollections(const Ui::SubTabs::ReorderUpdate &update);
	void reorderCollectionsLocally(const Ui::SubTabs::ReorderUpdate &update);
	void flushCollectionReorder();

	void saveState(not_null<Memento*> memento);
	void restoreState(not_null<Memento*> memento);

private:
	struct Entry {
		Data::SavedStarGift gift;
		GiftDescriptor descriptor;
	};
	struct Entries {
		std::vector<Entry> list;
		std::optional<Filter> filter;
		QString offset;
		int total = 0;
		int checked = 0;
		bool allLoaded = false;
	};
	struct View {
		std::unique_ptr<GiftButton> button;
		Data::SavedStarGiftId manageId;
		uint64 giftId = 0;
		int index = 0;
	};
	struct DragState {
		bool enabled = false;
		int index = -1;
		int lastSelected = -1;
		QPoint point;
		QPoint startPos;
	};
	struct ShiftAnimation {
		Ui::Animations::Simple xAnimation;
		Ui::Animations::Simple yAnimation;
		int shift = 0;
	};

public:
	InnerWidget(
		QWidget *parent,
		not_null<Window::SessionController*> window,
		not_null<PeerData*> peer,
		rpl::producer<Descriptor> descriptor,
		Ui::ScrollArea *scroll,
		int addingToCollectionId,
		Entries all);

private:
	void visibleTopBottomUpdated(
		int visibleTop,
		int visibleBottom) override;
	bool eventHook(QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;

	void subscribeToUpdates();
	void applyUpdateTo(Entries &entries, const Data::GiftUpdate &update);
	void switchTo(int collectionId);
	void setupSearch();
	[[nodiscard]] bool searching() const;
	void showPicker(GiftFacet facet);
	void updatePicker(size_t from);
	void refreshChips();
	void resetFilters();
	void showFilters();
	void setSearchField(GiftField field);
	void applySearch();
	void refreshMatches(size_t from = 0);
	void refreshSearchStatus();
	void scheduleSearch(crl::time delay);
	void stopSearchPage();
	void fillGiftTypes(const Ui::Menu::MenuCallback &addAction);
	void loadCollections();
	void loadMore();
	void loaded(const MTPpayments_SavedStarGifts &result);
	void markInCollection(const Data::SavedStarGift &gift);
	void refreshButtons();
	void validateButtons();
	[[nodiscard]] std::unique_ptr<GiftButton> createGiftButton();
	void showGift(int index);
	void showMenuFor(not_null<GiftButton*> button, QPoint point);
	void showMenuForCollection(int id);
	void refreshAbout();
	void refreshCollectionsTabs();

	[[nodiscard]] bool selectingGifts() const;
	[[nodiscard]] bool canSelectGift(const Data::SavedStarGift &gift) const;
	[[nodiscard]] bool canToggleGift(const Data::SavedStarGift &gift) const;
	void updateGiftStroke(QPoint global);
	void endGiftStroke();
	void shareSelectedGifts(bool copy);
	void setupGiftSelection();
	void startGiftSelection(GiftKey key = {});
	void cancelGiftSelection();
	void selectGift(const GiftKey &key, bool selected);
	void updateSelectionBar();
	void positionSelectionBar();
	void applyGiftVisibility(bool save);

	void updateSelected();
	int giftFromGlobalPos(const QPoint &p) const;
	[[nodiscard]] QPoint posFromIndex(int index) const;
	[[nodiscard]] bool isDraggedAnimating() const;
	void requestReorder(int fromIndex, int toIndex);

	void collectionRenamed(int id, QString name);
	void collectionRemoved(int id);
	void removeGiftFromCollection(
		Data::SavedStarGiftId giftId,
		int collectionId);
	void addGiftToCollection(
		Data::SavedStarGiftId giftId,
		int collectionId);
	void fillCollectionsMenu(
		not_null<Ui::PopupMenu*> menu,
		const Data::SavedStarGift &gift);

	void markPinned(std::vector<Entry>::iterator i);
	void markUnpinned(std::vector<Entry>::iterator i);

	int resizeGetHeight(int width) override;

	[[nodiscard]] auto pinnedSavedGifts()
		-> Fn<std::vector<Data::CreditsHistoryEntry>()>;

	const not_null<Window::SessionController*> _window;
	const not_null<PeerData*> _peer;
	Ui::ScrollArea * const _scroll;
	const int _addingToCollectionId = 0;
	const GiftButtonMode _mode;

	rpl::variable<Descriptor> _descriptor;
	Delegate _delegate;
	std::unique_ptr<Ui::SubTabs> _collectionsTabs;
	std::unique_ptr<Ui::RpWidget> _about;
	rpl::event_stream<> _scrollToTop;
	rpl::variable<bool> _collectionEmpty;
	bool _pendingCollectionReorder = false;

	std::vector<Data::GiftCollection> _collections;

	Entries _all;
	std::map<int, Entries> _perCollection;
	not_null<Entries*> _entries;
	not_null<std::vector<Entry>*> _list;
	std::vector<Entry> _matches;
	GiftQuery _query;
	GiftFilters _giftFilters;
	std::array<Ui::RoundButton*, kGiftFacets.size()> _chips = {};
	std::shared_ptr<GiftPickerData> _picker;
	Ui::VerticalLayout *_searchBar = nullptr;
	Ui::InputField *_searchField = nullptr;
	Ui::IconButton *_filters = nullptr;
	Ui::FlatLabel *_searchStatus = nullptr;
	int _gridTop = 0;
	bool _searchPaused = false;
	bool _searchFailed = false;
	bool _searchPage = false;
	base::Timer _searchTimer;
	rpl::variable<Data::GiftsUpdate> _collectionChanges;
	base::flat_set<Data::SavedStarGiftId> _inCollection;

	MTP::Sender _api;
	mtpRequestId _loadMoreRequestId = 0;
	Fn<void()> _collectionsLoadedCallback;
	bool _collectionsLoaded = false;

	rpl::event_stream<Descriptor> _descriptorChanges;
	rpl::event_stream<bool> _notifyEnabled;
	std::vector<View> _views;
	std::unique_ptr<View> _draggedView;
	int _viewsForWidth = 0;
	int _viewsFromRow = 0;
	int _viewsTillRow = 0;

	QSize _singleMin;
	QSize _single;
	int _perRow = 0;
	int _visibleFrom = 0;
	int _visibleTill = 0;

	std::optional<GiftSelectionStroke> _stroke;
	Fn<void(int, int)> _scrollRequest;
	Ui::RpWidget *_selectionBar = nullptr;
	Ui::IconButton *_showSelected = nullptr;
	Ui::IconButton *_hideSelected = nullptr;
	Ui::IconButton *_shareSelected = nullptr;
	Ui::IconButton *_copySelected = nullptr;
	Ui::IconButton *_cancelSelection = nullptr;
	base::flat_set<GiftKey> _selectedGifts;
	std::shared_ptr<GiftVisibilityBatch> _batch;

	DragState _dragging;
	base::flat_map<int, ShiftAnimation> _shiftAnimations;
	int _selected = -1;
	int _pressedIndex = -1;

	Ui::Animations::Basic _scrollAnimation;
	base::unique_qptr<Ui::PopupMenu> _menu;

protected:
	void focusOutEvent(QFocusEvent *e) override;

private:
	void cancelDragging();
	void updateScrollCallback();
	void checkForScrollAnimation();
	[[nodiscard]] int deltaFromEdge();

};

InnerWidget::InnerWidget(
	QWidget *parent,
	not_null<Window::SessionController*> window,
	not_null<PeerData*> peer,
	rpl::producer<Descriptor> descriptor,
	Ui::ScrollArea *scroll)
: InnerWidget(
	parent,
	window,
	peer,
	std::move(descriptor),
	scroll,
	0,
	{ .total = peer->peerGiftsCount() }) {
}

InnerWidget::InnerWidget(
	QWidget *parent,
	not_null<Window::SessionController*> window,
	not_null<PeerData*> peer,
	rpl::producer<Descriptor> descriptor,
	Ui::ScrollArea *scroll,
	int addingToCollectionId,
	Entries all)
: BoxContentDivider(parent)
, _window(window)
, _peer(peer)
, _scroll(scroll)
, _addingToCollectionId(addingToCollectionId)
, _mode(_addingToCollectionId
	? GiftButtonMode::Selection
	: GiftButtonMode::Minimal)
, _descriptor(std::move(descriptor))
, _delegate(&_window->session(), _mode)
, _all(std::move(all))
, _entries(&_all)
, _list(&_entries->list)
, _collectionChanges(Data::GiftsUpdate{
	.peer = _peer,
	.collectionId = addingToCollectionId,
})
, _api(&_peer->session().mtp())
, _scrollAnimation([=] { updateScrollCallback(); }) {
	_singleMin = _delegate.buttonSize();

	if (!_addingToCollectionId) {
		setupSearch();
		setupGiftSelection();
	}
	if (peer->canManageGifts()) {
		subscribeToUpdates();
	}

	for (const auto &entry : _all.list) {
		markInCollection(entry.gift);
	}

	loadCollections();

	_window->session().data().giftsUpdates(
	) | rpl::on_next([=](const Data::GiftsUpdate &update) {
		if (update.peer != _peer) {
			return;
		}
		const auto added = base::flat_set<Data::SavedStarGiftId>{
			begin(update.added),
			end(update.added)
		};
		const auto removed = base::flat_set<Data::SavedStarGiftId>{
			begin(update.removed),
			end(update.removed)
		};
		const auto id = update.collectionId;
		const auto process = [&](Entries &entries) {
			for (auto &entry : entries.list) {
				if (added.contains(entry.gift.manageId)) {
					entry.gift.collectionIds.push_back(id);
				} else if (removed.contains(entry.gift.manageId)) {
					entry.gift.collectionIds.erase(
						ranges::remove(entry.gift.collectionIds, id),
						end(entry.gift.collectionIds));
				}
			}
		};
		for (auto &[_, entries] : _perCollection) {
			process(entries);
		}
		process(_all);
		if (searching() || _picker) {
			refreshMatches();
		}
	}, lifetime());

	_descriptor.value(
	) | rpl::on_next([=](Descriptor now) {
		switchTo(now.collectionId);
	}, lifetime());
}

void InnerWidget::switchTo(int collectionId) {
	const auto entries = collectionId
		? &_perCollection[collectionId]
		: &_all;
	if (entries != _entries.get() && _dragging.index >= 0) {
		cancelDragging();
	}
	cancelGiftSelection();
	_searchTimer.cancel();
	_searchPaused = _searchFailed = false;
	_collectionsLoadedCallback = nullptr;
	_api.request(base::take(_loadMoreRequestId)).cancel();
	_searchPage = false;
	_entries = entries;
	refreshMatches();
	refreshButtons();
	refreshAbout();
	loadMore();
}

[[nodiscard]] QString GiftFieldName(GiftField field) {
	switch (field) {
	case GiftField::All: return tr::ayu_GiftSearchAll(tr::now);
	case GiftField::Title: return tr::ayu_GiftSearchTitle(tr::now);
	case GiftField::Model: return tr::lng_gift_unique_model(tr::now);
	case GiftField::Backdrop: return tr::lng_gift_unique_backdrop(tr::now);
	case GiftField::Pattern: return tr::lng_gift_unique_symbol(tr::now);
	}
	Unexpected("Gift search field.");
}

bool InnerWidget::searching() const {
	return _query.active() || !_giftFilters.empty();
}

void InnerWidget::showPicker(GiftFacet facet) {
	if (_picker || _batch || _dragging.enabled) {
		return;
	}
	if (facet == GiftFacet::Model
		&& _giftFilters.get(GiftFacet::Collection).isEmpty()) {
		const auto choose = crl::guard(this, [=] {
			showPicker(GiftFacet::Collection);
		});
		_window->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
			box->setTitle(tr::ayu_GiftModel());
			box->addRow(object_ptr<Ui::FlatLabel>(
				box,
				tr::ayu_GiftChooseFirst(),
				st::giftListAbout));
			box->addTopButton(st::boxTitleClose, [=] { box->closeBox(); });
			box->addButton(tr::ayu_GiftChooseSeries(), [=] {
				box->closeBox();
				crl::on_main(choose);
			});
		}));
		return;
	}
	const auto paused = _searchPaused;
	_searchPaused = false;
	_picker = std::make_shared<GiftPickerData>();
	_picker->facet = facet;
	_picker->filters = _giftFilters;
	updatePicker(0);
	ShowGiftPicker(_window, _picker, crl::guard(this, [=](GiftChoices choices) {
		_giftFilters.set(facet, std::move(choices));
		refreshChips();
		applySearch();
	}), crl::guard(this, [=] {
		_picker.reset();
		_searchPaused = paused;
		if (paused || !searching()) {
			stopSearchPage();
		}
		refreshSearchStatus();
		refreshButtons();
	}), crl::guard(this, [=] {
		if (_picker) {
			_searchFailed = false;
			_picker->failed = false;
			_picker->changes.fire({});
			loadMore();
		}
	}));
	scheduleSearch(kSearchPageDelay);
}

void InnerWidget::updatePicker(size_t from) {
	if (!_picker) {
		return;
	}
	if (!from) {
		_picker->options.clear();
	}
	const auto same = (_entries->filter == _descriptor.current().filter);
	if (same) {
		for (auto i = from; i < _entries->list.size(); ++i) {
			_picker->add(_entries->list[i].gift);
		}
	}
	_picker->done = same && _entries->allLoaded;
	_picker->failed = _searchFailed;
	_picker->total = same ? _entries->total : 0;
	_picker->checked = same ? _entries->checked : 0;
	_picker->changes.fire({});
}

void InnerWidget::refreshChips() {
	for (const auto facet : kGiftFacets) {
		const auto button = _chips[int(facet)];
		const auto &values = _giftFilters.get(facet);
		const auto title = GiftFacetTitle(facet);
		const auto active = !values.isEmpty();
		const auto label = title + (active
			? u" · %1"_q.arg(values.size())
			: u" ▾"_q);
		button->setText(rpl::single(label));
		button->setToolTip(active ? values.values().join(u", "_q) : title);
		button->setBrushOverride(QBrush(active
			? st::activeButtonBg->c
			: st::lightButtonBgOver->c));
		button->setTextFgOverride(active
			? st::activeButtonFg->c
			: st::windowActiveTextFg->c);
	}
}

void InnerWidget::resetFilters() {
	_giftFilters = {};
	refreshChips();
	_searchField->setText(QString());
	setSearchField(GiftField::All);
	auto now = _descriptor.current();
	if (now.filter != Filter()) {
		now.filter = Filter();
		_descriptorChanges.fire(std::move(now));
	}
}

void InnerWidget::setupSearch() {
	_searchBar = Ui::CreateChild<Ui::VerticalLayout>(this);
	_searchField = ::Settings::AddRoundedSearchField(
		_searchBar,
		tr::ayu_GiftSearch()).get();
	_searchField->setMaxLength(160);
	_searchField->setAccessibleName(tr::ayu_GiftSearch(tr::now));
	_searchField->setToolTip(tr::ayu_GiftSearchHint(tr::now));
	_searchBar->show();
	_filters = Ui::CreateChild<Ui::IconButton>(this, st::infoTopBarForward);
	_filters->setIconOverride(&st::menuIconTagFilter, &st::menuIconTagFilter);
	_filters->setAccessibleName(tr::ayu_GiftFilter(tr::now));
	_filters->setToolTip(tr::ayu_GiftFilter(tr::now));
	_filters->setClickedCallback([=] { showFilters(); });
	_filters->show();
	for (const auto facet : kGiftFacets) {
		const auto button = Ui::CreateChild<Ui::RoundButton>(
			this,
			rpl::single(GiftFacetTitle(facet)),
			st::defaultLightButton);
		button->setTextTransform(Ui::RoundButtonTextTransform::NoTransform);
		button->setFullRadius(true);
		button->setClickedCallback([=] { showPicker(facet); });
		button->show();
		_chips[int(facet)] = button;
	}
	refreshChips();
	_searchStatus = Ui::CreateChild<Ui::FlatLabel>(
		this,
		QString(),
		st::giftListAbout);
	_searchStatus->hide();
	style::PaletteChanged() | rpl::on_next([=] {
		refreshChips();
		refreshSearchStatus();
	}, lifetime());
	_searchStatus->setClickHandlerFilter([=](const auto &...) {
		if (_searchFailed || _searchPaused) {
			_searchFailed = _searchPaused = false;
			loadMore();
		} else if (_entries->allLoaded
				&& _entries->filter == _descriptor.current().filter) {
			resetFilters();
			return false;
		} else {
			_searchPaused = true;
			stopSearchPage();
		}
		refreshSearchStatus();
		refreshButtons();
		return false;
	});
	_searchTimer.setCallback([=] {
		if (_picker || (searching() && isVisible())) {
			loadMore();
		}
	});
	_searchField->changes() | rpl::on_next([=] {
		applySearch();
	}, lifetime());
	base::install_event_filter(_searchField, [=](not_null<QEvent*> e) {
		if (e->type() == QEvent::KeyPress
			&& static_cast<QKeyEvent*>(e.get())->key() == Qt::Key_Escape
			&& !_searchField->getLastText().isEmpty()) {
			_searchField->setText(QString());
			return base::EventFilterResult::Cancel;
		}
		return base::EventFilterResult::Continue;
	});
}

void InnerWidget::showFilters() {
	if (_menu) {
		return;
	}
	_menu = base::make_unique_q<Ui::PopupMenu>(this, st::popupMenuWithIcons);
	const auto addAction = Ui::Menu::CreateAddActionCallback(_menu);
	for (const auto field : { GiftField::All, GiftField::Title,
			GiftField::Model, GiftField::Backdrop, GiftField::Pattern }) {
		addAction(GiftFieldName(field), [=] {
			setSearchField(field);
		}, (_query.field == field) ? &st::mediaPlayerMenuCheck : nullptr);
	}
	addAction({ .isSeparator = true });
	fillGiftTypes(addAction);
	if (_query.field != GiftField::All
		|| !_giftFilters.empty()
		|| !_searchField->getLastText().isEmpty()
		|| _descriptor.current().filter != Filter()) {
		addAction({ .isSeparator = true });
		addAction(tr::ayu_GiftSearchReset(tr::now), [=] {
			resetFilters();
		}, &st::menuIconCancel);
	}
	_menu->popup(_filters->mapToGlobal(QPoint(0, _filters->height())));
}

void InnerWidget::setSearchField(GiftField field) {
	_query.field = field;
	_searchField->setPlaceholder((field == GiftField::All)
		? tr::ayu_GiftSearch()
		: rpl::single(GiftFieldName(field)));
	applySearch();
	_searchField->setFocus();
}

void InnerWidget::applySearch() {
	if (_pressedIndex >= 0 || _dragging.index >= 0 || _stroke) {
		cancelDragging();
	}
	cancelGiftSelection();
	_query = ParseGiftQuery(_searchField->getLastText(), _query.field);
	_searchPaused = _searchFailed = false;
	if (!searching() && !_picker) {
		stopSearchPage();
	}
	refreshMatches();
	refreshButtons();
	refreshAbout();
	if (searching() || _picker) {
		scheduleSearch(kSearchDelay);
	} else if (_entries->filter != _descriptor.current().filter
			|| _entries->list.empty()) {
		loadMore();
	}
}

void InnerWidget::refreshMatches(size_t from) {
	updatePicker(from);
	if (!searching()) {
		_matches.clear();
		_list = &_entries->list;
	} else {
		_list = &_matches;
		if (!from) {
			_matches.clear();
		}
		if (_entries->filter == _descriptor.current().filter) {
			for (auto i = from; i < _entries->list.size(); ++i) {
				const auto &entry = _entries->list[i];
				if (_giftFilters.matches(entry.gift)
					&& MatchesGift(entry.gift, _query)) {
					_matches.push_back(entry);
				}
			}
		}
	}
	refreshSearchStatus();
}

void InnerWidget::refreshSearchStatus() {
	if (!_searchStatus) {
		return;
	}
	const auto filtered = _query.field != GiftField::All
		|| !_giftFilters.empty()
		|| _descriptor.current().filter != Filter();
	_filters->setIconColorOverride(filtered
		? std::make_optional(st::windowActiveTextFg->c)
		: std::nullopt);
	if (!searching() && !_searchFailed) {
		_searchStatus->hide();
		return;
	}
	const auto same = (_entries->filter == _descriptor.current().filter);
	const auto found = same ? int(_list->size()) : 0;
	const auto checked = same ? _entries->checked : 0;
	const auto total = same ? _entries->total : 0;
	auto message = QString();
	auto action = QString();
	if (_searchFailed) {
		message = searching()
			? tr::ayu_GiftSearchFailed(tr::now).arg(found)
			: tr::ayu_GiftLoadFailed(tr::now);
		action = tr::ayu_GiftSearchRetry(tr::now);
	} else if (same && _entries->allLoaded) {
		message = found
			? tr::ayu_GiftSearchFinished(tr::now).arg(found)
			: tr::lng_search_tab_no_results(tr::now);
		if (!_giftFilters.empty()) {
			action = tr::ayu_GiftFilterResetAll(tr::now);
		}
	} else if (_searchPaused) {
		message = tr::ayu_GiftSearchPaused(tr::now).arg(found);
		action = tr::ayu_GiftSearchContinue(tr::now);
	} else {
		message = (total > checked)
			? tr::ayu_GiftSearchTotal(tr::now).arg(found).arg(checked).arg(total)
			: tr::ayu_GiftSearchCount(tr::now).arg(found).arg(checked);
		action = tr::ayu_GiftSearchPause(tr::now);
	}
	if (_query.field != GiftField::All) {
		message = GiftFieldName(_query.field) + u" · "_q + message;
	}
	auto text = TextWithEntities{ message };
	if (!action.isEmpty()) {
		text.append("  ").append(tr::link(action));
	}
	_searchStatus->setMarkedText(text);
	_searchStatus->show();
}

void InnerWidget::scheduleSearch(crl::time delay) {
	if ((searching() || _picker)
		&& !_searchPaused
		&& !_searchFailed
		&& !_loadMoreRequestId
		&& (!_entries->allLoaded
			|| _entries->filter != _descriptor.current().filter)) {
		_searchTimer.callOnce(delay);
	}
}

void InnerWidget::stopSearchPage() {
	_searchTimer.cancel();
	if (_searchPage) {
		_searchPage = false;
		_api.request(base::take(_loadMoreRequestId)).cancel();
		_collectionsLoadedCallback = nullptr;
	}
}

void InnerWidget::loadCollections() {
	if (_addingToCollectionId) {
		return;
	}
	_api.request(MTPpayments_GetStarGiftCollections(
		_peer->input(),
		MTP_long(Api::CountHash(_collections
			| ranges::views::transform(&Data::GiftCollection::hash)))
	)).done([=](const MTPpayments_StarGiftCollections &result) {
		result.match([&](const MTPDpayments_starGiftCollections &data) {
			_collections = FromTL(&_window->session(), data);

			refreshCollectionsTabs();
		}, [&](const MTPDpayments_starGiftCollectionsNotModified &) {
		});
		_collectionsLoaded = true;
		if (const auto onstack = base::take(_collectionsLoadedCallback)) {
			onstack();
		}
	}).fail([=] {
		_collectionsLoaded = true;
		if (const auto onstack = base::take(_collectionsLoadedCallback)) {
			onstack();
		}
	}).send();
}

void InnerWidget::subscribeToUpdates() {
	_peer->owner().giftUpdates(
	) | rpl::on_next([=](const Data::GiftUpdate &update) {
		using Action = Data::GiftUpdate::Action;
		if (update.action == Action::HostChange) {
			const auto invalidate = [](Entries &entries) {
				entries.filter = std::nullopt;
				entries.allLoaded = false;
			};
			invalidate(_all);
			for (auto &[_, entries] : _perCollection) {
				invalidate(entries);
			}
			switchTo(_descriptor.current().collectionId);
			return;
		}
		if (update.action == Action::Upgraded
			|| update.action == Action::ResaleChange) {
			applyUpdateTo(*_entries, update);
			return;
		}
		applyUpdateTo(_all, update);
		for (auto &[_, entries] : _perCollection) {
			applyUpdateTo(entries, update);
		}
	}, lifetime());
}

void InnerWidget::applyUpdateTo(
		Entries &entries,
		const Data::GiftUpdate &update) {
	using Action = Data::GiftUpdate::Action;
	const auto savedId = [](const Entry &entry) {
		return entry.gift.manageId;
	};
	const auto bySlug = [](const Entry &entry) {
		return entry.gift.info.unique
			? entry.gift.info.unique->slug
			: QString();
	};
	auto &list = entries.list;
	const auto active = (&entries == _entries.get());
	const auto visibility = (update.action == Action::Save)
		|| (update.action == Action::Unsave);
	const auto hidden = (update.action == Action::Unsave);
	const auto i = update.id
		? ranges::find(list, update.id, savedId)
		: ranges::find(list, update.slug, bySlug);
	if (i == end(list)) {
		if (!active
			&& visibility
			&& entries.filter
			&& (hidden
				? entries.filter->skipSaved
				: entries.filter->skipUnsaved)) {
			entries.filter.reset();
		}
		return;
	}
	const auto remove = visibility && entries.filter
		&& (hidden ? entries.filter->skipUnsaved : entries.filter->skipSaved);
	if (remove
		|| update.action == Action::Convert
		|| update.action == Action::Transfer
		|| update.action == Action::Delete) {
		if (active) {
			_selectedGifts.remove(KeyForGift(i->gift));
		}
		list.erase(i);
		if (entries.total > 0) {
			--entries.total;
		}
		if (active && _dragging.index >= 0) {
			cancelDragging();
		}
	} else if (visibility) {
		i->gift.hidden = hidden;
		auto &data = v::get<GiftTypeStars>(i->descriptor);
		data.hidden = hidden;
		if (hidden && i->gift.pinned) {
			if (&entries == &_all) {
				markUnpinned(i);
			} else {
				i->gift.pinned = data.pinned = false;
			}
		}
	} else if (update.action == Action::Pin
		|| update.action == Action::Unpin) {
		const auto pin = (update.action == Action::Pin);
		if (&entries != &_all) {
			i->gift.pinned = pin;
			v::get<GiftTypeStars>(i->descriptor).pinned = pin;
		} else if (pin) {
			markPinned(i);
		} else {
			markUnpinned(i);
		}
	} else if (update.action == Action::Upgraded) {
		_scrollToTop.fire({});
		reloadCollection(_descriptor.current().collectionId);
		return;
	} else if (update.action != Action::ResaleChange) {
		return;
	}
	if (!active) {
		return;
	}
	endGiftStroke();
	refreshMatches();
	refreshButtons();
	if (_list->empty()) {
		refreshAbout();
	}
	if (!_batch) {
		updateSelectionBar();
	}
	if (update.action == Action::Pin) {
		_scrollToTop.fire({});
	}
}

void InnerWidget::markPinned(std::vector<Entry>::iterator i) {
	auto &list = _all.list;
	const auto index = int(i - begin(list));
	i->gift.pinned = true;
	v::get<GiftTypeStars>(i->descriptor).pinned = true;

	auto lastPinnedIndex = 0;
	for (auto j = begin(list); j != end(list) && j->gift.pinned; ++j) {
		lastPinnedIndex = int(j - begin(list));
	}
	if (index != lastPinnedIndex) {
		base::reorder(list, index, lastPinnedIndex);
	}
	const auto limit = _window->session().appConfig().pinnedGiftsLimit();
	if (limit < list.size() && list[limit].gift.pinned) {
		markUnpinned(begin(list) + limit);
	}
}

void InnerWidget::markUnpinned(std::vector<Entry>::iterator i) {
	auto &list = _all.list;
	i->gift.pinned = false;
	v::get<GiftTypeStars>(i->descriptor).pinned = false;
	auto after = i + 1;
	while (after != end(list)
		&& (after->gift.pinned || after->gift.date > i->gift.date)) {
		++after;
	}
	if (after == end(list) && !_all.allLoaded) {
		// We don't know if the correct position is exactly in the end
		// of the loaded part or later, so we hide it for now, let it
		// be loaded later while scrolling.
		if (_entries.get() == &_all) {
			_selectedGifts.remove(KeyForGift(i->gift));
		}
		list.erase(i);
	} else if (after != i + 1) {
		std::rotate(i, i + 1, after);
	}
}

void InnerWidget::visibleTopBottomUpdated(
		int visibleTop,
		int visibleBottom) {
	const auto page = (visibleBottom - visibleTop);
	if (!searching() && !_picker
		&& visibleBottom + page * kPreloadPages >= height()) {
		loadMore();
	}
	_visibleFrom = visibleTop;
	_visibleTill = visibleBottom;
	validateButtons();
	positionSelectionBar();
}

void InnerWidget::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	const auto aboutSize = _about
		? _about->size().grownBy(st::giftListAboutMargin)
		: QSize();
	const auto skips = QMargins(0, 0, 0, aboutSize.height());
	p.fillRect(rect().marginsRemoved(skips), st::boxDividerBg->c);
	paintTop(p);
	if (const auto bottom = skips.bottom()) {
		paintBottom(p, bottom);
	}
}

void InnerWidget::collectionAdded(MTPStarGiftCollection result) {
	_collections.push_back(FromTL(&_window->session(), result));
	const auto id = _collections.back().id;
	refreshCollectionsTabs();

	_collectionsTabs->setActiveTab(QString::number(id));

	auto now = _descriptor.current();
	now.collectionId = id;
	_descriptorChanges.fire(std::move(now));
}

void InnerWidget::loadMore() {
	const auto descriptor = _descriptor.current();
	const auto filter = descriptor.filter;
	const auto filterChanged = (_entries->filter != filter);
	const auto allLoaded = !filterChanged && _entries->allLoaded;
	if (allLoaded || _loadMoreRequestId || _searchPaused || _searchFailed) {
		return;
	}
	_searchTimer.cancel();
	_searchPage = searching() || _picker;
	using Flag = MTPpayments_GetSavedStarGifts::Flag;
	const auto collectionId = descriptor.collectionId;
	_loadMoreRequestId = _api.request(MTPpayments_GetSavedStarGifts(
		MTP_flags((filter.sortByValue ? Flag::f_sort_by_value : Flag())
			| (filter.skipLimited ? Flag::f_exclude_unupgradable : Flag())
			| (filter.skipUpgradable ? Flag::f_exclude_upgradable : Flag())
			| (filter.skipUnlimited ? Flag::f_exclude_unlimited : Flag())
			| (filter.skipUnique ? Flag::f_exclude_unique : Flag())
			| (filter.skipSaved ? Flag::f_exclude_saved : Flag())
			| (filter.skipUnsaved ? Flag::f_exclude_unsaved : Flag())
			| (collectionId ? Flag::f_collection_id : Flag())),
		_peer->input(),
		MTP_int(collectionId),
		MTP_string(filterChanged ? QString() : _entries->offset),
		MTP_int(_searchPage ? kSearchPageSize : kPerPage)
	)).done([=](const MTPpayments_SavedStarGifts &result) {
		const auto &data = result.data();

		const auto owner = &_peer->owner();
		owner->processUsers(data.vusers());
		owner->processChats(data.vchats());

		if (_addingToCollectionId || _collectionsLoaded) {
			loaded(result);
		} else {
			_collectionsLoadedCallback = [=] {
				loaded(result);
			};
		}
	}).fail([=] {
		_loadMoreRequestId = 0;
		_searchPage = false;
		_collectionsLoadedCallback = nullptr;
		if (_searchStatus) {
			_searchFailed = true;
			updatePicker(_entries->list.size());
			refreshSearchStatus();
			refreshAbout();
			refreshButtons();
		} else if (_entries->filter == _descriptor.current().filter) {
			_entries->allLoaded = true;
		}
	}).send();
}

void InnerWidget::loaded(const MTPpayments_SavedStarGifts &result) {
	const auto &data = result.data();

	_searchPage = _searchFailed = false;
	_collectionsLoadedCallback = nullptr;
	if (const auto enabled = data.vchat_notifications_enabled()) {
		_notifyEnabled.fire(mtpIsTrue(*enabled));
	}
	const auto next = data.vnext_offset();
	const auto offset = next ? qs(*next) : QString();
	const auto descriptor = _descriptor.current();
	const auto filter = descriptor.filter;
	if (_entries->filter == filter && !offset.isEmpty()
			&& offset == _entries->offset && _searchStatus) {
		_loadMoreRequestId = 0;
		_searchFailed = true;
		updatePicker(_entries->list.size());
		refreshSearchStatus();
		refreshButtons();
		return;
	}
	_entries->total = data.vcount().v;
	_entries->allLoaded = offset.isEmpty();
	_entries->offset = offset;
	if (_entries->filter != filter) {
		_entries->filter = filter;
		cancelDragging();
		cancelGiftSelection();
		_entries->list.clear();
		_entries->checked = 0;
	}
	const auto was = _entries->list.size();
	_entries->checked += data.vgifts().v.size();

	const auto i = ranges::find(
		_collections,
		descriptor.collectionId,
		&Data::GiftCollection::id);
	const auto collection = (i != end(_collections)) ? &*i : nullptr;

	auto hasUnique = false;
	for (const auto &gift : data.vgifts().v) {
		if (auto parsed = Api::FromTL(_peer, gift)) {
			if (collection && !collection->icon) {
				collection->icon = parsed->info.document;
				refreshCollectionsTabs();
			}
			markInCollection(*parsed);
			auto descriptor = DescriptorForGift(_peer, *parsed);
			_entries->list.push_back({
				.gift = std::move(*parsed),
				.descriptor = std::move(descriptor),
			});
			hasUnique |= (_entries->list.back().gift.info.unique != nullptr);
		}
	}
	if (_entries->allLoaded) {
		_entries->total = _entries->list.size();
	}
	_loadMoreRequestId = 0;
	refreshMatches(was);
	refreshButtons();
	refreshAbout();
	scheduleSearch(kSearchPageDelay);

	if (hasUnique) {
		Ui::PreloadUniqueGiftResellPrices(&_peer->session());
	}
}

void InnerWidget::markInCollection(const Data::SavedStarGift &gift) {
	if (const auto collectionId = _addingToCollectionId) {
		const auto id = gift.manageId;
		if (ranges::contains(gift.collectionIds, collectionId)) {
			const auto &changes = _collectionChanges.current();
			if (!ranges::contains(changes.removed, id)) {
				_inCollection.emplace(id);
			}
		}
	}
}

void InnerWidget::refreshButtons() {
	_viewsForWidth = 0;
	_viewsFromRow = 0;
	_viewsTillRow = 0;
	resizeToWidth(width());
	validateButtons();
}

std::unique_ptr<GiftButton> InnerWidget::createGiftButton() {
	auto button = std::make_unique<GiftButton>(this, &_delegate);
	const auto raw = button.get();
	raw->contextMenuRequests(
	) | rpl::on_next([=](QPoint point) {
		showMenuFor(raw, point);
	}, raw->lifetime());

	raw->mouseEvents(
	) | rpl::on_next([=](QMouseEvent *e) {
		switch (e->type()) {
		case QEvent::MouseButtonPress:
			if (!selectingGifts()) {
				raw->raise();
			}
			mousePressEvent(e);
			break;
		case QEvent::MouseMove:
			mouseMoveEvent(e);
			break;
		case QEvent::MouseButtonRelease:
			mouseReleaseEvent(e);
			break;
		default:
			break;
		}
	}, raw->lifetime());

	raw->show();
	return button;
}

void InnerWidget::validateButtons() {
	if (!_perRow) {
		return;
	}
	const auto padding = st::giftBoxPadding;
	const auto vskip = _gridTop;
	const auto row = _single.height() + st::giftBoxGiftSkip.y();
	const auto totalRows = (int(_list->size()) + _perRow - 1) / _perRow;
	const auto fromRow = std::clamp(
		(std::max(_visibleFrom - vskip, 0) / row) - kPreloadButtonRows,
		0,
		totalRows);
	const auto tillRow = std::min(
		((_visibleTill - vskip + row - 1) / row) + kPreloadButtonRows,
		totalRows);
	Assert(tillRow >= fromRow);
	if (_viewsFromRow == fromRow
		&& _viewsTillRow == tillRow
		&& _viewsForWidth == width()) {
		return;
	}
	_viewsFromRow = fromRow;
	_viewsTillRow = tillRow;
	_viewsForWidth = width();

	const auto available = _viewsForWidth - padding.left() - padding.right();
	const auto skipw = st::giftBoxGiftSkip.x();
	const auto fullw = _perRow * (_single.width() + skipw) - skipw;
	const auto left = padding.left() + (available - fullw) / 2;
	const auto oneh = _single.height() + st::giftBoxGiftSkip.y();
	auto x = left;
	auto y = vskip + fromRow * oneh;
	auto views = std::vector<View>();
	views.reserve((tillRow - fromRow) * _perRow);
	const auto idUsed = [&](uint64 giftId, int column, int row) {
		for (auto j = row; j != tillRow; ++j) {
			for (auto i = column; i != _perRow; ++i) {
				const auto index = j * _perRow + i;
				if (index >= _list->size()) {
					return false;
				} else if ((*_list)[index].gift.info.id == giftId) {
					return true;
				}
			}
			column = 0;
		}
		return false;
	};
	const auto add = [&](int column, int row) {
		const auto index = row * _perRow + column;
		if (index >= _list->size()) {
			return false;
		}
		const auto &entry = (*_list)[index];
		const auto &gift = entry.gift;
		const auto giftId = gift.info.id;
		const auto manageId = gift.manageId;
		const auto &descriptor = entry.descriptor;
		const auto already = ranges::find(_views, giftId, &View::giftId);
		if (already != end(_views)) {
			views.push_back(base::take(*already));
		} else {
			const auto unused = ranges::find_if(_views, [&](const View &v) {
				return v.button && !idUsed(v.giftId, column, row);
			});
			if (unused != end(_views)) {
				views.push_back(base::take(*unused));
			} else {
				views.push_back({ .button = createGiftButton() });
			}
		}
		auto &view = views.back();
		const auto same = (view.manageId == manageId && view.giftId == giftId);
		view.index = index;
		view.manageId = manageId;
		view.giftId = giftId;
		if (_addingToCollectionId) {
			view.button->toggleSelected(
				_inCollection.contains(manageId),
				GiftSelectionMode::Check,
				anim::type::instant);
		} else if (_selectionBar) {
			const auto check = selectingGifts() && canSelectGift(gift);
			view.button->toggleSelected(
				check && _selectedGifts.contains(KeyForGift(gift)),
				check ? GiftSelectionMode::CheckAndBorder : GiftSelectionMode::Border,
				(same && check) ? anim::type::normal : anim::type::instant);
		}
		view.button->setDescriptor(descriptor, _mode);
		return true;
	};
	for (auto j = fromRow; j != tillRow; ++j) {
		for (auto i = 0; i != _perRow; ++i) {
			if (!add(i, j)) {
				break;
			}
			const auto &view = views.back();
			const auto viewIndex = view.index;
			auto pos = QPoint(x, y);

			if (_dragging.enabled && viewIndex >= 0) {
				if (viewIndex == _dragging.index && !isDraggedAnimating()) {
					pos = mapFromGlobal(QCursor::pos()) - _dragging.point;
				} else if (viewIndex == _dragging.index && isDraggedAnimating()) {
					const auto it = _shiftAnimations.find(viewIndex);
					if (it != _shiftAnimations.end()) {
						pos = QPoint(
							it->second.xAnimation.value(pos.x()),
							it->second.yAnimation.value(pos.y()));
					}
				} else {
					const auto it = _shiftAnimations.find(viewIndex);
					if (it != _shiftAnimations.end()) {
						const auto &entry = it->second;
						const auto toPos = posFromIndex(viewIndex + entry.shift);
						pos = QPoint(
							entry.xAnimation.value(toPos.x()),
							entry.yAnimation.value(toPos.y()));
					}
				}
			} else if (_dragging.enabled && viewIndex == _dragging.index) {
				pos = mapFromGlobal(QCursor::pos()) - _dragging.point;
			}

			view.button->setGeometry(
				QRect(pos, _single),
				_delegate.buttonExtend());
			x += _single.width() + skipw;
		}
		x = left;
		y += oneh;
	}

	if (_dragging.enabled
		&& _dragging.index >= 0
		&& _dragging.index < _list->size()) {
		const auto alreadyInViews = ranges::find(
			views,
			_dragging.index,
			&View::index);
		if (alreadyInViews == end(views)) {
			if (!_draggedView) {
				const auto &entry = (*_list)[_dragging.index];
				_draggedView = std::make_unique<View>();
				_draggedView->button = createGiftButton();
				_draggedView->index = _dragging.index;
				_draggedView->manageId = entry.gift.manageId;
				_draggedView->giftId = entry.gift.info.id;
				_draggedView->button->setDescriptor(entry.descriptor, _mode);
				if (_addingToCollectionId) {
					_draggedView->button->toggleSelected(
						_inCollection.contains(entry.gift.manageId),
						GiftSelectionMode::Check,
						anim::type::instant);
				}
				_draggedView->button->show();
			} else {
				_draggedView->index = _dragging.index;
			}
			auto pos = mapFromGlobal(QCursor::pos()) - _dragging.point;
			_draggedView->button->setGeometry(
				QRect(pos, _single),
				_delegate.buttonExtend());
			_draggedView->button->raise();
		}
	} else if (!_dragging.enabled || _dragging.index < 0) {
		_draggedView = nullptr;
	}

	std::swap(_views, views);
	if (selectingGifts()) {
		_selectionBar->raise();
	}
}

auto InnerWidget::pinnedSavedGifts()
-> Fn<std::vector<Data::CreditsHistoryEntry>()> {
	struct Entry {
		Data::SavedStarGiftId id;
		std::shared_ptr<Data::UniqueGift> unique;
	};
	auto entries = std::vector<Entry>();
	for (const auto &entry : _entries->list) {
		if (entry.gift.pinned) {
			Assert(entry.gift.info.unique != nullptr);
			entries.push_back({
				entry.gift.manageId,
				entry.gift.info.unique,
			});
		} else {
			break;
		}
	}
	return [entries] {
		auto result = std::vector<Data::CreditsHistoryEntry>();
		result.reserve(entries.size());
		for (const auto &entry : entries) {
			const auto &id = entry.id;
			result.push_back({
				.bareMsgId = uint64(id.userMessageId().bare),
				.bareEntryOwnerId = id.chat() ? id.chat()->id.value : 0,
				.giftChannelSavedId = id.chatSavedId(),
				.uniqueGift = entry.unique,
				.stargift = true,
			});
		}
		return result;
	};
}

void InnerWidget::showMenuForCollection(int id) {
	if (_menu || _addingToCollectionId) {
		return;
	}
	_menu = base::make_unique_q<Ui::PopupMenu>(this, st::popupMenuWithIcons);
	const auto addAction = Ui::Menu::CreateAddActionCallback(_menu);

	if (_collectionsTabs && _collectionsTabs->reorderEnabled()) {
		addAction(
			tr::lng_gift_collection_reorder_exit(tr::now),
			[=] {
				flushCollectionReorder();
				_collectionsTabs->setReorderEnabled(false);
			},
			&st::menuIconReorder);
		_menu->popup(QCursor::pos());
		return;
	}

	addAction(tr::lng_gift_collection_add_button(tr::now), [=] {
		editCollectionGifts(id);
	}, &st::menuIconGiftPremium);
	if (const auto username = _peer->username(); !username.isEmpty()) {
		addAction(tr::lng_gift_collection_share(tr::now), [=] {
			shareCollectionLink(username, id);
		}, &st::menuIconShare);
	}
	addAction(tr::lng_gift_collection_edit(tr::now), [=] {
		editCollectionName(id);
	}, &st::menuIconEdit);
	if (_collectionsTabs) {
		addAction(
			tr::lng_gift_collection_reorder(tr::now),
			[=] { _collectionsTabs->setReorderEnabled(true); },
			&st::menuIconReorder);
	}
	addAction({
		.text = tr::lng_gift_collection_delete(tr::now),
		.handler = [=] { confirmDeleteCollection(id); },
		.icon = &st::menuIconDeleteAttention,
		.isAttention = true,
	});
	_menu->popup(QCursor::pos());
}

void InnerWidget::shareCollectionLink(const QString &username, int id) {
	const auto url = _window->session().createInternalLinkFull(
		username + u"/c/"_q + QString::number(id));
	FastShareLink(_window, url);
}

void InnerWidget::editCollectionName(int id) {
	const auto done = [=](QString name) {
		collectionRenamed(id, name);
	};
	const auto i = ranges::find(_collections, id, &Data::GiftCollection::id);
	if (i == end(_collections)) {
		return;
	}
	_window->uiShow()->show(Box(
		EditCollectionNameBox,
		_window,
		peer(),
		id,
		i->title,
		crl::guard(this, done)));
}

void InnerWidget::confirmDeleteCollection(int id) {
	const auto done = [=](Fn<void()> close) {
		_window->session().api().request(
			MTPpayments_DeleteStarGiftCollection(_peer->input(), MTP_int(id))
		).send();
		collectionRemoved(id);
		close();
	};
	_window->uiShow()->show(Ui::MakeConfirmBox({
		.text = tr::lng_gift_collection_delete_sure(),
		.confirmed = crl::guard(this, done),
		.confirmText = tr::lng_gift_collection_delete_button(),
		.confirmStyle = &st::attentionBoxButton,
	}));
}

void InnerWidget::fillCollectionsMenu(
		not_null<Ui::PopupMenu*> menu,
		const Data::SavedStarGift &gift) {
	if (!_peer->canManageGifts() || _collections.empty()) {
		return;
	}

	const auto addAction = Ui::Menu::CreateAddActionCallback(menu);
	for (const auto &collection : _collections) {
		const auto id = collection.id;
		const auto contains = ranges::contains(gift.collectionIds, id);
		const auto title = collection.title;

		auto callback = [=] {
			if (contains) {
				removeGiftFromCollection(gift.manageId, id);
			} else {
				addGiftToCollection(gift.manageId, id);
			}
		};

		addAction(
			title,
			std::move(callback),
			contains ? &st::mediaPlayerMenuCheck : nullptr);
	}
}

void InnerWidget::addGiftToCollection(
		Data::SavedStarGiftId giftId,
		int collectionId) {
	auto changes = Data::GiftsUpdate{
		.peer = _peer,
		.collectionId = collectionId,
		.added = { giftId },
	};
	const auto session = &_window->session();
	const auto weak = base::make_weak(this);
	using Flag = MTPpayments_UpdateStarGiftCollection::Flag;
	session->api().request(
		MTPpayments_UpdateStarGiftCollection(
			MTP_flags(Flag::f_add_stargift),
			_peer->input(),
			MTP_int(collectionId),
			MTPstring(),
			MTPVector<MTPInputSavedStarGift>(),
			MTP_vector<MTPInputSavedStarGift>({
				Api::InputSavedStarGiftId(giftId)
			}),
			MTPVector<MTPInputSavedStarGift>())
	).done([=](const MTPStarGiftCollection &result) {
		session->data().notifyGiftsUpdate(base::duplicate(changes));
		if (!weak) {
			return;
		}

		const auto i = ranges::find(
			_collections,
			collectionId,
			&Data::GiftCollection::id);
		if (i != end(_collections)) {
			const auto updated = FromTL(&_window->session(), result);
			*i = updated;

			auto &per = _perCollection[collectionId];
			per.total = updated.count;

			const auto giftIt = ranges::find(
				_all.list,
				giftId,
				[](const Entry &entry) { return entry.gift.manageId; });
			if (giftIt != end(_all.list)) {
				per.list.insert(per.list.begin(), *giftIt);
			}

			if (_addingToCollectionId == collectionId) {
				auto currentChanges = _collectionChanges.current();
				currentChanges.added.push_back(giftId);
				_collectionChanges = std::move(currentChanges);
			}

			refreshCollectionsTabs();
		}
	}).fail([=, show = _window->uiShow()](const MTP::Error &error) {
		if (!Ui::ShowGiftErrorToast(show, error)) {
			show->showToast(error.type());
		}
	}).send();
}

bool InnerWidget::selectingGifts() const {
	return _selectionBar && !_selectionBar->isHidden();
}

bool InnerWidget::canToggleGift(const Data::SavedStarGift &gift) const {
	return _peer->canManageGifts()
		&& !gift.refunded
		&& gift.manageId
		&& (gift.manageId.isUser()
			? (_peer->isSelf() && gift.mine)
			: (gift.manageId.chat() == _peer));
}

bool InnerWidget::canSelectGift(const Data::SavedStarGift &gift) const {
	return _selectionBar && (canToggleGift(gift)
		|| (gift.info.unique && !gift.info.unique->slug.isEmpty()));
}

void InnerWidget::setupGiftSelection() {
	const auto bar = _selectionBar = Ui::CreateChild<Ui::RpWidget>(this);
	bar->hide();
	bar->resize(0, st::infoTopBarHeight);
	const auto add = [=](
			const style::icon &icon,
			const QString &label,
			Fn<void()> callback) {
		const auto button = Ui::CreateChild<Ui::IconButton>(
			bar,
			st::infoTopBarForward);
		button->setIconOverride(&icon, &icon);
		button->setAccessibleName(label);
		button->setToolTip(label);
		button->setClickedCallback(std::move(callback));
		return button;
	};
	_cancelSelection = Ui::CreateChild<Ui::IconButton>(
		bar,
		st::infoTopBarMediaCancel);
	_cancelSelection->setAccessibleName(tr::lng_cancel(tr::now));
	_cancelSelection->setClickedCallback([=] { cancelGiftSelection(); });
	const auto escape = new QShortcut(QKeySequence(Qt::Key_Escape), bar);
	connect(escape, &QShortcut::activated, bar, [=] {
		if (!_batch) {
			cancelGiftSelection();
		}
	});
	_shareSelected = add(st::menuIconShare, tr::lng_chat_link_share(tr::now), [=] {
		shareSelectedGifts(false);
	});
	_copySelected = add(st::menuIconLink, tr::lng_context_copy_link(tr::now), [=] {
		shareSelectedGifts(true);
	});
	_showSelected = add(st::menuIconShowInChat, tr::lng_gift_menu_show(tr::now), [=] {
		applyGiftVisibility(true);
	});
	_hideSelected = add(st::menuIconStealth, tr::lng_gift_menu_hide(tr::now), [=] {
		applyGiftVisibility(false);
	});
	bar->paintRequest() | rpl::on_next([=](QRect clip) {
		auto p = QPainter(bar);
		p.fillRect(clip, st::windowBg);
		p.fillRect(0, 0, bar->width(), st::lineWidth, st::windowShadowFg);
		p.setPen(st::windowFg);
		p.setFont(st::semiboldFont);
		const auto text = _batch
			? (QString::number(_batch->processed)
				+ '/' + QString::number(_batch->ids.size()))
			: QString::number(_selectedGifts.size());
		const auto left = _cancelSelection->width();
		p.drawText(
			style::rtlrect(left, 0, bar->width() - left, bar->height(), bar->width()),
			style::al_left,
			text);
	}, bar->lifetime());
	sizeValue() | rpl::on_next([=] { positionSelectionBar(); }, bar->lifetime());
}

void InnerWidget::positionSelectionBar() {
	if (!selectingGifts()) {
		return;
	}
	const auto bar = _selectionBar;
	const auto h = bar->height();
	bar->setGeometry(0, std::max(0, std::min(height(), _visibleTill) - h), width(), h);
	_cancelSelection->moveToLeft(0, 0);
	auto right = 0;
	for (const auto button : { _shareSelected, _copySelected, _hideSelected, _showSelected }) {
		if (!button->isHidden()) {
			button->moveToRight(right, 0);
			right += button->width();
		}
	}
}

void InnerWidget::startGiftSelection(GiftKey key) {
	if (!_selectionBar || _batch || _dragging.enabled) {
		return;
	}
	if (key != GiftKey()) {
		if (!ranges::any_of(*_list, [&](const Entry &entry) {
			return canSelectGift(entry.gift) && KeyForGift(entry.gift) == key;
		})) {
			return;
		}
		_selectedGifts.emplace(key);
	}
	_selectionBar->show();
	refreshButtons();
	updateSelectionBar();
}

void InnerWidget::cancelGiftSelection() {
	endGiftStroke();
	if (selectingGifts()) {
		_selectedGifts.clear();
		_selectionBar->hide();
		refreshButtons();
	}
}

void InnerWidget::selectGift(const GiftKey &key, bool selected) {
	if (_batch || !selectingGifts() || selected == _selectedGifts.contains(key)) {
		return;
	}
	if (selected) {
		_selectedGifts.emplace(key);
	} else {
		_selectedGifts.remove(key);
	}
	for (auto &view : _views) {
		if (KeyForGift((*_list)[view.index].gift) == key) {
			view.button->toggleSelected(selected, GiftSelectionMode::CheckAndBorder);
		}
	}
}

void InnerWidget::updateGiftStroke(QPoint global) {
	if (!_stroke || !_stroke->activate(global, QApplication::startDragDistance())) {
		return;
	}
	if (!selectingGifts()) {
		startGiftSelection();
		if (!_stroke || !selectingGifts()) {
			return;
		}
	}
	const auto local = mapFromGlobal(global);
	const auto bottom = std::max(_visibleFrom, _selectionBar->y() - 1);
	const auto to = QPoint(local.x(), std::clamp(local.y(), _visibleFrom, bottom));
	const auto from = std::exchange(_stroke->previous, to);
	const auto count = _selectedGifts.size();
	for (const auto &view : _views) {
		const auto rect = view.button->geometry().marginsRemoved(_delegate.buttonExtend());
		if (CrossesGift(from, to, rect)) {
			const auto &gift = (*_list)[view.index].gift;
			if (canSelectGift(gift)) {
				selectGift(KeyForGift(gift), _stroke->selecting);
			}
		}
	}
	if (_selectedGifts.size() != count) {
		updateSelectionBar();
	}
	checkForScrollAnimation();
}

void InnerWidget::endGiftStroke() {
	if (!_stroke) {
		return;
	}
	_stroke.reset();
	_pressedIndex = -1;
	_scrollAnimation.stop();
	if (mouseGrabber() == this) {
		releaseMouse();
	}
}

void InnerWidget::updateSelectionBar() {
	if (!selectingGifts()) {
		return;
	}
	auto canShow = false;
	auto canHide = false;
	auto links = 0;
	if (!_batch) {
		for (const auto &entry : *_list) {
			const auto &gift = entry.gift;
			if (!_selectedGifts.contains(KeyForGift(gift))) {
				continue;
			}
			if (canToggleGift(gift)) {
				canShow |= gift.hidden;
				canHide |= !gift.hidden;
			}
			if (gift.info.unique && !gift.info.unique->slug.isEmpty()) {
				++links;
			}
		}
	}
	_cancelSelection->setVisible(!_batch);
	_showSelected->setVisible(canShow);
	_hideSelected->setVisible(canHide);
	_shareSelected->setVisible(links > 0);
	_copySelected->setVisible(links > 0);
	for (const auto button : { _shareSelected, _copySelected }) {
		button->setToolTip(button->accessibleName() + u" (%1)"_q.arg(links));
	}
	positionSelectionBar();
	_selectionBar->update();
}

void InnerWidget::shareSelectedGifts(bool copy) {
	if (_batch || !selectingGifts()) {
		return;
	}
	auto links = QStringList();
	for (const auto &entry : *_list) {
		const auto &gift = entry.gift;
		if (gift.info.unique
			&& !gift.info.unique->slug.isEmpty()
			&& _selectedGifts.contains(KeyForGift(gift))) {
			links.push_back(_peer->session().createInternalLinkFull(
				u"nft/"_q + gift.info.unique->slug));
		}
	}
	links.removeDuplicates();
	if (links.empty()) {
		return;
	}
	const auto text = links.join('\n');
	if (copy) {
		QGuiApplication::clipboard()->setText(text);
		_window->showToast((links.size() == 1)
			? tr::lng_channel_public_link_copied(tr::now)
			: XGram::FeatureText(u"Links copied: %1"_q, u"Скопировано ссылок — %1"_q)
				.arg(links.size()));
	} else {
		FastShareLink(_window, text);
	}
}

void InnerWidget::applyGiftVisibility(bool save) {
	if (_batch || !selectingGifts() || !_peer->canManageGifts()) {
		return;
	}
	auto batch = std::make_shared<GiftVisibilityBatch>(GiftVisibilityBatch{
		.peer = _peer,
		.show = _window->uiShow(),
		.save = save,
	});
	for (const auto &entry : *_list) {
		const auto &gift = entry.gift;
		if (gift.hidden == save
			&& _selectedGifts.contains(KeyForGift(gift))
			&& canToggleGift(gift)
			&& batch->remaining.emplace(gift.manageId).second) {
			batch->ids.push_back(gift.manageId);
		}
	}
	if (batch->ids.empty()) {
		return;
	}
	batch->progress = crl::guard(this, [=](bool finished) {
		if (!finished) {
			_selectionBar->update();
			return;
		}
		const auto result = base::take(_batch);
		if (!selectingGifts()) {
			return;
		}
		_selectedGifts.clear();
		for (const auto &entry : *_list) {
			const auto &gift = entry.gift;
			if (result->remaining.contains(gift.manageId)
				&& gift.hidden == result->save
				&& canToggleGift(gift)) {
				_selectedGifts.emplace(KeyForGift(gift));
			}
		}
		if (_selectedGifts.empty()) {
			cancelGiftSelection();
		} else {
			refreshButtons();
			updateSelectionBar();
		}
	});
	_batch = batch;
	updateSelectionBar();
	SendNextGift(batch);
}

void InnerWidget::showMenuFor(not_null<GiftButton*> button, QPoint point) {
	if (_menu || _addingToCollectionId || _batch || _stroke) {
		return;
	}
	const auto index = [&] {
		for (const auto &view : _views) {
			if (view.button.get() == button) {
				return view.index;
			}
		}
		return -1;
	}();
	if (index < 0 || index >= _list->size()) {
		return;
	}
	const auto &target = (*_list)[index].gift;
	const auto key = KeyForGift(target);
	_menu = base::make_unique_q<Ui::PopupMenu>(this, st::popupMenuWithIcons);
	if (selectingGifts()) {
		if (canSelectGift(target)) {
			const auto selected = _selectedGifts.contains(key);
			_menu->addAction((selected
				? tr::lng_context_deselect_msg
				: tr::lng_context_select_msg)(tr::now), [=] {
				selectGift(key, !selected);
				updateSelectionBar();
			}, &st::menuIconSelect);
		}
		_menu->addAction(tr::lng_cancel(tr::now), [=] {
			cancelGiftSelection();
		}, &st::menuIconCancel);
		_menu->popup(point);
		return;
	}

	auto entry = ::Settings::SavedStarGiftEntry(
		_peer,
		(*_list)[index].gift);
	const auto collectionId = _descriptor.current().collectionId;
	entry.pinnedSavedGifts = collectionId > 0 ? nullptr : pinnedSavedGifts();
	if (canSelectGift(target)) {
		_menu->addAction(tr::lng_context_select_msg(tr::now), [=] {
			startGiftSelection(key);
		}, &st::menuIconSelect);
	}
	if (_peer->canManageGifts() && !_collections.empty()) {
		const auto &gift = (*_list)[index].gift;
		const auto addAction = Ui::Menu::CreateAddActionCallback(_menu);
		addAction(Ui::Menu::MenuCallback::Args{
			.text = tr::lng_gift_collection_add_to(tr::now),
			.handler = nullptr,
			.icon = &st::menuIconAddToFolder,
			.fillSubmenu = [=](not_null<Ui::PopupMenu*> menu) {
				fillCollectionsMenu(menu, gift);
			},
		});
	}
	::Settings::FillSavedStarGiftMenu(
		_window->uiShow(),
		_menu.get(),
		entry,
		::Settings::SavedStarGiftMenuType::List);

	if (collectionId > 0 && _peer->canManageGifts()) {
		const auto &gift = (*_list)[index].gift;
		if (ranges::contains(gift.collectionIds, collectionId)) {
			const auto addAction = Ui::Menu::CreateAddActionCallback(_menu);
			addAction({
				.text = tr::lng_gift_collection_remove_from(tr::now),
				.handler = [=] {
					removeGiftFromCollection(gift.manageId, collectionId);
				},
				.icon = &st::menuIconDeleteAttention,
				.isAttention = true,
			});
		}
	}

	if (_menu->empty()) {
		return;
	}
	_menu->popup(point);
}

void InnerWidget::showGift(int index) {
	Expects(index >= 0 && index < _list->size());

	if (const auto id = _addingToCollectionId) {
		const auto &gift = (*_list)[index].gift;
		auto changes = _collectionChanges.current();
		const auto selected = _inCollection.contains(gift.manageId);
		if (selected) {
			_inCollection.remove(gift.manageId);
			if (ranges::contains(gift.collectionIds, id)) {
				changes.removed.push_back(gift.manageId);
			} else {
				changes.added.erase(
					ranges::remove(changes.added, gift.manageId),
					end(changes.added));
			}
		} else {
			_inCollection.emplace(gift.manageId);
			if (ranges::contains(gift.collectionIds, id)) {
				changes.removed.erase(
					ranges::remove(changes.removed, gift.manageId),
					end(changes.removed));
			} else {
				changes.added.push_back(gift.manageId);
			}
		}
		_collectionChanges = std::move(changes);

		const auto view = ranges::find(_views, index, &View::index);
		if (view != end(_views)) {
			view->button->toggleSelected(
				!selected,
				GiftSelectionMode::Check);
		}
		return;
	}
	::Settings::ShowSavedStarGiftBox(
		_window,
		_peer,
		(*_list)[index].gift,
		pinnedSavedGifts());
}

void InnerWidget::refreshAbout() {
	if (searching() || _searchFailed) {
		_collectionEmpty = false;
		_about = nullptr;
		resizeToWidth(width());
		return;
	}
	const auto descriptor = _descriptor.current();
	const auto filter = descriptor.filter;
	const auto collectionId = descriptor.collectionId;
	const auto maybeEmpty = _list->empty();
	const auto knownEmpty = maybeEmpty
		&& (_entries->allLoaded || !_entries->total);
	const auto filteredEmpty = knownEmpty && filter.skipsSomething();
	const auto collectionCanAdd = knownEmpty
		&& descriptor.collectionId != 0
		&& _peer->canManageGifts();
	_collectionEmpty = !filteredEmpty && collectionCanAdd;
	if (filteredEmpty) {
		auto text = tr::lng_peer_gifts_empty_search(
			tr::now,
			tr::rich);
		text.append("\n\n").append(tr::link(
			tr::lng_peer_gifts_view_all(tr::now)));
		auto about = std::make_unique<Ui::FlatLabel>(
			this,
			rpl::single(text),
			st::giftListAbout);
		about->setClickHandlerFilter([=](const auto &...) {
			auto now = _descriptor.current();
			now.filter = Filter();
			_descriptorChanges.fire(std::move(now));
			return false;
		});
		about->show();
		_about = std::move(about);
		resizeToWidth(width());
	} else if (collectionCanAdd) {
		auto about = std::make_unique<Ui::VerticalLayout>(this);
		about->add(
			object_ptr<Ui::FlatLabel>(
				about.get(),
				tr::lng_gift_collection_empty_title(),
				st::collectionEmptyTitle),
			st::collectionEmptyTitleMargin,
			style::al_top);
		about->add(
			object_ptr<Ui::FlatLabel>(
				about.get(),
				tr::lng_gift_collection_empty_text(),
				st::collectionEmptyText),
			st::collectionEmptyTextMargin,
			style::al_top);

		const auto button = about->add(
			object_ptr<Ui::RoundButton>(
				about.get(),
				rpl::single(QString()),
				st::collectionEmptyButton),
			st::collectionEmptyAddMargin,
			style::al_top);
		button->setText(tr::lng_gift_collection_add_button(
		) | rpl::map([](const QString &text) {
			return Ui::Text::IconEmoji(&st::collectionAddIcon).append(text);
		}));
		button->setClickedCallback([=] {
			editCollectionGifts(collectionId);
		});

		about->show();
		_about = std::move(about);
		resizeToWidth(width());
	} else if ((!collectionId && _peer->isSelf())
		|| (!collectionId && !_peer->canManageGifts())
		|| maybeEmpty) {
		_about = std::make_unique<Ui::FlatLabel>(
			this,
			((maybeEmpty && !knownEmpty)
				? tr::lng_contacts_loading(tr::marked)
				: _peer->isSelf()
				? tr::lng_peer_gifts_about_mine(tr::rich)
				: tr::lng_peer_gifts_about(
					lt_user,
					rpl::single(tr::bold(_peer->shortName())),
					tr::rich)),
			st::giftListAbout);
		_about->show();
		resizeToWidth(width());
	} else if (_about) {
		_about = nullptr;
		resizeToWidth(width());
	}
}

void InnerWidget::reloadCollection(int id) {
	auto &entries = id ? _perCollection[id] : _all;
	entries.filter.reset();
	entries.allLoaded = false;
	cancelGiftSelection();

	auto now = _descriptor.current();
	now.filter = Filter();
	now.collectionId = id;
	_descriptorChanges.fire(std::move(now));

	_api.request(base::take(_loadMoreRequestId)).cancel();
	_collectionsLoadedCallback = nullptr;
	_searchPage = _searchFailed = _searchPaused = false;
	refreshMatches();
	refreshButtons();
	refreshAbout();
	loadMore();
}

void InnerWidget::editCollectionGifts(int id) {
	const auto weak = base::make_weak(this);
	_window->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(tr::lng_gift_collection_add_title());
		box->setWidth(st::boxWideWidth);
		box->setStyle(st::collectionEditBox);

		struct State {
			rpl::variable<Descriptor> descriptor;
			rpl::variable<Data::GiftsUpdate> changes;
			base::unique_qptr<Ui::PopupMenu> menu;
			bool saving = false;
		};
		const auto state = box->lifetime().make_state<State>(State{
			.changes = Data::GiftsUpdate{
				.peer = _peer,
				.collectionId = id,
			},
		});
		const auto content = box->addRow(
			object_ptr<InnerWidget>(
				box,
				_window,
				_peer,
				state->descriptor.value(),
				nullptr,
				id,
				(_all.filter == Filter()) ? _all : Entries()),
			style::margins());
		state->changes = content->changes();

		content->descriptorChanges(
		) | rpl::on_next([=](Descriptor now) {
			state->descriptor = now;
		}, content->lifetime());

		content->scrollToTop() | rpl::on_next([=] {
			box->scrollToY(0);
		}, content->lifetime());

		box->addTopButton(st::boxTitleClose, [=] {
			box->closeBox();
		});
		box->addTopButton(st::collectionEditMenuToggle, [=] {
			state->menu = base::make_unique_q<Ui::PopupMenu>(
				box,
				st::popupMenuWithIcons);
			content->fillMenu(
				Ui::Menu::CreateAddActionCallback(state->menu));
			state->menu->popup(QCursor::pos());
		});
		const auto weakBox = base::make_weak(box);
		auto text = state->changes.value(
		) | rpl::map([=](const Data::GiftsUpdate &update) {
			return (!update.added.empty() && update.removed.empty())
				? tr::lng_gift_collection_add_button()
				: tr::lng_settings_save();
		}) | rpl::flatten_latest();
		box->addButton(std::move(text), [=] {
			if (state->saving) {
				return;
			}
			auto add = QVector<MTPInputSavedStarGift>();
			auto remove = QVector<MTPInputSavedStarGift>();
			const auto &changes = state->changes.current();
			for (const auto &id : changes.added) {
				add.push_back(Api::InputSavedStarGiftId(id));
			}
			for (const auto &id : changes.removed) {
				remove.push_back(Api::InputSavedStarGiftId(id));
			}
			if (add.empty() && remove.empty()) {
				box->closeBox();
				return;
			}
			state->saving = true;
			const auto session = &_window->session();
			using Flag = MTPpayments_UpdateStarGiftCollection::Flag;
			session->api().request(
				MTPpayments_UpdateStarGiftCollection(
					MTP_flags(Flag()
						| (add.isEmpty() ? Flag() : Flag::f_add_stargift)
						| (remove.isEmpty()
							? Flag()
							: Flag::f_delete_stargift)),
					_peer->input(),
					MTP_int(id),
					MTPstring(),
					MTP_vector<MTPInputSavedStarGift>(remove),
					MTP_vector<MTPInputSavedStarGift>(add),
					MTPVector<MTPInputSavedStarGift>())
			).done([=] {
				if (const auto strong = weakBox.get()) {
					state->saving = false;
					strong->closeBox();
				}
				session->data().notifyGiftsUpdate(base::duplicate(changes));
				if (const auto strong = weak.get()) {
					strong->reloadCollection(id);
				}
			}).fail([=](const MTP::Error &error) {
				if (const auto strong = weakBox.get()) {
					state->saving = false;
					if (!Ui::ShowGiftErrorToast(strong->uiShow(), error)) {
						strong->uiShow()->showToast(error.type());
					}
				}
			}).send();
		});
	}));
}

void InnerWidget::refreshCollectionsTabs() {
	if (_collections.empty() || _addingToCollectionId) {
		if (base::take(_collectionsTabs)) {
			resizeToWidth(width());
		}
		return;
	}

	auto tabs = std::vector<Ui::SubTabs::Tab>();
	tabs.push_back({
		.id = u"all"_q,
		.text = tr::lng_gift_collection_all(tr::now, tr::marked),
	});
	for (const auto &collection : _collections) {
		auto &per = _perCollection[collection.id];
		if (!per.allLoaded) {
			per.total = collection.count;
		}

		auto title = TextWithEntities();
		if (collection.icon) {
			title.append(
				Data::SingleCustomEmoji(collection.icon)
			).append(' ');
		}
		title.append(collection.title);
		tabs.push_back({
			.id = QString::number(collection.id),
			.text = std::move(title),
		});
	}
	if (_peer->canManageGifts()) {
		tabs.push_back({
			.id = u"add"_q,
			.text = { '+' + tr::lng_gift_collection_add(tr::now) },
		});
	}
	const auto context = Core::TextContext({
		.session = &_window->session(),
	});
	if (!_collectionsTabs) {
		const auto selectedId = _descriptor.current().collectionId;
		const auto selected = (selectedId > 0
			&& ranges::contains(
				_collections,
				selectedId,
				&Data::GiftCollection::id))
			? QString::number(selectedId)
			: u"all"_q;
		const auto tabsCount = tabs.size();
		_collectionsTabs = std::make_unique<Ui::SubTabs>(
			this,
			st::collectionSubTabs,
			Ui::SubTabs::Options{ .selected = selected, .centered = true },
			std::move(tabs),
			context);
		_collectionsTabs->setPinnedInterval(0, 1);
		_collectionsTabs->setPinnedInterval(tabsCount - 1, tabsCount);
		_collectionsTabs->show();

		_collectionsTabs->activated(
		) | rpl::on_next([=](const QString &id) {
			if (id == u"add"_q) {
				const auto added = [=](MTPStarGiftCollection result) {
					collectionAdded(result);
				};
				_window->uiShow()->show(Box(
					NewCollectionBox,
					_window,
					peer(),
					Data::SavedStarGiftId(),
					crl::guard(this, added)));
			} else {
				_collectionsTabs->setActiveTab(id);

				auto now = _descriptor.current();
				now.collectionId = (id == u"all"_q) ? 0 : id.toInt();
				_descriptorChanges.fire(std::move(now));
			}
		}, _collectionsTabs->lifetime());

		_collectionsTabs->contextMenuRequests(
		) | rpl::on_next([=](const QString &id) {
			if (id == u"add"_q
				|| id == u"all"_q
				|| !_peer->canManageGifts()) {
				return;
			}
			showMenuForCollection(id.toInt());
		}, _collectionsTabs->lifetime());

		using ReorderUpdate = Ui::SubTabs::ReorderUpdate;
		_collectionsTabs->reorderUpdates(
		) | rpl::on_next([=](const ReorderUpdate &update) {
			if (update.state == ReorderUpdate::State::Applied) {
				reorderCollectionsLocally(update);
			}
		}, _collectionsTabs->lifetime());
	} else {
		const auto tabsCount = tabs.size();
		_collectionsTabs->setTabs(std::move(tabs), context);
		_collectionsTabs->clearPinnedIntervals();
		_collectionsTabs->setPinnedInterval(0, 1);
		if (_peer->canManageGifts()) {
			_collectionsTabs->setPinnedInterval(tabsCount - 1, tabsCount);
		}
	}
	resizeToWidth(width());
}

void InnerWidget::collectionRenamed(int id, QString name) {
	const auto i = ranges::find(_collections, id, &Data::GiftCollection::id);
	if (i != end(_collections)) {
		i->title = name;
		refreshCollectionsTabs();
	}
}

void InnerWidget::removeGiftFromCollection(
		Data::SavedStarGiftId giftId,
		int collectionId) {
	auto changes = Data::GiftsUpdate{
		.peer = _peer,
		.collectionId = collectionId,
		.removed = { giftId },
	};
	const auto session = &_window->session();
	const auto weak = base::make_weak(this);
	using Flag = MTPpayments_UpdateStarGiftCollection::Flag;
	session->api().request(
		MTPpayments_UpdateStarGiftCollection(
			MTP_flags(Flag::f_delete_stargift),
			_peer->input(),
			MTP_int(collectionId),
			MTPstring(),
			MTP_vector<MTPInputSavedStarGift>({
				Api::InputSavedStarGiftId(giftId)
			}),
			MTPVector<MTPInputSavedStarGift>(),
			MTPVector<MTPInputSavedStarGift>())
	).done([=](const MTPStarGiftCollection &result) {
		session->data().notifyGiftsUpdate(base::duplicate(changes));
		if (!weak) {
			return;
		}

		const auto i = ranges::find(
			_collections,
			collectionId,
			&Data::GiftCollection::id);
		if (i != end(_collections)) {
			const auto updated = FromTL(&_window->session(), result);
			*i = updated;

			auto &per = _perCollection[collectionId];
			per.total = updated.count;

			if (_descriptor.current().collectionId == collectionId) {
				const auto it = ranges::find(
					*_list,
					giftId,
					[](const Entry &entry) { return entry.gift.manageId; });
				if (it != end(*_list)) {
					endGiftStroke();
					_selectedGifts.remove(KeyForGift(it->gift));
					_list->erase(it);
					updateSelectionBar();
					refreshSearchStatus();
					if (_dragging.index >= 0) {
						cancelDragging();
					}
					refreshButtons();
				}
			}

			const auto giftIt = ranges::find(
				per.list,
				giftId,
				[](const Entry &entry) { return entry.gift.manageId; });
			if (giftIt != end(per.list)) {
				per.list.erase(giftIt);
			}

			if (_addingToCollectionId == collectionId) {
				auto currentChanges = _collectionChanges.current();
				currentChanges.removed.push_back(giftId);
				_collectionChanges = std::move(currentChanges);
			}

			refreshCollectionsTabs();
		}
	}).fail([=, show = _window->uiShow()](const MTP::Error &error) {
		if (!Ui::ShowGiftErrorToast(show, error)) {
			show->showToast(error.type());
		}
	}).send();
}

void InnerWidget::collectionRemoved(int id) {
	auto now = _descriptor.current();
	if (now.collectionId == id) {
		now.collectionId = 0;
		_descriptorChanges.fire(std::move(now));
	}
	Assert(_entries != &_perCollection[id]);
	_perCollection.erase(id);
	const auto removeFrom = [&](Entries &entries) {
		for (auto &entry : entries.list) {
			entry.gift.collectionIds.erase(
				ranges::remove(entry.gift.collectionIds, id),
				end(entry.gift.collectionIds));
		}
	};
	removeFrom(_all);
	for (auto &[_, entries] : _perCollection) {
		removeFrom(entries);
	}

	const auto i = ranges::find(_collections, id, &Data::GiftCollection::id);
	if (i != end(_collections)) {
		_collections.erase(i);
		refreshCollectionsTabs();
	}
}

int InnerWidget::resizeGetHeight(int width) {
	const auto padding = st::giftBoxPadding;
	const auto count = int(_list->size());
	const auto available = width - padding.left() - padding.right();
	const auto skipw = st::giftBoxGiftSkip.x();
	_perRow = std::min(
		(available + skipw) / (_singleMin.width() + skipw),
		std::max(count, 1));
	if (!_perRow) {
		return 0;
	}
	auto result = 0;
	if (_searchBar) {
		_searchBar->resizeToWidth(std::max(width - _filters->width(), 1));
		_searchBar->moveToLeft(0, 0);
		result += _searchBar->height();
		_filters->moveToRight(
			padding.right(),
			(result - _filters->height()) / 2);
		const auto gap = style::ConvertScale(6);
		auto needed = 0;
		for (const auto chip : _chips) {
			needed += chip->contentWidth() + style::ConvertScale(18);
		}
		const auto columns = (needed + 3 * gap <= available) ? 4 : 2;
		const auto buttonWidth = (available - (columns - 1) * gap) / columns;
		auto x = padding.left();
		for (auto i = 0; i != int(_chips.size()); ++i) {
			const auto chip = _chips[i];
			const auto w = (columns == 2)
				? buttonWidth
				: chip->contentWidth() + style::ConvertScale(18)
					+ (available - needed - 3 * gap) / 4;
			chip->setFullWidth(w);
			chip->moveToLeft(x, result);
			x += w + gap;
			if ((i + 1) % columns == 0) {
				x = padding.left();
				result += chip->height() + gap;
			}
		}
		if (!_searchStatus->isHidden()) {
			_searchStatus->resizeToWidth(available);
			_searchStatus->moveToLeft(padding.left(), result);
			result += _searchStatus->height() + padding.top();
		}
	}
	if (_collectionsTabs && !_collectionsTabs->isHidden()) {
		result += padding.top();
		_collectionsTabs->resizeToWidth(width);
		_collectionsTabs->move(0, result);
		result += _collectionsTabs->height() + padding.top();
	} else {
		result += _searchBar ? padding.top() : padding.bottom();
	}
	_gridTop = result;

	const auto singlew = std::min(
		((available + skipw) / _perRow) - skipw,
		2 * _singleMin.width());
	Assert(singlew >= _singleMin.width());
	const auto singleh = _singleMin.height();

	_single = QSize(singlew, singleh);
	const auto rows = (count + _perRow - 1) / _perRow;
	const auto rowsPerCount = (rows || searching() || _searchFailed)
		? rows
		: ((std::min(_entries->total, kPerPage) + _perRow - 1) / _perRow);
	const auto skiph = st::giftBoxGiftSkip.y();

	const auto resultPerCount = result
		+ (rowsPerCount
			? (padding.bottom() + rowsPerCount * (singleh + skiph) - skiph)
			: 0);
	result += rows
		? (padding.bottom() + rows * (singleh + skiph) - skiph)
		: 0;

	if (const auto about = _about.get()) {
		const auto margin = st::giftListAboutMargin;
		about->resizeToWidth(width - margin.left() - margin.right());
		about->moveToLeft(margin.left(), result + margin.top());
		result += margin.top() + about->height() + margin.bottom();
	}

	return std::max(result, resultPerCount)
		+ (selectingGifts() ? _selectionBar->height() : 0);
}

void InnerWidget::saveState(not_null<Memento*> memento) {
	auto state = std::make_unique<ListState>();
	memento->setListState(std::move(state));
}

void InnerWidget::restoreState(not_null<Memento*> memento) {
	if (const auto state = memento->listState()) {

	}
}

void InnerWidget::fillMenu(const Ui::Menu::MenuCallback &addAction) {
	const auto canManage = _peer->canManageGifts();
	if (_selectionBar && !_batch && (selectingGifts()
		|| ranges::any_of(*_list, [=](const Entry &entry) {
			return canSelectGift(entry.gift);
		}))) {
		if (selectingGifts()) {
			addAction(tr::lng_cancel(tr::now), [=] {
				cancelGiftSelection();
			}, &st::menuIconCancel);
		} else {
			addAction(tr::lng_gift_craft_select_title(tr::now), [=] {
				startGiftSelection();
			}, &st::menuIconSelect);
		}
	}
	const auto descriptor = _descriptor.current();
	const auto filter = descriptor.filter;
	const auto change = [=](Fn<void(Filter&)> update) {
		auto now = _descriptor.current();
		update(now.filter);
		_descriptorChanges.fire(std::move(now));
	};

	const auto collectionId = descriptor.collectionId;
	if (!collectionId) {
		if (filter.sortByValue) {
			addAction(tr::lng_peer_gifts_filter_by_date(tr::now), [=] {
				change([](Filter &filter) { filter.sortByValue = false; });
			}, &st::menuIconSchedule);
		} else {
			addAction(tr::lng_peer_gifts_filter_by_value(tr::now), [=] {
				change([](Filter &filter) { filter.sortByValue = true; });
			}, &st::menuIconEarn);
		}
		if (canManage && !_addingToCollectionId) {
			const auto peer = _peer;
			const auto weak = base::make_weak(_window);
			addAction(tr::lng_gift_collection_add(tr::now), [=] {
				if (const auto strong = weak.get()) {
					const auto added = [=](MTPStarGiftCollection result) {
						collectionAdded(result);
					};
					strong->uiShow()->show(Box(
						NewCollectionBox,
						strong,
						peer,
						Data::SavedStarGiftId(),
						crl::guard(this, added)));
				}
			}, &st::menuIconAddToFolder);
		}
	} else if (canManage) {
		addAction(tr::lng_gift_collection_add_button(tr::now), [=] {
			editCollectionGifts(collectionId);
		}, &st::menuIconGiftPremium);

		addAction({
			.text = tr::lng_gift_collection_delete(tr::now),
			.handler = [=] { confirmDeleteCollection(collectionId); },
			.icon = &st::menuIconDeleteAttention,
			.isAttention = true,
		});
	}

	if (canManage || !collectionId) {
		addAction({ .isSeparator = true });
	}
	fillGiftTypes(addAction);
}

void InnerWidget::fillGiftTypes(const Ui::Menu::MenuCallback &addAction) {
	const auto canManage = _peer->canManageGifts();
	const auto filter = _descriptor.current().filter;
	const auto change = [=](Fn<void(Filter&)> update) {
		auto now = _descriptor.current();
		update(now.filter);
		_descriptorChanges.fire(std::move(now));
	};
	addAction(tr::lng_peer_gifts_filter_unlimited(tr::now), [=] {
		change([](Filter &filter) {
			filter.skipUnlimited = !filter.skipUnlimited;
			if (filter.skipUnlimited
				&& filter.skipUpgradable
				&& filter.skipLimited
				&& filter.skipUnique) {
				filter.skipLimited = false;
			}
		});
	}, filter.skipUnlimited ? nullptr : &st::mediaPlayerMenuCheck);
	addAction(tr::lng_peer_gifts_filter_limited(tr::now), [=] {
		change([](Filter &filter) {
			filter.skipLimited = !filter.skipLimited;
			if (filter.skipUpgradable
				&& filter.skipUnlimited
				&& filter.skipLimited
				&& filter.skipUnique) {
				filter.skipUnlimited = false;
			}
		});
	}, filter.skipLimited ? nullptr : &st::mediaPlayerMenuCheck);
	addAction(tr::lng_peer_gifts_filter_upgradable(tr::now), [=] {
		change([](Filter &filter) {
			filter.skipUpgradable = !filter.skipUpgradable;
			if (filter.skipUpgradable
				&& filter.skipUnlimited
				&& filter.skipLimited
				&& filter.skipUnique) {
				filter.skipUnlimited = false;
			}
		});
	}, filter.skipUpgradable ? nullptr: &st::mediaPlayerMenuCheck);
	addAction(tr::lng_peer_gifts_filter_unique(tr::now), [=] {
		change([](Filter &filter) {
			filter.skipUnique = !filter.skipUnique;
			if (filter.skipUpgradable
				&& filter.skipUnlimited
				&& filter.skipLimited
				&& filter.skipUnique) {
				filter.skipUnlimited = false;
			}
		});
	}, filter.skipUnique ? nullptr : &st::mediaPlayerMenuCheck);

	if (canManage) {
		addAction({ .isSeparator = true });

		addAction(tr::lng_peer_gifts_filter_saved(tr::now), [=] {
			change([](Filter &filter) {
				filter.skipSaved = !filter.skipSaved;
				if (filter.skipSaved && filter.skipUnsaved) {
					filter.skipUnsaved = false;
				}
			});
		}, filter.skipSaved ? nullptr : &st::mediaPlayerMenuCheck);
		addAction(tr::lng_peer_gifts_filter_unsaved(tr::now), [=] {
			change([](Filter &filter) {
				filter.skipUnsaved = !filter.skipUnsaved;
				if (filter.skipSaved && filter.skipUnsaved) {
					filter.skipSaved = false;
				}
			});
		}, filter.skipUnsaved ? nullptr : &st::mediaPlayerMenuCheck);
	}
}

void InnerWidget::reorderCollectionsLocally(
		const Ui::SubTabs::ReorderUpdate &update) {
	if (!_collectionsTabs || !_peer->canManageGifts()) {
		return;
	}

	const auto collectionId = update.id.toInt();
	if (collectionId <= 0) {
		return;
	}

	const auto it = ranges::find(
		_collections,
		collectionId,
		&Data::GiftCollection::id);
	if (it == _collections.end()) {
		return;
	}

	const auto collection = *it;
	_collections.erase(it);

	const auto newPos = std::max(
		0,
		std::min(update.newPosition - 1, int(_collections.size())));
	_collections.insert(_collections.begin() + newPos, collection);

	_pendingCollectionReorder = true;
}

void InnerWidget::flushCollectionReorder() {
	if (!_pendingCollectionReorder || !_peer->canManageGifts()) {
		return;
	}

	auto order = QVector<MTPint>();
	for (const auto &c : _collections) {
		order.push_back(MTP_int(c.id));
	}

	_api.request(MTPpayments_ReorderStarGiftCollections(
		_peer->input(),
		MTP_vector<MTPint>(order)
	)).fail([show = _window->uiShow()](const MTP::Error &error) {
		show->showToast(error.type());
	}).send();

	_pendingCollectionReorder = false;
}

void InnerWidget::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	const auto index = giftFromGlobalPos(e->globalPos());
	if (index < 0 || index >= _list->size()) {
		return;
	}
	if (_stroke || _batch || isDraggedAnimating() || (selectingGifts()
		&& _selectionBar->geometry().contains(mapFromGlobal(e->globalPos())))) {
		return;
	}
	_pressedIndex = index;
	const auto collectionId = _descriptor.current().collectionId;
	const auto &gift = (*_list)[index].gift;
	const auto canDrag = !_addingToCollectionId
		&& !searching()
		&& !selectingGifts()
		&& (e->modifiers() & Qt::AltModifier)
		&& _peer->canManageGifts()
		&& _list->size() > 1
		&& (collectionId
			|| (!collectionId
				&& index < _list->size()
				&& (*_list)[index].gift.pinned));
	if (!canDrag && canSelectGift(gift)) {
		_stroke = GiftSelectionStroke{
			.start = e->globalPos(),
			.previous = mapFromGlobal(e->globalPos()),
			.selecting = !_selectedGifts.contains(KeyForGift(gift)),
		};
		grabMouse();
		e->accept();
	} else if (canDrag) {
		_dragging.enabled = false;
		_dragging.index = index;
		_dragging.lastSelected = index;
		_dragging.point = mapFromGlobal(e->globalPos()) - posFromIndex(index);
		_dragging.startPos = e->globalPos();
		grabMouse();
		e->accept();
		return;
	}
}

void InnerWidget::mouseMoveEvent(QMouseEvent *e) {
	if (_stroke) {
		if (e->buttons() & Qt::LeftButton) {
			updateGiftStroke(e->globalPos());
		} else {
			endGiftStroke();
		}
		return;
	}
	if (_dragging.index < 0) {
		updateSelected();
		return;
	}

	const auto draggedAnimating = isDraggedAnimating();

	if (!_dragging.enabled) {
		const auto distance
			= (e->globalPos() - _dragging.startPos).manhattanLength();
		if (distance > QApplication::startDragDistance()) {
			_dragging.enabled = true;
		}
	}

	if (!_dragging.enabled) {
		return;
	}

	e->accept();

	const auto currentPos = e->globalPos();
	auto selected = giftFromGlobalPos(currentPos);
	const auto collectionId = _descriptor.current().collectionId;
	if (!collectionId && selected >= 0) {
		auto pinnedCount = 0;
		for (const auto &entry : *_list) {
			if (entry.gift.pinned) {
				++pinnedCount;
			} else {
				break;
			}
		}
		if (selected >= pinnedCount) {
			selected = pinnedCount - 1;
		}
	}
	if (selected >= 0 && !draggedAnimating) {
		_dragging.lastSelected = selected;
	}

	if (_dragging.index >= 0
		&& _dragging.index < _list->size()
		&& _dragging.lastSelected >= 0
		&& !draggedAnimating) {
		for (auto i = 0; i < _list->size(); i++) {
			if (i == _dragging.index) {
				continue;
			}
			auto &entry = _shiftAnimations[i];
			const auto wasShift = entry.shift;
			const auto dragIndex = _dragging.index;
			const auto targetIndex = _dragging.lastSelected;

			if (dragIndex < targetIndex) {
				if (i > dragIndex && i <= targetIndex) {
					entry.shift = -1;
				} else {
					entry.shift = 0;
				}
			} else if (dragIndex > targetIndex) {
				if (i >= targetIndex && i < dragIndex) {
					entry.shift = 1;
				} else {
					entry.shift = 0;
				}
			} else {
				entry.shift = 0;
			}
			if (wasShift != entry.shift) {
				const auto fromPoint = posFromIndex(i + wasShift);
				const auto toPoint = posFromIndex(i + entry.shift);
				const auto toX = float64(toPoint.x());
				const auto toY = float64(toPoint.y());
				const auto ratio = [&] {
					const auto fromX = entry.xAnimation.value(toX);
					const auto ratioX = std::min(toX, fromX)
						/ std::max(toX, fromX);
					const auto fromY = entry.yAnimation.value(toY);
					const auto ratioY = std::min(toY, fromY)
						/ std::max(toY, fromY);
					return (ratioX == 1.)
						? ratioY
						: (ratioY == 1.)
						? ratioX
						: std::max(ratioX, ratioY);
				}();
				if (!entry.xAnimation.animating()) {
					entry.xAnimation.stop();
					entry.xAnimation.start(
						[this, i](float64 value) {
							for (auto &view : _views) {
								if (view.index == i && view.button) {
									view.button->moveToLeft(
										value,
										view.button->y());
								}
							}
						},
						fromPoint.x(),
						toX,
						st::fadeWrapDuration);
				} else {
					entry.xAnimation.change(
						toX,
						st::fadeWrapDuration * (1. - ratio),
						anim::linear);
				}
				if (!entry.yAnimation.animating()) {
					entry.yAnimation.stop();
					entry.yAnimation.start(
						[this, i](float64 value) {
							for (auto &view : _views) {
								if (view.index == i && view.button) {
									view.button->moveToLeft(
										view.button->x(),
										value);
								}
							}
						},
						fromPoint.y(),
						toY,
						st::fadeWrapDuration);
				} else {
					entry.yAnimation.change(
						toY,
						st::fadeWrapDuration * (1. - ratio),
						anim::linear);
				}
			}
		}

		for (auto &view : _views) {
			if (view.index >= 0 && view.button) {
				auto pos = posFromIndex(view.index);

				if (view.index == _dragging.index) {
					pos = mapFromGlobal(currentPos) - _dragging.point;
				} else {
					const auto it = _shiftAnimations.find(view.index);
					if (it != _shiftAnimations.end()) {
						const auto &entry = it->second;
						const auto toPos = posFromIndex(view.index + entry.shift);
						pos = QPoint(
							entry.xAnimation.value(toPos.x()),
							entry.yAnimation.value(toPos.y()));
					}
				}
				view.button->moveToLeft(pos.x(), pos.y());
			}
		}

		if (_draggedView && _draggedView->button) {
			auto pos = mapFromGlobal(currentPos) - _dragging.point;
			_draggedView->button->moveToLeft(pos.x(), pos.y());
			_draggedView->button->raise();
		}

		update();
	}

	checkForScrollAnimation();
}

void InnerWidget::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton || _pressedIndex < 0) {
		return;
	}
	if (_stroke) {
		updateGiftStroke(e->globalPos());
		if (!_stroke) {
			return;
		}
		const auto index = giftFromGlobalPos(e->globalPos());
		const auto click = !_stroke->active
			&& index >= 0
			&& index == _pressedIndex;
		const auto selected = _stroke->selecting;
		endGiftStroke();
		if (click) {
			const auto key = KeyForGift((*_list)[index].gift);
			if (selectingGifts()) {
				selectGift(key, selected);
				updateSelectionBar();
			} else if (e->modifiers() & Qt::ControlModifier) {
				startGiftSelection(key);
			} else {
				showGift(index);
			}
		}
		return;
	}
	const auto pressedIndex = std::exchange(_pressedIndex, -1);
	if (mouseGrabber() == this) {
		releaseMouse();
	}

	if (_dragging.enabled && _dragging.index >= 0 && !isDraggedAnimating()) {
		const auto fromPos = mapFromGlobal(e->globalPos()) - _dragging.point;
		const auto toPos = posFromIndex(_dragging.lastSelected);
		const auto wasPosition = _dragging.index;
		const auto nowPosition = _dragging.lastSelected;
		const auto finish = [=, this] {
			base::reorder(*_list, wasPosition, nowPosition);
			for (auto &view : _views) {
				view.index = base::reorder_index(
					view.index,
					wasPosition,
					nowPosition);
			}
			if (_draggedView) {
				_draggedView->index = nowPosition;
			}
			requestReorder(wasPosition, nowPosition);
			_dragging = {};
			_shiftAnimations.clear();
			refreshButtons();
		};
		auto &entry = _shiftAnimations[_dragging.index];
		entry.xAnimation.stop();
		entry.yAnimation.stop();
		entry.xAnimation.start(
			[finish, toPos, this](float64 value) {
				const auto index = _dragging.index;
				if (std::abs(value - toPos.x()) < 1.0
					&& index >= 0
					&& !_shiftAnimations[index].yAnimation.animating()) {
					finish();
					return;
				}
				for (auto &view : _views) {
					if (view.index == index && view.button) {
						view.button->moveToLeft(value, view.button->y());
					}
				}
				if (_draggedView
					&& _draggedView->index == index
					&& _draggedView->button) {
					_draggedView->button->moveToLeft(
						value,
						_draggedView->button->y());
				}
			},
			fromPos.x(),
			toPos.x(),
			st::fadeWrapDuration);
		entry.yAnimation.start(
			[finish, toPos, this](float64 value) {
				const auto index = _dragging.index;
				if (std::abs(value - toPos.y()) < 1.0
					&& index >= 0
					&& !_shiftAnimations[index].xAnimation.animating()) {
					finish();
					return;
				}
				for (auto &view : _views) {
					if (view.index == index && view.button) {
						view.button->moveToLeft(view.button->x(), value);
					}
				}
				if (_draggedView
					&& _draggedView->index == index
					&& _draggedView->button) {
					_draggedView->button->moveToLeft(
						_draggedView->button->x(),
						value);
				}
			},
			fromPos.y(),
			toPos.y(),
			st::fadeWrapDuration);
	} else {
		const auto index = giftFromGlobalPos(e->globalPos());
		_dragging = {};
		_shiftAnimations.clear();
		_draggedView = nullptr;
		if (pressedIndex >= 0 && index == pressedIndex && !selectingGifts()) {
			showGift(index);
		}
		refreshButtons();
	}
}

void InnerWidget::updateSelected() {
	if (_dragging.enabled) {
		return;
	}
	const auto selected = giftFromGlobalPos(QCursor::pos());
	if (_selected != selected) {
		_selected = selected;
	}
}

int InnerWidget::giftFromGlobalPos(const QPoint &p) const {
	const auto l = mapFromGlobal(p);
	if (!_perRow) {
		return -1;
	}
	const auto padding = st::giftBoxPadding;
	const auto vskip = _gridTop;
	const auto rowHeight = _single.height() + st::giftBoxGiftSkip.y();
	const auto row = (l.y() >= vskip)
		? ((l.y() - vskip) / rowHeight)
		: -1;
	const auto available = width() - padding.left() - padding.right();
	const auto skipw = st::giftBoxGiftSkip.x();
	const auto fullw = _perRow * (_single.width() + skipw) - skipw;
	const auto left = padding.left() + (available - fullw) / 2;
	const auto col = (l.x() >= left)
		? ((l.x() - left) / (_single.width() + skipw))
		: -1;
	if (row >= 0 && col >= 0 && col < _perRow) {
		if (!_dragging.enabled
			&& (((l.x() - left) % (_single.width() + skipw)) >= _single.width()
				|| ((l.y() - vskip) % rowHeight) >= _single.height())) {
			return -1;
		}
		const auto result = row * _perRow + col;
		return (result < _list->size()) ? result : -1;
	}
	return -1;
}

QPoint InnerWidget::posFromIndex(int index) const {
	if (!_perRow) {
		return {};
	}
	const auto padding = st::giftBoxPadding;
	const auto vskip = _gridTop;
	const auto available = width() - padding.left() - padding.right();
	const auto skipw = st::giftBoxGiftSkip.x();
	const auto skiph = st::giftBoxGiftSkip.y();
	const auto fullw = _perRow * (_single.width() + skipw) - skipw;
	const auto left = padding.left() + (available - fullw) / 2;
	const auto extend = _delegate.buttonExtend();
	return {
		left + (index % _perRow) * (_single.width() + skipw) - extend.left(),
		vskip + (index / _perRow) * (_single.height() + skiph) - extend.top(),
	};
}

bool InnerWidget::isDraggedAnimating() const {
	if (_dragging.index < 0) {
		return false;
	}
	const auto it = _shiftAnimations.find(_dragging.index);
	return (it == _shiftAnimations.end())
		? false
		: (it->second.xAnimation.animating()
			|| it->second.yAnimation.animating());
}

void InnerWidget::requestReorder(int fromIndex, int toIndex) {
	if (fromIndex == toIndex || !_peer->canManageGifts()) {
		return;
	}
	const auto collectionId = _descriptor.current().collectionId;
	if (collectionId) {
		auto order = QVector<MTPInputSavedStarGift>();
		order.reserve(_list->size());
		for (const auto &entry : *_list) {
			order.push_back(Api::InputSavedStarGiftId(entry.gift.manageId));
		}

		_api.request(
			MTPpayments_UpdateStarGiftCollection(
				MTP_flags(MTPpayments_UpdateStarGiftCollection::Flag::f_order),
				_peer->input(),
				MTP_int(collectionId),
				MTPstring(),
				MTPVector<MTPInputSavedStarGift>(),
				MTPVector<MTPInputSavedStarGift>(),
				MTP_vector<MTPInputSavedStarGift>(order))
		).done([=] {
			const auto i = ranges::find(
				_collections,
				collectionId,
				&Data::GiftCollection::id);
			if (i != end(_collections) && !_list->empty()) {
				i->icon = (*_list)[0].gift.info.document;
				refreshCollectionsTabs();
			}
		}).fail([show = _window->uiShow()](const MTP::Error &error) {
			if (!Ui::ShowGiftErrorToast(show, error)) {
				show->showToast(error.type());
			}
		}).send();
	} else {
		_window->session().recentSharedGifts().reorderPinned(
			_window->uiShow(),
			_peer,
			fromIndex,
			toIndex);
	}
}

void InnerWidget::reorderCollections(
		const Ui::SubTabs::ReorderUpdate &update) {
	reorderCollectionsLocally(update);
	flushCollectionReorder();
}

bool InnerWidget::eventHook(QEvent *e) {
	if (searching() && !_picker) {
		if (e->type() == QEvent::Hide) {
			stopSearchPage();
		} else if (e->type() == QEvent::Show) {
			scheduleSearch(kSearchPageDelay);
		}
	}
	if (_stroke && (e->type() == QEvent::UngrabMouse
			|| e->type() == QEvent::Hide
			|| e->type() == QEvent::WindowDeactivate)) {
		endGiftStroke();
	}
	return BoxContentDivider::eventHook(e);
}

void InnerWidget::focusOutEvent(QFocusEvent *e) {
	endGiftStroke();
	if (_dragging.enabled) {
		cancelDragging();
	}
	BoxContentDivider::focusOutEvent(e);
}

void InnerWidget::cancelDragging() {
	endGiftStroke();
	if (mouseGrabber() == this) {
		releaseMouse();
	}
	_scrollAnimation.stop();
	_dragging = {};
	_pressedIndex = -1;
	_shiftAnimations.clear();
	if (_draggedView) {
		_draggedView = nullptr;
	}
	refreshButtons();
}

void InnerWidget::updateScrollCallback() {
	if (_stroke && _stroke->active) {
		const auto delta = deltaFromEdge();
		if (!delta || !(QApplication::mouseButtons() & Qt::LeftButton)) {
			_scrollAnimation.stop();
			return;
		}
		const auto before = _visibleFrom;
		if (_scroll) {
			_scroll->scrollToY(_scroll->scrollTop() + delta);
		} else if (_scrollRequest) {
			_scrollRequest(std::max(0, before + delta), -1);
		}
		if (_visibleFrom == before) {
			_scrollAnimation.stop();
		} else {
			updateGiftStroke(QCursor::pos());
		}
		return;
	}
	if (!_scroll) {
		return;
	}
	const auto delta = deltaFromEdge();
	const auto oldTop = _scroll->scrollTop();
	_scroll->scrollToY(oldTop + delta);
	const auto newTop = _scroll->scrollTop();

	if (newTop == 0 || newTop == _scroll->scrollTopMax()) {
		_scrollAnimation.stop();
	}
}

void InnerWidget::checkForScrollAnimation() {
	const auto delta = deltaFromEdge();
	if (!delta || _scrollAnimation.animating()) {
		return;
	}
	_scrollAnimation.start();
}

int InnerWidget::deltaFromEdge() {
	if (_stroke && _stroke->active) {
		const auto point = mapFromGlobal(QCursor::pos());
		if (point.x() < 0 || point.x() >= width()) {
			return 0;
		}
		const auto zone = std::min(st::infoTopBarHeight,
			(_selectionBar->y() - _visibleFrom) / 3);
		const auto step = [=](int distance) {
			return std::max(1, int(std::min(zone * 2, zone - distance) * kScrollFactor));
		};
		if (zone > 0 && point.y() < _visibleFrom + zone && _visibleFrom > 0) {
			return -step(point.y() - _visibleFrom);
		}
		if (zone > 0 && point.y() >= _selectionBar->y() - zone && _visibleTill < height()) {
			return step(_selectionBar->y() - point.y());
		}
		return 0;
	}
	if (!_dragging.enabled || _dragging.index < 0 || !_scroll) {
		return 0;
	}

	const auto mousePos = QCursor::pos();
	const auto scrollGlobalRect = QRect(
		_scroll->mapToGlobal(QPoint(0, 0)),
		_scroll->size());

	const auto scrollTop = scrollGlobalRect.top();
	const auto scrollBottom = scrollGlobalRect.bottom();

	const auto scrollZone = 50;
	const auto topDistance = mousePos.y() - scrollTop;
	const auto bottomDistance = scrollBottom - mousePos.y();

	if (topDistance < scrollZone) {
		const auto effectiveDistance = std::max(1, scrollZone - topDistance);
		return -int(effectiveDistance * kScrollFactor);
	} else if (bottomDistance < scrollZone) {
		const auto effectiveDistance
			= std::max(1, scrollZone - bottomDistance);
		return int(effectiveDistance * kScrollFactor);
	}
	return 0;
}

Memento::Memento(not_null<Controller*> controller)
: ContentMemento(Tag{
	controller->giftsPeer(),
	controller->giftsCollectionId() }) {
}

Memento::Memento(not_null<PeerData*> peer, int collectionId)
: ContentMemento(Tag{ peer, collectionId }) {
}

Section Memento::section() const {
	return Section(Section::Type::PeerGifts);
}

object_ptr<ContentWidget> Memento::createWidget(
		QWidget *parent,
		not_null<Controller*> controller,
		const QRect &geometry) {
	auto result = object_ptr<Widget>(parent, controller);
	result->setInternalState(geometry, this);
	return result;
}

void Memento::setListState(std::unique_ptr<ListState> state) {
	_listState = std::move(state);
}

std::unique_ptr<ListState> Memento::listState() {
	return std::move(_listState);
}

Memento::~Memento() = default;

InlineGifts MakePeerGiftsInner(
		QWidget *parent,
		not_null<Window::SessionController*> window,
		not_null<PeerData*> peer,
		rpl::producer<Descriptor> descriptor,
		Fn<void(int, int)> scrollRequest) {
	auto widget = object_ptr<InnerWidget>(
		parent,
		window,
		peer,
		std::move(descriptor),
		nullptr);
	const auto raw = widget.data();
	raw->setScrollRequest(std::move(scrollRequest));
	return {
		.widget = std::move(widget),
		.fillMenu = [raw](const Ui::Menu::MenuCallback &addAction) {
			raw->fillMenu(addAction);
		},
		.descriptorChanges = raw->descriptorChanges(),
	};
}

Widget::Widget(QWidget *parent, not_null<Controller*> controller)
: ContentWidget(parent, controller)
, _descriptor(Descriptor{
	.collectionId = controller->giftsCollectionId(),
}) {
	_inner = setInnerWidget(
		object_ptr<InnerWidget>(
			this,
			controller->parentController(),
			controller->giftsPeer(),
			_descriptor.value(),
			scroll()));
	_emptyCollectionShown = _inner->collectionEmptyValue();
	_inner->notifyEnabled(
	) | rpl::take(1) | rpl::on_next([=](bool enabled) {
		_notifyEnabled = enabled;
		refreshBottom();
	}, _inner->lifetime());
	_inner->descriptorChanges(
	) | rpl::on_next([=](Descriptor descriptor) {
		_descriptor = descriptor;
	}, _inner->lifetime());
	_inner->scrollToTop() | rpl::on_next([=] {
		scrollTo({ 0, 0 });
	}, _inner->lifetime());

	rpl::combine(
		_descriptor.value(),
		_emptyCollectionShown.value()
	) | rpl::on_next([=] {
		refreshBottom();
	}, _inner->lifetime());
}

void Widget::refreshBottom() {
	const auto notify = _notifyEnabled.has_value();
	const auto descriptor = _descriptor.current();
	const auto shownId = descriptor.collectionId;
	const auto withButton = shownId
		&& peer()->canManageGifts()
		&& !_emptyCollectionShown.current();
	const auto wasBottom = _pinnedToBottom ? _pinnedToBottom->height() : 0;
	delete _pinnedToBottom.data();
	if (!notify && !withButton) {
		setScrollBottomSkip(0);
		_hasPinnedToBottom = false;
	} else if (withButton) {
		setupBottomButton(wasBottom);
	} else {
		setupNotifyCheckbox(wasBottom, *_notifyEnabled);
	}
}

void Widget::setupBottomButton(int wasBottomHeight) {
	_pinnedToBottom = Ui::CreateChild<Ui::SlideWrap<Ui::RpWidget>>(
		this,
		object_ptr<Ui::RpWidget>(this));
	const auto wrap = _pinnedToBottom.data();
	wrap->toggle(false, anim::type::instant);

	const auto bottom = wrap->entity();
	bottom->show();

	const auto button = Ui::CreateChild<Ui::RoundButton>(
		bottom,
		rpl::single(QString()),
		st::collectionEditBox.button);
	button->setText(tr::lng_gift_collection_add_button(
	) | rpl::map([](const QString &text) {
		return Ui::Text::IconEmoji(&st::collectionAddIcon).append(text);
	}));
	button->show();
	_hasPinnedToBottom = true;

	button->setClickedCallback([=] {
		if (const auto id = _descriptor.current().collectionId) {
			_inner->editCollectionGifts(id);
		} else {
			refreshBottom();
		}
	});

	const auto buttonTop = st::boxRadius;
	bottom->widthValue() | rpl::on_next([=](int width) {
		const auto normal = width - 2 * buttonTop;
		button->resizeToWidth(normal);
		const auto buttonLeft = (width - normal) / 2;
		button->moveToLeft(buttonLeft, buttonTop);
	}, button->lifetime());

	button->heightValue() | rpl::on_next([=](int height) {
		bottom->resize(bottom->width(), st::boxRadius + height);
	}, button->lifetime());

	const auto processHeight = [=] {
		setScrollBottomSkip(wrap->height());
		wrap->moveToLeft(wrap->x(), height() - wrap->height());
	};

	_inner->sizeValue(
	) | rpl::on_next([=](const QSize &s) {
		wrap->resizeToWidth(s.width());
		crl::on_main(wrap, processHeight);
	}, wrap->lifetime());

	rpl::combine(
		wrap->heightValue(),
		heightValue()
	) | rpl::on_next(processHeight, wrap->lifetime());

	if (_shown) {
		wrap->toggle(
			true,
			wasBottomHeight ? anim::type::instant : anim::type::normal);
	}
}

void Widget::showFinished() {
	_shown = true;
	if (const auto bottom = _pinnedToBottom.data()) {
		bottom->toggle(true, anim::type::normal);
	}
}

void Widget::setupNotifyCheckbox(int wasBottomHeight, bool enabled) {
	_pinnedToBottom = Ui::CreateChild<Ui::SlideWrap<Ui::RpWidget>>(
		this,
		object_ptr<Ui::RpWidget>(this));
	const auto wrap = _pinnedToBottom.data();
	wrap->toggle(false, anim::type::instant);

	const auto bottom = wrap->entity();
	bottom->show();

	const auto notify = Ui::CreateChild<Ui::Checkbox>(
		bottom,
		tr::lng_peer_gifts_notify(),
		enabled);
	notify->show();

	notify->checkedChanges() | rpl::on_next([=](bool checked) {
		const auto api = &controller()->session().api();
		const auto show = controller()->uiShow();
		using Flag = MTPpayments_ToggleChatStarGiftNotifications::Flag;
		api->request(MTPpayments_ToggleChatStarGiftNotifications(
			MTP_flags(checked ? Flag::f_enabled : Flag()),
			_inner->peer()->input()
		)).send();
		if (checked) {
			show->showToast(tr::lng_peer_gifts_notify_enabled(tr::now));
		}
	}, notify->lifetime());

	const auto &checkSt = st::defaultCheckbox;
	const auto checkTop = st::boxRadius + checkSt.margin.top();
	bottom->widthValue() | rpl::on_next([=](int width) {
		const auto normal = notify->naturalWidth()
			- checkSt.margin.left()
			- checkSt.margin.right();
		notify->resizeToWidth(normal);
		const auto checkLeft = (width - normal) / 2;
		notify->moveToLeft(checkLeft, checkTop);
	}, notify->lifetime());

	notify->heightValue() | rpl::on_next([=](int height) {
		bottom->resize(bottom->width(), st::boxRadius + height);
	}, notify->lifetime());

	const auto processHeight = [=] {
		setScrollBottomSkip(wrap->height());
		wrap->moveToLeft(wrap->x(), height() - wrap->height());
	};

	_inner->sizeValue(
	) | rpl::on_next([=](const QSize &s) {
		wrap->resizeToWidth(s.width());
		crl::on_main(wrap, processHeight);
	}, wrap->lifetime());

	rpl::combine(
		wrap->heightValue(),
		heightValue()
	) | rpl::on_next(processHeight, wrap->lifetime());

	if (_shown) {
		wrap->toggle(
			true,
			wasBottomHeight ? anim::type::instant : anim::type::normal);
	}
	_hasPinnedToBottom = true;
}

void Widget::fillTopBarMenu(const Ui::Menu::MenuCallback &addAction) {
	_inner->fillMenu(addAction);
}

rpl::producer<QString> Widget::title() {
	return tr::lng_peer_gifts_title();
}

rpl::producer<bool> Widget::desiredBottomShadowVisibility() {
	return _hasPinnedToBottom.value();
}

not_null<PeerData*> Widget::peer() const {
	return _inner->peer();
}

bool Widget::showInternal(not_null<ContentMemento*> memento) {
	if (!controller()->validateMementoPeer(memento)) {
		return false;
	}
	if (auto similarMemento = dynamic_cast<Memento*>(memento.get())) {
		if (similarMemento->peer() == peer()) {
			restoreState(similarMemento);
			return true;
		}
	}
	return false;
}

void Widget::setInternalState(
		const QRect &geometry,
		not_null<Memento*> memento) {
	setGeometry(geometry);
	Ui::SendPendingMoveResizeEvents(this);
	restoreState(memento);
}

std::shared_ptr<ContentMemento> Widget::doCreateMemento() {
	auto result = std::make_shared<Memento>(controller());
	saveState(result.get());
	return result;
}

void Widget::saveState(not_null<Memento*> memento) {
	memento->setScrollTop(scrollTopSave());
	_inner->saveState(memento);
}

void Widget::restoreState(not_null<Memento*> memento) {
	_inner->restoreState(memento);
	scrollTopRestore(memento->scrollTop());
}

std::shared_ptr<Info::Memento> Make(not_null<PeerData*> peer, int albumId) {
	return std::make_shared<Info::Memento>(
		std::vector<std::shared_ptr<ContentMemento>>(
			1,
			std::make_shared<Memento>(peer, albumId)));
}

} // namespace Info::PeerGifts
