/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QLine>
#include <QtCore/QRect>

#include <algorithm>

namespace Info::PeerGifts {

struct GiftSelectionStroke {
	QPoint start;
	QPoint previous;
	bool selecting = false;
	bool active = false;

	[[nodiscard]] bool activate(QPoint global, int threshold) {
		active = active || (global - start).manhattanLength() >= threshold;
		return active;
	}
};

[[nodiscard]] inline bool CrossesGift(QPoint from, QPoint to, QRect rect) {
	if (rect.contains(from) || rect.contains(to)) {
		return true;
	}
	const auto bounds = QRect(
		QPoint(std::min(from.x(), to.x()), std::min(from.y(), to.y())),
		QPoint(std::max(from.x(), to.x()), std::max(from.y(), to.y())));
	if (!bounds.intersects(rect)) {
		return false;
	}
	const auto line = QLineF(from, to);
	const auto crosses = [&](QPoint a, QPoint b) {
		return line.intersects(QLineF(a, b), nullptr)
			== QLineF::BoundedIntersection;
	};
	return crosses(rect.topLeft(), rect.topRight())
		|| crosses(rect.bottomLeft(), rect.bottomRight())
		|| crosses(rect.topLeft(), rect.bottomLeft())
		|| crosses(rect.topRight(), rect.bottomRight());
}

} // namespace Info::PeerGifts
