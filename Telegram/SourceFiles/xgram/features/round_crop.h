#pragma once

#include <QtCore/QRectF>
#include <algorithm>

namespace XGram::RoundVideo {

constexpr auto kLimit = 60000;

inline QRect Crop(QSize size, QPointF center, double zoom) {
	const auto side = std::max(1, int(std::min(size.width(), size.height())
		* std::clamp(zoom, 0.3, 1.)));
	const auto x = int(center.x() * size.width()) - side / 2;
	const auto y = int(center.y() * size.height()) - side / 2;
	return QRect(
		std::clamp(x, 0, std::max(size.width() - side, 0)),
		std::clamp(y, 0, std::max(size.height() - side, 0)),
		side,
		side);
}

inline bool ValidSlice(qint64 from, qint64 till, qint64 length) {
	return from >= 0 && till > from && till <= length && till - from <= kLimit;
}

}
