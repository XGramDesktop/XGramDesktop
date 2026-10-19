/*
This file contains the public XGram links and labels.
Keep these values in one place so they can be updated without touching the
settings UI.
*/
#pragma once

#include <QString>

namespace XGram::Branding {

inline const auto kName = QStringLiteral("XGram");
inline const auto kDesktopName = QStringLiteral("XGram Desktop");

inline const auto kChannelUsername = QStringLiteral("tomatuvorsov");
inline const auto kCommunityChatUsername = QString();
inline const auto kCommunityChatLabel = QStringLiteral("Coming soon");

inline const auto kTranslationLabel = QStringLiteral("Coming soon");
inline const auto kTranslationUrl = QString();

inline const auto kDocumentationUrl = QStringLiteral("https://xgramdesktop.github.io/XGramDocs/");
inline const auto kDocumentationLabel = QStringLiteral("XGramDocs");

} // namespace XGram::Branding
