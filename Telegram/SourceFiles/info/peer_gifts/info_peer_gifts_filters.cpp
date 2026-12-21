#include "info/peer_gifts/info_peer_gifts_filters.h"

#include "base/call_delayed.h"
#include "base/event_filter.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_star_gift.h"
#include "lang/lang_keys.h"
#include "settings/settings_common.h"
#include "ui/dynamic_image.h"
#include "ui/dynamic_thumbnails.h"
#include "ui/widgets/inner_dropdown.h"
#include "ui/widgets/scroll_area.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"

#include "styles/style_credits.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

#include <QtGui/QRadialGradient>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>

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

class GiftPickerBody final : public Ui::RpWidget {
public:
	GiftPickerBody(
		not_null<Ui::InnerDropdown*> menu,
		std::shared_ptr<GiftPickerData> data,
		int heightLimit,
		Fn<void(GiftChoices)> apply,
		Fn<void()> retry,
		Fn<void()> chooseCollection)
	: RpWidget(menu)
	, _limit(heightLimit) {
		const auto choose = (data->facet == GiftFacet::Model)
			&& data->filters.get(GiftFacet::Collection).isEmpty();
		_apply = Ui::CreateChild<Ui::RoundButton>(
			this,
			choose ? tr::ayu_GiftChooseSeries() : tr::ayu_GiftResults(),
			st::defaultActiveButton);
		_apply->setTextTransform(Ui::RoundButtonTextTransform::NoTransform);
		_apply->setFullRadius(true);
		_apply->show();
		_status = Ui::CreateChild<Ui::FlatLabel>(
			this,
			QString(),
			st::giftListAbout);
		_status->show();
		const auto hide = [=] {
			menu->hideAnimated(Ui::InnerDropdown::HideOption::IgnoreShow);
		};
		if (choose) {
			_status->setText(tr::ayu_GiftChooseFirst(tr::now));
			_apply->setClickedCallback([=] {
				hide();
				crl::on_main(chooseCollection);
			});
			return;
		}

		const auto picker = lifetime().make_state<Picker>();
		picker->data = data;
		picker->draft = data->filters.get(data->facet);
		_top = Ui::CreateChild<Ui::VerticalLayout>(this);
		const auto search = ::Settings::AddRoundedSearchField(
			_top,
			tr::lng_dlg_filter());
		_top->show();
		_status->setClickHandlerFilter([=](const auto &...) {
			if (data->failed) {
				retry();
			}
			return false;
		});
		_scroll = Ui::CreateChild<Ui::ScrollArea>(this, st::defaultSolidScroll);
		_list = _scroll->setOwnedWidget(object_ptr<ChoiceList>(_scroll, picker));
		_list->show();
		_scroll->show();
		const auto refresh = [=] {
			auto text = TextWithEntities();
			if (data->failed) {
				text.append(tr::link(tr::ayu_GiftSearchRetry(tr::now)));
			} else if (!data->done) {
				text.append(tr::lng_profile_loading(tr::now));
			}
			_status->setMarkedText(text);
			_status->setVisible(!text.empty());
			_list->rebuild();
			resizeToWidth(width());
		};
		picker->updates.events() | rpl::on_next(refresh, lifetime());
		data->changes.events() | rpl::on_next(refresh, lifetime());
		search->changes() | rpl::on_next([=] {
			picker->query = search->getLastText();
			_list->rebuild();
			_scroll->scrollToY(0);
		}, lifetime());
		_reset = Ui::CreateChild<Ui::LinkButton>(
			this,
			tr::ayu_GiftReset(tr::now));
		_reset->setClickedCallback([=] {
			picker->draft.clear();
			search->setText(QString());
			picker->updates.fire({});
			_scroll->scrollToY(0);
		});
		_reset->show();
		_apply->setClickedCallback([=] {
			const auto values = picker->draft;
			hide();
			apply(values);
		});
		base::call_delayed(menu->st().showDuration + 20, this, [=] {
			if (menu->isVisible() && !menu->isHiding()) {
				search->setFocus();
			}
		});
		refresh();
	}

private:
	int resizeGetHeight(int newWidth) override {
		if (newWidth <= 2 * Inset()) {
			return 0;
		}
		const auto inner = newWidth - 2 * Inset();
		const auto gap = style::ConvertScale(10);
		auto y = gap;
		if (_top) {
			_top->resizeToWidth(newWidth);
			_top->moveToLeft(0, 0);
			y = _top->height();
		}
		if (!_status->isHidden()) {
			_status->resizeToWidth(inner);
			_status->moveToLeft(Inset(), y);
			y += _status->height() + gap;
		}
		if (_scroll) {
			const auto height = std::max(
				style::ConvertScale(56),
				_limit - y - _apply->height() - 2 * gap);
			_scroll->setGeometry(0, y, newWidth, height);
			_list->resizeToWidth(newWidth);
			y += height + gap;
			_reset->moveToLeft(Inset(), y + (_apply->height() - _reset->height()) / 2);
		}
		const auto skip = _reset ? (_reset->width() + Inset()) : 0;
		_apply->setFullWidth(std::max(1, inner - skip));
		_apply->moveToLeft(Inset() + skip, y);
		return y + _apply->height() + gap;
	}

