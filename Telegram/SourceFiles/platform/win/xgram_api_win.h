#pragma once

#include <QtCore/QString>

extern const int &ApiId;
extern const QString &ApiHash;

namespace XGram {

[[nodiscard]] bool ConfigureLocalApi(const QString &directory);

} // namespace XGram
