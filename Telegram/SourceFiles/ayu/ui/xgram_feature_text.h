#pragma once

#include "lang/lang_instance.h"

namespace XGram {

[[nodiscard]] inline QString FeatureText(QString english, QString russian) {
	const auto &language = Lang::GetInstance();
	const auto id = language.id();
	return (id == u"ru"_q || id.startsWith(u"ru-"_q) || language.baseId() == u"ru"_q)
		? std::move(russian)
		: std::move(english);
}

} // namespace XGram
