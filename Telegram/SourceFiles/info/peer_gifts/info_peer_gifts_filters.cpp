#include "info/peer_gifts/info_peer_gifts_filters.h"

#include "apiwrap.h"
#include "ayu/ayu_settings.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_session.h"
#include "data/data_star_gift.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "settings/settings_common.h"
#include "ui/dynamic_image.h"
#include "ui/dynamic_thumbnails.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include "styles/style_credits.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

#include <QtCore/QDate>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtGui/QRadialGradient>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>

namespace Info::PeerGifts {
namespace {

[[nodiscard]] QString Normalize(const QString &text) {
	auto result = QString();
	for (const auto ch : text) {
		if (ch.isLetterOrNumber()) {
			result += ch.toCaseFolded();
		}
	}
	return result;
}

[[nodiscard]] QString SeriesKey(const Data::StarGift &info) {
	return QString::number(info.unique ? info.unique->initialGiftId : info.id);
}

[[nodiscard]] QString ChoiceKey(
		const Data::StarGift &info,
		GiftFacet facet) {
	if (facet == GiftFacet::Collection) {
		return SeriesKey(info);
	}
	const auto &unique = info.unique;
	if (!unique) {
		return {};
	}
	switch (facet) {
	case GiftFacet::Model:
		return SeriesKey(info) + '/' + QString::number(unique->model.document->id);
	case GiftFacet::Backdrop:
		return unique->backdrop.name.simplified().toCaseFolded();
	case GiftFacet::Symbol:
		return unique->pattern.name.simplified().toCaseFolded();
	default: Unexpected("Gift filter facet.");
	}
}

}

QString GiftFacetTitle(GiftFacet facet) {
	switch (facet) {
	case GiftFacet::Collection: return tr::ayu_GiftSeries(tr::now);
	case GiftFacet::Model: return tr::ayu_GiftModel(tr::now);
	case GiftFacet::Backdrop: return tr::ayu_GiftBackground(tr::now);
	case GiftFacet::Symbol: return tr::ayu_GiftSymbol(tr::now);
	}
	Unexpected("Gift facet title.");
}

const GiftChoices &GiftFilters::get(GiftFacet facet) const {
	return choices[int(facet)];
}

bool GiftFilters::empty() const {
	return ranges::all_of(choices, [](const auto &list) {
		return list.isEmpty();
	});
}

bool GiftFilters::matches(const Data::SavedStarGift &gift) const {
	for (const auto facet : kGiftFacets) {
		const auto &values = get(facet);
		if (!values.isEmpty() && !values.contains(ChoiceKey(gift.info, facet))) {
			return false;
		}
	}
	return true;
}

void GiftFilters::set(GiftFacet facet, GiftChoices values) {
	choices[int(facet)] = std::move(values);
	if (facet == GiftFacet::Collection || facet == GiftFacet::Model) {
		auto &models = choices[int(GiftFacet::Model)];
		const auto &series = get(GiftFacet::Collection);
		for (auto i = models.begin(); i != models.end();) {
			if (series.contains(i.key().section('/', 0, 0))) {
				++i;
			} else {
				i = models.erase(i);
			}
		}
	}
}

void GiftPickerData::add(const Data::SavedStarGift &gift) {
	const auto &info = gift.info;
	const auto &unique = info.unique;
	const auto &series = filters.get(GiftFacet::Collection);
	if (facet != GiftFacet::Collection
		&& (!unique || (!series.isEmpty() && !series.contains(SeriesKey(info))))) {
		return;
	}
	const auto key = ChoiceKey(info, facet);
	if (key.isEmpty()) {
		return;
	}
	const auto title = unique ? unique->title : info.resellTitle;
	if (facet == GiftFacet::Collection && title.isEmpty()) {
		return;
	}
	auto &choice = options[key];
	++choice.count;
	if (facet == GiftFacet::Collection) {
		if (choice.count == 1 || (unique && choice.slug.isEmpty())) {
			choice.name = title;
			choice.document = info.document;
			if (unique) {
				choice.slug = Normalize(unique->slug.section('-', 0, 0));
			}
		}
		return;
	}
	const auto fill = [&](const Data::UniqueGiftAttribute &attribute) {
		const auto value = attribute.rarityValue;
		if (choice.count == 1) {
			choice.name = attribute.name;
			choice.minRarity = choice.maxRarity = value;
			choice.rarity = Data::UniqueGiftAttributeText(attribute);
		} else if (value < choice.minRarity || value > choice.maxRarity) {
			choice.minRarity = std::min(value, choice.minRarity);
			choice.maxRarity = std::max(value, choice.maxRarity);
			choice.rarity = (choice.minRarity > 0)
				? QString::number(choice.minRarity / 10.)
					+ u"–"_q + QString::number(choice.maxRarity / 10.) + '%'
				: QString();
		}
	};
	if (facet == GiftFacet::Model) {
		fill(unique->model);
		choice.document = unique->model.document;
		choice.series = title;
	} else if (facet == GiftFacet::Backdrop) {
		fill(unique->backdrop);
		choice.center = unique->backdrop.centerColor;
		choice.edge = unique->backdrop.edgeColor;
	} else {
		fill(unique->pattern);
		choice.document = unique->pattern.document;
	}
}

namespace {

enum class Order {
	Name,
	Volume,
	Floor,
};

struct Quote {
	std::optional<double> volume;
	std::optional<double> floor;
	std::optional<double> change;
};

using Quotes = QMap<QString, Quote>;

[[nodiscard]] Quotes ReadQuotes(const QByteArray &bytes, QDate &date) {
	const auto root = QJsonDocument::fromJson(bytes).object();
	const auto prices = root.value(u"collections"_q).toObject();
	const auto stats = root.value(u"liquidityIntel"_q)
		.toObject().value(u"bySlug"_q).toObject();
	const auto updated = QDate::fromString(
		root.value(u"asOf"_q).toString(),
		Qt::ISODate);
	const auto today = QDateTime::currentDateTimeUtc().date();
	if (!updated.isValid() || updated.daysTo(today) > 2 || updated > today.addDays(1)) {
		return {};
	}
	date = updated;
	auto result = Quotes();
	for (auto i = prices.begin(); i != prices.end(); ++i) {
		const auto item = i.value().toObject();
		const auto daily = stats.value(i.key()).toObject()
			.value(u"velocity"_q).toObject().value(u"h24"_q).toObject();
		const auto floor = item.value(u"floor"_q);
		const auto change = item.value(u"ch1"_q);
		const auto volume = daily.value(u"sumGram"_q);
		auto quote = Quote();
		if (floor.toDouble() > 0 && item.value(u"hasToday"_q).toBool()
				&& !item.value(u"stale"_q).toBool()) {
			quote.floor = floor.toDouble();
			if (change.isDouble()) {
				quote.change = change.toDouble();
			}
		}
		if (volume.isDouble() && volume.toDouble() >= 0
				&& daily.value(u"count"_q).isDouble()
				&& daily.value(u"status"_q).toString() != u"unavailable"_q) {
			quote.volume = volume.toDouble();
		}
		if (quote.floor || quote.volume) {
			result.insert(Normalize(i.key()), quote);
		}
	}
	return result;
}

[[nodiscard]] QString FormatPrice(std::optional<double> value) {
	if (!value) {
		return u"—"_q;
	}
	const auto number = *value;
	const auto compact = (number >= 1000000)
		? (number / 1000000)
		: (number >= 10000)
		? (number / 1000)
		: number;
	const auto suffix = (number >= 1000000)
		? u"M"_q
		: (number >= 10000)
		? u"K"_q
		: QString();
	auto text = QString::number(compact, 'f', (compact < 1 && compact > 0) ? 3 : 2);
	while (text.endsWith('0')) {
		text.chop(1);
	}
	if (text.endsWith('.')) {
		text.chop(1);
	}
	return text.replace(u"."_q, QLocale().decimalPoint()) + suffix;
}

struct CatalogItem {
	DocumentData *document = nullptr;
	bool fresh = false;
};

struct Picker {
	std::shared_ptr<GiftPickerData> data;
	GiftChoices draft;
	QMap<QString, CatalogItem> catalog;
	Quotes quotes;
	QDate quoteDate;
	Order order = Order::Name;
	bool reverse = false;
	bool loadingMarket = false;
	QString query;
	rpl::event_stream<> updates;

