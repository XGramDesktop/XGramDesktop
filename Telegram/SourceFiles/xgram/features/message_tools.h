#pragma once

#include <QtCore/QRegularExpression>
#include <QtCore/QStringList>

namespace XGram::Tools {

inline constexpr auto kMaxTemplates = 60;
inline constexpr auto kMaxTemplateLength = 4000;

inline bool SensitiveText(const QString &text) {
	if (text.size() < 5 || text.size() > 1024 * 1024) {
		return false;
	}
	static const auto pattern = QRegularExpression(
		QString::fromLatin1(
			R"(-----BEGIN (?:[A-Z0-9 ]+ )?PRIVATE KEY-----)"
			R"(|\b(?:gh[pousr]_|github_pat_|sk-(?:proj-)?|xox[baprs]-|AIza)[a-zA-Z0-9_\-]{16,})"
			R"(|\b\d{7,12}:[A-Za-z0-9_\-]{30,})"
			R"(|\beyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,})"
			R"(|\bBearer[ \t]+[A-Za-z0-9_.~+/=-]{12,})")
		+ QStringLiteral(
			R"(|(?:^|[\s"'])((?:api[_ -]?(?:hash|key|secret))|password|passwd|passcode|secret|access[_ -]?token|refresh[_ -]?token|bot[_ -]?token|token|пароль|токен|секрет|пин-код)["']?[ \t]*[:=][ \t]*["']?[^\s"']{4,})"),
		QRegularExpression::CaseInsensitiveOption);
	return pattern.match(text).hasMatch();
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