	const int _limit;
	Ui::VerticalLayout *_top = nullptr;
	Ui::FlatLabel *_status = nullptr;
	Ui::ScrollArea *_scroll = nullptr;
	ChoiceList *_list = nullptr;
	Ui::LinkButton *_reset = nullptr;
	Ui::RoundButton *_apply = nullptr;
};

}

void ShowGiftPicker(
		not_null<Ui::InnerDropdown*> menu,
		not_null<Ui::RpWidget*> anchor,
		QRect categories,
		std::shared_ptr<GiftPickerData> data,
		Fn<void(GiftChoices)> apply,
		Fn<void()> closed,
		Fn<void()> retry,
		Fn<void()> chooseCollection) {
	const auto parent = menu->parentWidget();
	const auto padding = menu->st().padding;
	const auto gap = style::ConvertScale(4);
	const auto width = std::min(
		style::ConvertScale(364),
		parent->width() - padding.left() - padding.right());
	const auto above = categories.top() - gap - padding.top();
	const auto below = parent->height() - categories.bottom() - 1
		- gap - padding.bottom();
	const auto desired = style::ConvertScale(396);
	const auto up = (below < desired && above > below);
	const auto height = std::max(1, std::min(desired, up ? above : below));
	const auto center = anchor->mapTo(parent, anchor->rect().center()).x();
	const auto left = std::clamp(
		center - width / 2,
		padding.left(),
		parent->width() - padding.right() - width);

	menu->setAutoHiding(false);
	menu->setHideStartCallback(std::move(closed));
	menu->setHiddenCallback([=] { menu->deleteLater(); });
	menu->setOwnedWidget(object_ptr<GiftPickerBody>(
		menu,
		std::move(data),
		height,
		std::move(apply),
		std::move(retry),
		std::move(chooseCollection)));
	menu->resizeToWidth(width + padding.left() + padding.right());
	menu->setMaxHeight(height + padding.top() + padding.bottom());
	const auto y = up
		? (categories.top() - gap - menu->height() + padding.bottom())
		: (categories.bottom() + 1 + gap - padding.top());
	menu->move(left - padding.left(), std::clamp(
		y,
		0,
		std::max(0, parent->height() - menu->height())));
	const auto close = [=] {
		if (!menu->isHidden() && !menu->isHiding()) {
			menu->hideAnimated(Ui::InnerDropdown::HideOption::IgnoreShow);
		}
	};
	base::install_event_filter(menu, anchor, [=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Hide || e->type() == QEvent::Resize
				|| e->type() == QEvent::Move) {
			close();
		}
		return base::EventFilterResult::Continue;
	});
	base::install_event_filter(QCoreApplication::instance(), [=](not_null<QEvent*> e) {
		if (menu->isHidden() || menu->isHiding()) {
			return base::EventFilterResult::Continue;
		}
		if (e->type() == QEvent::KeyPress
			&& static_cast<QKeyEvent*>(e.get())->key() == Qt::Key_Escape
			&& parent->isActiveWindow()) {
			close();
			return base::EventFilterResult::Cancel;
		} else if (e->type() == QEvent::MouseButtonPress) {
			const auto point = static_cast<QMouseEvent*>(e.get())->globalPos();
			if (!menu->rect().marginsRemoved(padding).contains(menu->mapFromGlobal(point))
				&& !anchor->rect().contains(anchor->mapFromGlobal(point))) {
				close();
			}
		}
		return base::EventFilterResult::Continue;
	}, menu->lifetime());
	using Origin = Ui::PanelAnimation::Origin;
	const auto right = (center > left + width / 2);
	menu->raise();
	menu->showAnimated(up
		? (right ? Origin::BottomRight : Origin::BottomLeft)
		: (right ? Origin::TopRight : Origin::TopLeft));
}

}
