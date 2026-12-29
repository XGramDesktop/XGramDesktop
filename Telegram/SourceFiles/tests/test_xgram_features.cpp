#include "xgram/features/text_file.h"
#include <cstdlib>

namespace {

void Check(bool ok) {
	if (!ok) {
		std::abort();
	}
}

void TextFiles() {
	using namespace XGram::TextFile;
	Check(Language(QStringLiteral("source.TS")).has_value());
	Check(!Language(QStringLiteral("source.exe")));
	Check(Decode(QByteArray("m\0x", 3), false, true).text.isEmpty());
	Check(Decode(QByteArray("\xff"), false, true).text.isEmpty());
	const auto input = QByteArray("\xef\xbb\xbf") + QStringLiteral("Тест\r\n").toUtf8();
	Check(Decode(input, false, true).text == QStringLiteral("Тест"));
	auto bytes = QByteArray(kBlock - 2, 'x');
	bytes += "\xf0\x9f";
	Check(Decode(bytes, true, false).consumed == kBlock - 2);
	Check(Decode(QByteArray("a\n").repeated(16), false, true).more);
	Check(Decode(QByteArray(2001, 'a'), false, true).more);
	Check(!Decode(QByteArray(2000, 'a'), false, true).more);
}

}

int main() {
	TextFiles();
	return 0;
}