	[[nodiscard]] bool collection() const {
		return data->facet == GiftFacet::Collection;
	}

	[[nodiscard]] Quote quote(const GiftChoice &option) const {
		const auto i = quotes.constFind(option.slug);
		return (i != quotes.cend())
			? i.value()
			: quotes.value(Normalize(option.name));
	}
};

void LoadMarket(not_null<Ui::GenericBox*> box, not_null<Picker*> picker) {
	static auto cached = Quotes();
	static auto cachedDate = QDate();
	static auto received = crl::time(0);
	if (!cached.isEmpty() && crl::now() - received < 30 * 60 * 1000) {
		picker->quotes = cached;
		picker->quoteDate = cachedDate;
		return;
	}
	if (AyuSettings::getInstance().reduceNetworkActivity()) {
		return;
	}
	picker->loadingMarket = true;
	const auto network = new QNetworkAccessManager(box);
	auto request = QNetworkRequest(QUrl(u"https://tggifts.com/data/observatory.json"_q));
	request.setTransferTimeout(15000);
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::SameOriginRedirectPolicy);
	const auto reply = network->get(request);
	constexpr auto kLimit = 12 * 1024 * 1024;
	QObject::connect(reply, &QNetworkReply::readyRead, box, [=] {
		if (reply->bytesAvailable() > kLimit) {
			reply->abort();
		}
	});
	QObject::connect(reply, &QNetworkReply::finished, box, [=] {
		picker->loadingMarket = false;
		if (reply->error() == QNetworkReply::NoError
			&& reply->bytesAvailable() <= kLimit) {
			picker->quotes = ReadQuotes(reply->readAll(), picker->quoteDate);
			if (!picker->quotes.isEmpty()) {
				cached = picker->quotes;
				cachedDate = picker->quoteDate;
				received = crl::now();
			}
		}
		reply->deleteLater();
		picker->updates.fire({});
	});
}

void LoadCatalog(
		not_null<Ui::GenericBox*> box,
		not_null<Picker*> picker,
		not_null<Main::Session*> session) {
	session->api().request(MTPpayments_GetStarGifts(
		MTP_int(0)
	)).done(crl::guard(box, [=](const MTPpayments_StarGifts &result) {
		if (result.type() != mtpc_payments_starGifts) {
			return;
		}
		const auto &data = result.c_payments_starGifts();
		for (const auto &gift : data.vgifts().v) {
			if (gift.type() != mtpc_starGift) {
				continue;
			}
			const auto &item = gift.c_starGift();
			const auto key = QString::number(uint64(item.vid().v));
			picker->catalog.insert(key, CatalogItem{
				.document = session->data().processDocument(item.vsticker()),
				.fresh = item.is_new(),
			});
		}
		picker->updates.fire({});
	})).send();
}

[[nodiscard]] int PriceWidth() {
	return style::ConvertScale(80);
}

[[nodiscard]] int Inset() {
	return style::ConvertScale(16);
}

class ChoiceRow final : public Ui::RippleButton {
public:
	ChoiceRow(QWidget *parent, not_null<Picker*> picker, QString key)
	: RippleButton(parent, st::defaultRippleAnimation)
	, _picker(picker)
	, _key(std::move(key))
	, _check(st::defaultCheck, _picker->draft.contains(_key), [=] { update(); }) {
		setClickedCallback([=] {
			if (_check.checked()) {
				_picker->draft.remove(_key);
			} else {
				_picker->draft.insert(_key, _choice.name);
			}
			_picker->updates.fire({});
		});
	}

