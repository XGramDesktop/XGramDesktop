#pragma once

#include <QtCore/QMap>
#include <array>

class DocumentData;

namespace Data {
struct SavedStarGift;
}

namespace Window {
class SessionController;
}

namespace Info::PeerGifts {

enum class GiftFacet {
	Collection,
	Model,
	Backdrop,
	Symbol,
};

inline constexpr auto kGiftFacets = std::array{
	GiftFacet::Collection,
	GiftFacet::Model,
	GiftFacet::Backdrop,
	GiftFacet::Symbol,
};

[[nodiscard]] QString GiftFacetTitle(GiftFacet facet);

using GiftChoices = QMap<QString, QString>;

struct GiftFilters {
	std::array<GiftChoices, kGiftFacets.size()> choices;

	[[nodiscard]] const GiftChoices &get(GiftFacet facet) const;
	[[nodiscard]] bool empty() const;
	[[nodiscard]] bool matches(const Data::SavedStarGift &gift) const;
	void set(GiftFacet facet, GiftChoices values);
};

struct GiftChoice {
	QString name;
	QString series;
	QString rarity;
	QString slug;
	DocumentData *document = nullptr;
	QColor center;
	QColor edge;
	int minRarity = 0;
	int maxRarity = 0;
	int count = 0;
};

struct GiftPickerData {
	GiftFacet facet = GiftFacet::Collection;
	GiftFilters filters;
	QMap<QString, GiftChoice> options;
	int checked = 0;
	int total = 0;
	bool done = false;
	bool failed = false;
	rpl::event_stream<> changes;

	void add(const Data::SavedStarGift &gift);
};

void ShowGiftPicker(
	not_null<Window::SessionController*> window,
	std::shared_ptr<GiftPickerData> data,
	Fn<void(GiftChoices)> apply,
	Fn<void()> closed,
	Fn<void()> retry);

}
