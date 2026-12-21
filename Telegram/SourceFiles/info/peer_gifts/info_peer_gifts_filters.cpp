#include "info/peer_gifts/info_peer_gifts_filters.h"

#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_star_gift.h"
#include "lang/lang_keys.h"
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

#include <QtGui/QRadialGradient>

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
	const auto first = choice.name.isEmpty();
	if (facet == GiftFacet::Collection) {
		if (first) {
			choice.name = title;
			choice.document = info.document;
		}
		return;
	}
	const auto fill = [&](const Data::UniqueGiftAttribute &attribute) {
		const auto value = attribute.rarityValue;
		if (first) {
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

struct Picker {
	std::shared_ptr<GiftPickerData> data;
	GiftChoices draft;
	QString query;
	rpl::event_stream<> updates;
};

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
		const auto document = option.document;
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
		const auto textWidth = right - nameLeft;
		const auto title = st::semiboldFont;
		const auto small = st::defaultTableSmallButton.style.font;
		auto info = QStringList();
		if (!_choice.series.isEmpty()) {
			info.push_back(_choice.series);
		}
		if (!_choice.rarity.isEmpty()) {
			info.push_back(_choice.rarity);
		}
		const auto top = (height() - title->height
			- (info.isEmpty() ? 0 : small->height)) / 2;
		p.setPen(st::windowBoldFg);
		p.setFont(title);
		p.drawText(nameLeft, top + title->ascent,
			title->elided(_choice.name, textWidth));
		if (!info.isEmpty()) {
			p.setPen(st::windowSubTextFg);
			p.setFont(small);
			p.drawText(nameLeft, top + title->height + small->ascent,
				small->elided(info.join(u" · "_q), textWidth));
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
		for (auto i = options.cbegin(); i != options.cend(); ++i) {
			const auto &choice = i.value();
			if (!query.isEmpty()
				&& !Normalize(choice.name).contains(query)
				&& !Normalize(choice.series).contains(query)) {
				continue;
			}
			keys.push_back(i.key());
		}
		const auto less = [&](const QString &a, const QString &b) {
			const auto difference = QString::compare(
				options.constFind(a)->name,
				options.constFind(b)->name,
				Qt::CaseInsensitive);
			if (!difference) {
				return a < b;
			}
			return difference < 0;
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
		std::shared_ptr<GiftPickerData> data,
		Fn<void(GiftChoices)> apply,
		Fn<void()> closed,
		Fn<void()> retry) {
	box->setTitle(rpl::single(GiftFacetTitle(data->facet)));
	box->setWidth(st::boxWideWidth);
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
	const auto list = box->addRow(
		object_ptr<ChoiceList>(box, picker),
		style::margins());
	const auto refresh = [=] {
		auto text = TextWithEntities();
		if (data->failed) {
			text.append(tr::link(tr::ayu_GiftSearchRetry(tr::now)));
		} else if (!data->done) {
			text.append(tr::lng_profile_loading(tr::now));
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
		std::move(data),
		std::move(apply),
		std::move(closed),
		std::move(retry)));
}

}