	void refresh(const GiftChoice &option) {
		_choice = option;
		_check.setChecked(_picker->draft.contains(_key), anim::type::normal);
		const auto meta = _picker->catalog.value(_key);
		const auto document = meta.document ? meta.document : option.document;
		if (document != _document) {
			_document = document;
			_image = nullptr;
		}
		update();
	}

	QString accessibilityName() override {
		return _choice.name;
	}

private:
	void paintEvent(QPaintEvent *event) override {
		auto p = QPainter(this);
		if (isOver() || isDown()) {
			p.fillRect(rect(), st::windowBgOver);
		}
		paintRipple(p, 0, 0);
		const auto check = _check.getSize();
		_check.paint(p, Inset(), (height() - check.height()) / 2, width());
		const auto gap = style::ConvertScale(10);
		const auto left = Inset() + check.width() + gap;
		const auto side = style::ConvertScale(36);
		const auto icon = QRect(left, (height() - side) / 2, side, side);
		if (_choice.center.isValid()) {
			auto hq = PainterHighQualityEnabler(p);
			auto gradient = QRadialGradient(icon.center(), side * 0.72);
			gradient.setColorAt(0., _choice.center);
			gradient.setColorAt(1., _choice.edge);
			p.setPen(Qt::NoPen);
			p.setBrush(gradient);
			p.drawEllipse(icon);
		} else if (_document) {
			if (!_image) {
				_image = Ui::MakeDocumentThumbnailFit(_document, Data::FileOrigin());
				_image->subscribeToUpdates([=] { update(); });
			}
			p.drawImage(icon, _image->image(side));
		}
		const auto nameLeft = (_document || _choice.center.isValid())
			? left + side + gap
			: left;
		const auto right = width() - Inset();
		const auto textWidth = right - nameLeft - (_picker->collection()
			? 2 * PriceWidth() + gap
			: 0);
		const auto title = st::semiboldFont;
		const auto small = st::defaultTableSmallButton.style.font;
		const auto top = (height() - title->height - small->height) / 2;
		const auto line = top + title->height;
		const auto draw = [&](int x, int w, int y, const style::font &font,
				const style::color &color, const QString &text, bool end = false) {
			p.setPen(color);
			p.setFont(font);
			p.drawText(QRect(x, y, w, font->height),
				Qt::AlignVCenter | (end ? Qt::AlignRight : Qt::AlignLeft),
				font->elided(text, w));
		};
		draw(nameLeft, textWidth, top, title, st::windowBoldFg, _choice.name);
		auto info = QStringList();
		if (!_choice.series.isEmpty()) {
			info.push_back(_choice.series);
		}
		if (!_choice.rarity.isEmpty()) {
			info.push_back(_choice.rarity);
		}
		const auto fresh = _picker->catalog.value(_key).fresh;
		if (fresh) {
			info.push_front(tr::lng_premium_summary_new_badge(tr::now));
		}
		info.push_back(tr::ayu_GiftCount(tr::now).arg(_choice.count));
		draw(nameLeft, textWidth, line, small,
			fresh ? st::boxTextFgGood : st::windowSubTextFg,
			info.join(u" · "_q));
		if (_picker->collection()) {
			const auto quote = _picker->quote(_choice);
			const auto center = (height() - title->height) / 2;
			const auto col = PriceWidth();
			draw(right - 2 * col, col, center, st::normalFont, st::windowFg,
				FormatPrice(quote.volume), true);
			draw(right - col, col, quote.change ? top : center,
				title, st::windowBoldFg, FormatPrice(quote.floor), true);
			if (quote.change) {
				const auto value = *quote.change;
				const auto text = (value > 0 ? u"+"_q : QString())
					+ FormatPrice(value) + '%';
				draw(right - col, col, line, small,
					(value < 0) ? st::boxTextFgError
					: (value > 0) ? st::boxTextFgGood
					: st::windowSubTextFg, text, true);
			}
		}
	}

