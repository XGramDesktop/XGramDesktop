// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ayu_lang.h"

#include "lang/lang_instance.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

namespace XGram {

void ApplyBundledLanguage(Lang::Instance &language) {
	const auto id = language.id();
	if (id != u"ru"_q && !id.startsWith(u"ru-"_q)
		&& language.baseId() != u"ru"_q) {
		return;
	}

	auto file = QFile(u":/gui/xgram/languages/ru.json"_q);
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto strings = QJsonDocument::fromJson(file.readAll()).object();
	for (auto i = strings.constBegin(); i != strings.constEnd(); ++i) {
		const auto key = u"ayu_"_q + i.key();
		language.applyValue(key.toUtf8(), i.value().toString().toUtf8());
	}
}

} // namespace XGram
