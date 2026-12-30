#pragma once

#include <QtCore/QStringList>

namespace XGram::Tools {

inline constexpr auto kMaxTemplates = 60;
inline constexpr auto kMaxTemplateLength = 4000;

inline int ActionIndex(int x, int width, int count) {
	if (x <= 0 || width <= 0 || count <= 1) {
		return 0;
	}
	return (x >= width) ? count - 1 : ((x + 1) * count - 1) / width;
}

inline QStringList ActionIds(const QString &saved) {
	const auto allowed = QStringList{
		QStringLiteral("reply"), QStringLiteral("copy"), QStringLiteral("forward"),
		QStringLiteral("pin"), QStringLiteral("edit"), QStringLiteral("select"),
		QStringLiteral("delete"),
	};
	auto result = QStringList();
	for (const auto &id : saved.split(QChar(','), Qt::SkipEmptyParts)) {
		if (allowed.contains(id) && !result.contains(id)) {
			result.push_back(id);
			if (result.size() == 5) {
				break;
			}
		}
	}
	return result;
}

inline QString CounterText(int count, int limit) {
	if (count <= 0 || limit <= 0) {
		return {};
	}
	const auto n = QString::number(count);
	return (count * 10 >= limit * 9)
		? n + QStringLiteral(" / ") + QString::number(limit)
		: n;
}

}