	const not_null<Picker*> _picker;
	const QString _key;
	Ui::RoundCheckView _check;
	GiftChoice _choice;
	DocumentData *_document = nullptr;
	std::shared_ptr<Ui::DynamicImage> _image;
};

class ChoiceList final : public Ui::RpWidget {
public:
	ChoiceList(QWidget *parent, not_null<Picker*> picker)
	: RpWidget(parent)
	, _picker(picker) {
	}

	void rebuild() {
		auto options = _picker->data->options;
		const auto &current = _picker->data->filters.get(_picker->data->facet);
		for (auto i = current.begin(); i != current.end(); ++i) {
			if (!options.contains(i.key())) {
				options.insert(i.key(), GiftChoice{ .name = i.value() });
			}
		}
		const auto query = Normalize(_picker->query);
		auto keys = std::vector<QString>();
		auto prices = QMap<QString, std::optional<double>>();
		for (auto i = options.cbegin(); i != options.cend(); ++i) {
			const auto &choice = i.value();
			if (!query.isEmpty()
				&& !Normalize(choice.name).contains(query)
				&& !Normalize(choice.series).contains(query)) {
				continue;
			}
			keys.push_back(i.key());
			if (_picker->order != Order::Name) {
				const auto quote = _picker->quote(choice);
				prices.insert(i.key(), (_picker->order == Order::Volume)
					? quote.volume
					: quote.floor);
			}
		}
		const auto less = [&](const QString &a, const QString &b) {
			if (_picker->order != Order::Name) {
				const auto x = prices.value(a);
				const auto y = prices.value(b);
				if (bool(x) != bool(y)) {
					return bool(x);
				} else if (x != y) {
					return _picker->reverse ? x < y : x > y;
				}
			}
			const auto difference = QString::compare(
				options.constFind(a)->name,
				options.constFind(b)->name,
				Qt::CaseInsensitive);
			if (!difference) {
				return a < b;
			}
			return (_picker->order == Order::Name && _picker->reverse)
				? (difference > 0)
				: (difference < 0);
		};
		ranges::sort(keys, less);
		auto unused = base::take(_rows);
		_visible.clear();
		for (const auto &key : keys) {
			auto row = unused.take(key);
			if (!row) {
				row = Ui::CreateChild<ChoiceRow>(this, _picker, key);
			}
			row->refresh(options.constFind(key).value());
			_rows.insert(key, row);
			_visible.push_back(row);
		}
		for (auto i = unused.cbegin(); i != unused.cend(); ++i) {
			i.value()->hide();
			_rows.insert(i.key(), i.value());
		}
		resizeToWidth(width());
		update();
	}

private:
	int resizeGetHeight(int newWidth) override {
		const auto rowHeight = style::ConvertScale(56);
		auto y = 0;
		for (const auto row : _visible) {
			row->setGeometry(0, y, newWidth, rowHeight);
			row->show();
			y += rowHeight;
		}
		return std::max(y, rowHeight * 3);
	}

