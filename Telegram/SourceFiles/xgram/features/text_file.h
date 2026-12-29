#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringDecoder>
#include <optional>
#include <utility>

namespace XGram::TextFile {

inline constexpr auto kPreviewLimit = 512 * 1024;
inline constexpr auto kBlock = 16 * 1024;

inline std::optional<QString> Language(const QString &name) {
	const auto dot = name.lastIndexOf('.');
	if (dot < 0) {
		return std::nullopt;
	}
	const auto ext = name.mid(dot + 1).toLower();
	static constexpr struct {
		const char *extension;
		const char *language;
	} extensions[] = {
		{"txt", ""},
		{"log", ""},
		{"md", "markdown"},
		{"markdown", "markdown"},
		{"py", "python"},
		{"js", "javascript"},
		{"mjs", "javascript"},
		{"ts", "typescript"},
		{"tsx", "tsx"},
		{"jsx", "jsx"},
		{"json", "json"},
		{"c", "c"},
		{"h", "cpp"},
		{"cpp", "cpp"},
		{"cc", "cpp"},
		{"hpp", "cpp"},
		{"cs", "csharp"},
		{"java", "java"},
		{"kt", "kotlin"},
		{"go", "go"},
		{"rs", "rust"},
		{"swift", "swift"},
		{"rb", "ruby"},
		{"php", "php"},
		{"lua", "lua"},
		{"sh", "bash"},
		{"ps1", "powershell"},
		{"bat", "batch"},
		{"cmd", "batch"},
		{"html", "html"},
		{"xml", "xml"},
		{"css", "css"},
		{"scss", "scss"},
		{"sql", "sql"},
		{"yml", "yaml"},
		{"yaml", "yaml"},
		{"toml", "toml"},
		{"ini", "ini"},
		{"cfg", "ini"},
		{"conf", "ini"},
		{"csv", ""},
		{"diff", "diff"},
		{"patch", "diff"},
		{"cmake", "cmake"},
		{"gradle", "groovy"},
		{"dart", "dart"},
		{"vue", "html"}
	};
	for (const auto &entry : extensions) {
		if (ext == QLatin1String(entry.extension)) {
			return QString::fromLatin1(entry.language);
		}
	}
	return std::nullopt;
}

struct Part {
	QString text;
	int consumed = 0;
	bool more = false;
};

inline Part Decode(QByteArray bytes, bool more, bool preview) {
	if (more) {
		auto start = bytes.size() - 1;
		while (start >= 0 && (bytes[start] & 0xC0) == 0x80) {
			--start;
		}
		if (start < 0) {
			return {};
		}
		const auto lead = uchar(bytes[start]);
		const auto need = (lead >= 0xF0) ? 4 : (lead >= 0xE0) ? 3
			: (lead >= 0xC2) ? 2 : 1;
		if (start + need > bytes.size()) {
			bytes.truncate(start);
		}
		if (bytes.endsWith('\r')) {
			bytes.chop(1);
		}
	}
	auto decoder = QStringDecoder(
		QStringDecoder::Utf8,
		QStringConverter::Flag::Stateless);
	auto text = QString(decoder(bytes));
	if (decoder.hasError() || text.isEmpty()) {
		return {};
	}
	for (const auto ch : std::as_const(text)) {
		if (ch.category() == QChar::Other_Control
			&& ch != '\n' && ch != '\r' && ch != '\t') {
			return {};
		}
	}
	text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	text.replace(QChar('\r'), QChar('\n'));
	text.replace(QStringLiteral("\t"), QStringLiteral("    "));
	if (preview) {
		auto lines = 1;
		auto count = 0;
		auto index = 0;
		for (; index < text.size(); ++index) {
			const auto ch = text.at(index);
			if (count >= 2000 || (ch == '\n' && ++lines > 15)) {
				more = true;
				break;
			}
			count += !ch.isLowSurrogate();
			if (ch.isHighSurrogate() && index + 1 < text.size()) {
				++index;
			}
		}
		text.truncate(index);
		while (!text.isEmpty() && text.back().isSpace()) {
			text.chop(1);
		}
		if (text.isEmpty()) {
			return {};
		}
		if (more) {
			text += QStringLiteral("\n…");
		}
	}
	return { std::move(text), int(bytes.size()), more };
}

}
