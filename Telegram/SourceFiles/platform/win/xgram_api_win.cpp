#include "platform/win/xgram_api_win.h"

#include <QtCore/QFile>
#include <QtCore/QLocale>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtGui/QGuiApplication>
#include <QtGui/QRegularExpressionValidator>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <windows.h>
#include <dpapi.h>

namespace {

int ApplicationId = 0;
QString ApplicationHash;

[[nodiscard]] QByteArray Protect(QByteArray data, bool encrypt) {
	auto input = DATA_BLOB{
		DWORD(data.size()),
		reinterpret_cast<BYTE*>(data.data()),
	};
	auto output = DATA_BLOB();
	const auto ok = encrypt
		? CryptProtectData(&input, nullptr, nullptr, nullptr, nullptr,
			CRYPTPROTECT_UI_FORBIDDEN, &output)
		: CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
			CRYPTPROTECT_UI_FORBIDDEN, &output);
	SecureZeroMemory(input.pbData, input.cbData);
	if (!ok) {
		return {};
	}
	auto result = QByteArray(
		reinterpret_cast<const char*>(output.pbData),
		output.cbData);
	SecureZeroMemory(output.pbData, output.cbData);
	LocalFree(output.pbData);
	return result;
}

[[nodiscard]] bool Valid(int id, const QString &hash) {
	static const auto pattern = QRegularExpression(
		QStringLiteral("\\A[0-9a-fA-F]{32}\\z"));
	return id > 0 && pattern.match(hash).hasMatch();
}

[[nodiscard]] bool Load(const QString &path) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly) || file.size() > 4096) {
		return false;
	}
	auto bytes = Protect(file.readAll(), false);
	const auto split = bytes.indexOf(':');
	if (split <= 0) {
		return false;
	}
	const auto id = bytes.first(split).toInt();
	const auto hash = QString::fromLatin1(bytes.sliced(split + 1));
	SecureZeroMemory(bytes.data(), bytes.size());
	if (!Valid(id, hash)) {
		return false;
	}
	ApplicationId = id;
	ApplicationHash = hash;
	return true;
}

[[nodiscard]] bool Save(const QString &path, int id, const QString &hash) {
	const auto data = Protect(QByteArray::number(id) + ':' + hash.toLatin1(), true);
	auto file = QSaveFile(path);
	return !data.isEmpty()
		&& file.open(QIODevice::WriteOnly)
		&& file.write(data) == data.size()
		&& file.commit();
}

} // namespace

const int &ApiId = ApplicationId;
const QString &ApiHash = ApplicationHash;

bool XGram::ConfigureLocalApi(const QString &directory) {
	const auto path = directory + QStringLiteral("xgram-api.dat");
	if (!(QGuiApplication::queryKeyboardModifiers() & Qt::ShiftModifier)
		&& Load(path)) {
		return true;
	}

	const auto ru = (QLocale::system().language() == QLocale::Russian);
	auto dialog = QDialog();
	dialog.setAttribute(Qt::WA_QuitOnClose, false);
	dialog.setWindowTitle(QStringLiteral("XGram Desktop"));
	dialog.setMinimumWidth(420);
	auto layout = new QVBoxLayout(&dialog);
	layout->setContentsMargins(24, 22, 24, 20);
	layout->setSpacing(14);
	const auto title = new QLabel(ru
		? QStringLiteral("Настройка Telegram API")
		: QStringLiteral("Set up the Telegram API"));
	auto font = title->font();
	font.setBold(true);
	font.setPointSizeF(font.pointSizeF() * 1.35);
	title->setFont(font);
	layout->addWidget(title);
	const auto details = new QLabel(ru
		? QStringLiteral("Получите API ID и API hash своего приложения в разделе "
			"<a href=\"https://my.telegram.org/apps\">API development tools</a>. "
			"Данные сохранятся на этом компьютере для вашей учётной записи Windows.")
		: QStringLiteral("Get your application's API ID and API hash from "
			"<a href=\"https://my.telegram.org/apps\">API development tools</a>. "
			"They will be saved locally for this Windows user."));
	details->setWordWrap(true);
	details->setOpenExternalLinks(true);
	layout->addWidget(details);
	const auto fields = new QFormLayout();
	const auto id = new QLineEdit();
	id->setValidator(new QRegularExpressionValidator(
		QRegularExpression(QStringLiteral("[1-9][0-9]{0,9}")), id));
	const auto hash = new QLineEdit();
	hash->setEchoMode(QLineEdit::Password);
	hash->setValidator(new QRegularExpressionValidator(
		QRegularExpression(QStringLiteral("[a-fA-F0-9]{32}")), hash));
	fields->addRow(QStringLiteral("API ID"), id);
	fields->addRow(QStringLiteral("API hash"), hash);
	layout->addLayout(fields);
	const auto status = new QLabel(ru
		? QStringLiteral("Для изменения данных зажмите Shift при запуске XGram.")
		: QStringLiteral("Hold Shift when opening XGram to change these settings."));
	status->setWordWrap(true);
	layout->addWidget(status);
	const auto buttons = new QDialogButtonBox(
		QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	const auto save = buttons->button(QDialogButtonBox::Ok);
	save->setText(ru ? QStringLiteral("Продолжить") : QStringLiteral("Continue"));
	save->setDefault(true);
	save->setEnabled(false);
	buttons->button(QDialogButtonBox::Cancel)->setText(
		ru ? QStringLiteral("Отмена") : QStringLiteral("Cancel"));
	layout->addWidget(buttons);
	const auto update = [=] {
		save->setEnabled(Valid(id->text().toInt(), hash->text()));
	};
	QObject::connect(id, &QLineEdit::textChanged, &dialog, update);
	QObject::connect(hash, &QLineEdit::textChanged, &dialog, update);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
		const auto number = id->text().toInt();
		const auto value = hash->text().toLower();
		if (!Valid(number, value)) {
			return;
		}
		if (!Save(path, number, value)) {
			status->setText(ru
				? QStringLiteral("Не удалось сохранить настройки. Проверьте права на запись в папку XGram.")
				: QStringLiteral("Could not save settings. Check the XGram folder's write permissions."));
			return;
		}
		ApplicationId = number;
		ApplicationHash = value;
		dialog.accept();
	});
	id->setFocus();
	return dialog.exec() == QDialog::Accepted;
}
