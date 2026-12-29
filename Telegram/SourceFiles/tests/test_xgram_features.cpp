#include "xgram/features/text_file.h"
#include "xgram/features/round_crop.h"
#include "xgram/features/transfer_rules.h"
#include <cstdlib>

namespace {

void Check(bool ok) {
	if (!ok) {
		std::abort();
	}
}

void TextFiles() {
	using namespace XGram::TextFile;
	for (const auto ext : {
		"txt", "md", "markdown", "log", "cpp", "h", "hpp", "c", "cs", "py",
		"js", "ts", "jsx", "tsx", "java", "kt", "go", "rs", "html", "css",
		"json", "xml", "yaml", "yml", "sql", "sh", "ps1"
	}) {
		Check(Language(QStringLiteral("source.") + QString::fromLatin1(ext)).has_value());
	}
	Check(Language(QStringLiteral("source.TS")).has_value());
	Check(!Language(QStringLiteral("source.exe")));
	Check(Decode(QByteArray("m\0x", 3), false, true).text.isEmpty());
	Check(Decode(QByteArray("\xff"), false, true).text.isEmpty());
	const auto input = QByteArray("\xef\xbb\xbf") + QStringLiteral("Тест\r\n").toUtf8();
	Check(Decode(input, false, true).text == QStringLiteral("Тест"));
	auto bytes = QByteArray(kBlock - 2, 'x');
	bytes += "\xf0\x9f";
	Check(Decode(bytes, true, false).consumed == kBlock - 2);
	const auto chunk = Decode(bytes, true, false);
	const auto emoji = Decode(bytes.mid(chunk.consumed) + "\x98\x8a", false, false);
	Check(emoji.text == QStringLiteral("😊"));
	Check(Decode(QByteArray(1999, 'a') + emoji.text.toUtf8(), false, true).text
		== QString(1999, QChar('a')) + emoji.text);
	Check(Decode(QByteArray("abc\r"), true, false).consumed == 3);
	Check(!Decode(QByteArray("\xf0\x9f"), false, false).consumed);
	Check(!Decode(QByteArray("a\n").repeated(14) + "b", false, true).more);
	Check(Decode(QByteArray("a\n").repeated(16), false, true).more);
	Check(Decode(QByteArray(2001, 'a'), false, true).more);
	Check(!Decode(QByteArray(2000, 'a'), false, true).more);
}

}

int main() {
	TextFiles();
	using namespace XGram::Transfer;
	Check(Pick(false, true, true) == Mode::Blocked);
	Check(Pick(true, false, true) == Mode::Copy);
	Check(Pick(true, true, false) == Mode::Copy);
	Check(Pick(true, true, true) == Mode::Forward);
	auto submission = Submission();
	Check(!submission.confirm(false) && !submission.submitted());
	Check(submission.confirm(true) && submission.submitted());
	Check(!submission.confirm(true) && !submission.confirm(false));
	using namespace XGram::RoundVideo;
	Check(ValidSlice(30000, 90000, 110000));
	Check(!ValidSlice(30000, 90001, 110000));
	Check(!ValidSlice(30000, 30000, 110000));
	Check(!ValidSlice(-1, 200, 201));
	Check(!ValidSlice(0, 1001, 1000));
	Check(Crop(QSize(400, 400), QPointF(.5, .5), 1.5).width() == 400);
	Check(Crop(QSize(400, 400), QPointF(.5, .5), .1).width() == 120);
	for (const auto size : { QSize(1920, 1080), QSize(1080, 1920) }) {
		for (const auto p : { QPointF(0, 0), QPointF(.5, .5), QPointF(1, 1) }) {
			const auto r = Crop(size, p, .75);
			Check(r.width() == r.height() && r.width() == 810);
			Check(QRect(QPoint(), size).contains(r));
		}
	}
	return 0;
}