	void paintEvent(QPaintEvent *event) override {
		if (!_visible.empty()) {
			return;
		}
		auto p = QPainter(this);
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		p.drawText(rect(), Qt::AlignCenter, _picker->data->failed
			? tr::ayu_GiftLoadFailed(tr::now)
			: _picker->data->done
			? tr::lng_search_tab_no_results(tr::now)
			: tr::lng_profile_loading(tr::now));
	}

	const not_null<Picker*> _picker;
	QMap<QString, ChoiceRow*> _rows;
	std::vector<ChoiceRow*> _visible;
};

void PreparePicker(
		not_null<Ui::GenericBox*> box,
		not_null<Main::Session*> session,
		std::shared_ptr<GiftPickerData> data,
		Fn<void(GiftChoices)> apply,
		Fn<void()> closed,
		Fn<void()> retry) {
	box->setTitle(rpl::single(GiftFacetTitle(data->facet)));
	box->setWidth(style::ConvertScale(460));
	box->setMaxHeight(st::boxMaxListHeight);
	box->addTopButton(st::boxTitleClose, [=] { box->closeBox(); });
	box->boxClosing() | rpl::take(1) | rpl::on_next(closed, box->lifetime());

	const auto picker = box->lifetime().make_state<Picker>();
	picker->data = data;
	picker->draft = data->filters.get(data->facet);
	const auto top = box->setPinnedToTopContent(
		object_ptr<Ui::VerticalLayout>(box));
	const auto search = ::Settings::AddRoundedSearchField(
		top,
		tr::lng_dlg_filter());
	box->setFocusCallback([=] { search->setFocus(); });
	const auto status = top->add(object_ptr<Ui::FlatLabel>(
		top,
		QString(),
		st::giftListAbout), st::boxRowPadding);
	status->setClickHandlerFilter([=](const auto &...) {
		if (data->failed) {
			retry();
		}
		return false;
	});
	if (picker->collection()) {
		LoadCatalog(box, picker, session);
		LoadMarket(box, picker);
		const auto source = top->add(object_ptr<Ui::FlatLabel>(
			top,
			QString(),
			st::giftListAbout), st::boxRowPadding);
		source->setToolTip(tr::ayu_GiftMarketTip(tr::now));
		const auto refresh = [=] {
			auto label = TextWithEntities{ picker->loadingMarket
				? tr::lng_profile_loading(tr::now)
				: picker->quotes.isEmpty()
				? tr::ayu_GiftNoMarket(tr::now)
				: tr::ayu_GiftMarket(tr::now) };
			if (picker->quoteDate.isValid() && !picker->quotes.isEmpty()) {
				label.append(u" · "_q + picker->quoteDate.toString(u"dd.MM"_q));
			}
			label.append("\n").append(tr::ayu_GiftMarketSource(tr::now))
				.append(tr::link(u"TG Gifts (tggifts.com)"_q, u"https://tggifts.com"_q))
				.append(u" · "_q).append(tr::link(
					u"CC BY 4.0"_q,
					u"https://creativecommons.org/licenses/by/4.0/"_q));
			source->setMarkedText(label);
		};
		picker->updates.events() | rpl::on_next(refresh, source->lifetime());
		refresh();
	}
	const auto header = top->add(object_ptr<Ui::FixedHeightWidget>(
		top,
		style::ConvertScale(32)));
	const auto list = box->addRow(
		object_ptr<ChoiceList>(box, picker),
		style::margins());
	const auto sortButton = [&](Order order, QString title) {
		const auto button = Ui::CreateChild<Ui::LinkButton>(header, title);
		const auto refresh = [=] {
			const auto active = (picker->order == order);
			const auto down = (order != Order::Name) != picker->reverse;
			button->setText(title + (active
				? (down ? u" ↓"_q : u" ↑"_q)
				: QString()));
			button->setColorOverride(active
				? st::windowActiveTextFg->c
				: st::windowSubTextFg->c);
			const auto y = (header->height() - button->height()) / 2;
			if (order == Order::Name) {
				button->moveToLeft(Inset(), y);
			} else {
				button->moveToRight(
					Inset() + (order == Order::Volume ? PriceWidth() : 0),
					y);
			}
		};
		header->widthValue() | rpl::on_next(refresh, button->lifetime());
		picker->updates.events() | rpl::on_next(refresh, button->lifetime());
		button->setClickedCallback([=] {
			picker->reverse = (picker->order == order) && !picker->reverse;
			picker->order = order;
			picker->updates.fire({});
			box->scrollToY(0);
		});
		button->show();
	};
	sortButton(Order::Name, u"A–Z"_q);
	if (picker->collection()) {
		sortButton(Order::Volume, tr::ayu_GiftVolume(tr::now));
		sortButton(Order::Floor, tr::ayu_GiftFloor(tr::now));
	}

	const auto refresh = [=] {
		auto text = TextWithEntities{ tr::ayu_GiftPickerSelected(tr::now)
			.arg(picker->draft.size()) };
		if (data->failed) {
			text.append(u" · "_q).append(tr::link(tr::ayu_GiftSearchRetry(tr::now)));
		} else if (!data->done) {
			text.append(u" · "_q).append(
				tr::ayu_GiftPickerChecked(tr::now).arg(data->checked));
			if (data->total > data->checked) {
				text.append(u" / "_q + QString::number(data->total));
			}
		}
		status->setMarkedText(text);
		list->rebuild();
	};
	picker->updates.events() | rpl::on_next(refresh, box->lifetime());
	data->changes.events() | rpl::on_next(refresh, box->lifetime());
	search->changes() | rpl::on_next([=] {
		picker->query = search->getLastText();
		list->rebuild();
		box->scrollToY(0);
	}, box->lifetime());
	box->addLeftButton(tr::ayu_GiftReset(), [=] {
		picker->draft.clear();
		picker->order = Order::Name;
		picker->reverse = false;
		search->setText(QString());
		picker->updates.fire({});
		box->scrollToY(0);
	});
	const auto accept = [=] {
		const auto values = picker->draft;
		box->closeBox();
		apply(values);
	};
	box->addButton(tr::ayu_GiftResults(), accept);
	refresh();
}

}

void ShowGiftPicker(
		not_null<Window::SessionController*> window,
		std::shared_ptr<GiftPickerData> data,
		Fn<void(GiftChoices)> apply,
		Fn<void()> closed,
		Fn<void()> retry) {
	window->uiShow()->show(Box(
		PreparePicker,
		&window->session(),
		std::move(data),
		std::move(apply),
		std::move(closed),
		std::move(retry)));
}

}
