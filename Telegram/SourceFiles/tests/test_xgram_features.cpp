#include "xgram/features/text_file.h"
#include "xgram/features/round_crop.h"
#include "xgram/features/transfer_rules.h"
#include "xgram/features/message_tools.h"
#include "xgram/features/music_queue.h"
#include <cstdlib>

namespace {

void Check(bool ok) {
	if (!ok) {
		std::abort();
	}
}

void ChatTools() {
	using namespace XGram::Tools;
	for (auto count = 2; count <= 5; ++count) {
		for (const auto width : { 241, 252, 317 }) {
			for (auto index = 0; index != count; ++index) {
				const auto left = (width * index) / count;
				const auto right = (width * (index + 1)) / count;
				Check(ActionIndex(left, width, count) == index);
				Check(ActionIndex((left + right) / 2, width, count) == index);
				Check(ActionIndex(right - 1, width, count) == index);
			}
			Check(ActionIndex(-1, width, count) == 0);
			Check(ActionIndex(width, width, count) == count - 1);
		}
	}
	Check(CounterText(0, 200).isEmpty());
	Check(CounterText(10, 0).isEmpty());
	Check(CounterText(179, 200) == QStringLiteral("179"));
	Check(CounterText(180, 200) == QStringLiteral("180 / 200"));
	Check(CounterText(234, 200) == QStringLiteral("234 / 200"));
	Check(ActionIds(QStringLiteral("x,delete,reply,reply,edit,select,copy,forward"))
		.join(QChar(',')) == QStringLiteral("delete,reply,edit,select,copy"));
}

void SongQueue() {
	using namespace XGram::Music;
	auto upcoming = std::vector<int>{ 5, 6, 7, 8, 9 };
	Check(MoveUpcoming(upcoming, 6, 2, 4));
	Check(upcoming == std::vector<int>({ 5, 6, 8, 9, 7 }));
	Check(MoveUpcoming(upcoming, 6, 4, 2));
	Check(!MoveUpcoming(upcoming, 6, 1, 2));
	Check(!MoveUpcoming(upcoming, 6, 2, 0));
	Check(!MoveUpcoming(upcoming, 6, 2, 5));
	Check(!MoveUpcoming(upcoming, 42, 2, 3));
	Check(upcoming == std::vector<int>({ 5, 6, 7, 8, 9 }));
	Check(Neighbor(0, -1, 3, true) == 2);
	Check(Neighbor(2, 1, 3, false) == -1);
	Check(Neighbor(0, -1, 3, false) == -1);
	Check(Neighbor(2, 1, 3, true) == 0);
	Check(Neighbor(0, 1, 0, true) == -1);
	Check(Neighbor(0, 1, 1, true) == 0);
	auto songs = std::vector<int>{ 1, 2, 3 };
	Check(!Modify(songs, 2, 2, Edit::Remove));
	Check(!Modify(songs, 5, 1, Edit::Next));
	Check(Modify(songs, 2, 1, Edit::Next));
	Check(songs == std::vector<int>({ 2, 1, 3 }));
	Check(Modify(songs, 2, 4, Edit::Append));
	Check(Modify(songs, 2, 1, Edit::Append));
	Check(Modify(songs, 2, 1, Edit::Up));
	Check(songs == std::vector<int>({ 2, 3, 1, 4 }));
	Check(Modify(songs, 2, 1, Edit::Down));
	Check(!Modify(songs, 2, 1, Edit::Down));
	Check(Modify(songs, 2, 4, Edit::Remove));
	Check(songs == std::vector<int>({ 2, 3, 1 }));
	Check(Modify(songs, 3, 0, Edit::ClearNext));
	Check(songs == std::vector<int>({ 2, 3 }));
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
	ChatTools();
	SongQueue();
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
