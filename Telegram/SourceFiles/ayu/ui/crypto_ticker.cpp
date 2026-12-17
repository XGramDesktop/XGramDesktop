#include "ayu/ui/crypto_ticker.h"

#include "ayu/ui/xgram_feature_text.h"
#include "styles/style_chat.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "ui/painter.h"
#include "ui/widgets/popup_menu.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QFontMetrics>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtSvg/QSvgRenderer>

#include <array>
#include <cmath>

namespace XGram {
namespace {

struct Coin {
	QString symbol;
	QString name;
	QColor accent;
};

[[nodiscard]] const auto &Coins() {
	static const auto result = std::array{
		Coin{ u"BTC"_q, u"Bitcoin"_q, QColor(0xF7931A) },
		Coin{ u"ETH"_q, u"Ethereum"_q, QColor(0x7C83F7) },
		Coin{ u"TON"_q, u"Toncoin"_q, QColor(0x0098EA) },
		Coin{ u"SOL"_q, u"Solana"_q, QColor(0x149975) },
		Coin{ u"BNB"_q, u"BNB"_q, QColor(0xC58C00) },
		Coin{ u"DOGE"_q, u"Dogecoin"_q, QColor(0xAD8519) },
	};
	return result;
}

[[nodiscard]] int CoinIndex(const QString &symbol) {
	const auto &coins = Coins();
	const auto i = std::ranges::find(coins, symbol, &Coin::symbol);
	return (i == coins.end()) ? -1 : int(i - coins.begin());
}

[[nodiscard]] QString CoinIcon(const QString &symbol) {
	return (symbol == u"TON"_q)
		? u":/gui/icons/ayu/donates/ton.svg"_q
		: (u":/gui/xgram/coins/"_q + symbol.toLower() + u".svg"_q);
}

class Quotes final : public QObject {
public:
	explicit Quotes(QObject *parent)
	: QObject(parent)
	, settings(cWorkingDir() + u"tdata/xgram/display.ini"_q, QSettings::IniFormat) {
		enabled = settings.value(u"crypto/enabled"_q, false).toBool();
		const auto stored = settings.value(u"crypto/symbol"_q).toString();
		symbol = (CoinIndex(stored) < 0) ? Coins().front().symbol : stored;
		timer.setInterval(60000);
		connect(&timer, &QTimer::timeout, this, [=] { refresh(); });
		updateSchedule();
	}

	void setEnabled(bool value) {
		if (enabled.current() == value) {
			return;
		}
		settings.setValue(u"crypto/enabled"_q, value);
		enabled = value;
		updateSchedule();
	}

	void setSymbol(QString value) {
		if (CoinIndex(value) < 0 || symbol.current() == value) {
			return;
		}
		settings.setValue(u"crypto/symbol"_q, value);
		text = QString();
		symbol = std::move(value);
		updateSchedule();
	}

	rpl::variable<bool> enabled;
	rpl::variable<QString> symbol;
	rpl::variable<QString> text;

private:
	void updateSchedule() {
		if (const auto previous = std::exchange(reply, nullptr)) {
			previous->abort();
		}
		if (enabled.current()) {
			timer.start();
			refresh();
		} else {
			timer.stop();
			text = QString();
		}
	}

	void refresh() {
		if (reply) {
			return;
		}
		const auto currency = symbol.current();
		const auto url = QUrl(u"https://api.coinbase.com/v2/prices/%1-USD/spot"_q.arg(currency));
		auto request = QNetworkRequest(url);
		request.setTransferTimeout(10000);
		request.setAttribute(
			QNetworkRequest::RedirectPolicyAttribute,
			QNetworkRequest::SameOriginRedirectPolicy);
		const auto pending = manager.get(request);
		reply = pending;
		connect(pending, &QNetworkReply::finished, this, [=] {
			pending->deleteLater();
			if (reply != pending) {
				return;
			}
			reply = nullptr;
			const auto json = QJsonDocument::fromJson(pending->readAll()).object();
			const auto data = json.value(u"data"_q).toObject();
			auto ok = false;
			const auto price = data.value(u"amount"_q).toString().toDouble(&ok);
			text = (pending->error() == QNetworkReply::NoError
					&& data.value(u"currency"_q).toString() == u"USD"_q
					&& data.value(u"base"_q).toString() == currency
					&& ok && std::isfinite(price) && price > 0.)
				? (u"$"_q + QLocale().toString(price, 'f', (price < 1.) ? 5 : ((price < 100.) ? 2 : 0)))
				: u"—"_q;
		});
	}

	QSettings settings;
	QNetworkAccessManager manager;
	QTimer timer;
	QNetworkReply *reply = nullptr;
};

[[nodiscard]] Quotes &QuoteState() {
	static const auto result = new Quotes(qApp);
	return *result;
}

} // namespace

QStringList CryptoSymbols() {
	auto result = QStringList();
	for (const auto &coin : Coins()) {
		result.push_back(coin.symbol);
	}
	return result;
}

QString CryptoName(const QString &symbol) {
	const auto index = CoinIndex(symbol);
	return (index < 0) ? QString() : (Coins()[index].name + u" ("_q + symbol + u")"_q);
}

bool CryptoTickerEnabled() {
	return QuoteState().enabled.current();
}

rpl::producer<bool> CryptoTickerEnabledValue() {
	return QuoteState().enabled.value();
}

QString CryptoTickerSymbol() {
	return QuoteState().symbol.current();
}

rpl::producer<QString> CryptoTickerSymbolValue() {
	return QuoteState().symbol.value();
}

void SetCryptoTickerEnabled(bool enabled) {
	QuoteState().setEnabled(enabled);
}

void SetCryptoTickerSymbol(QString symbol) {
	QuoteState().setSymbol(std::move(symbol));
}

CryptoTicker::CryptoTicker(QWidget *parent)
: Ui::RippleButton(parent, st::defaultRippleAnimation) {
	setCursor(style::cur_pointer);
	setClickedCallback([=] { showMenu(mapToGlobal(QPoint(0, height()))); });
	rpl::combine(QuoteState().symbol.value(), QuoteState().text.value())
	| rpl::on_next([=](const QString &symbol, const QString &price) {
		const auto previous = _quote;
		_price = price.isEmpty() ? u"…"_q : price;
		_quote = symbol + u" · "_q + _price;
		setAccessibleName(_quote);
		update();
		const auto metrics = QFontMetrics(st::normalFont->f);
		if (metrics.horizontalAdvance(previous) != metrics.horizontalAdvance(_quote)) {
			_preferredWidthChanges.fire({});
		}
	}, lifetime());
}

CryptoTicker::~CryptoTicker() = default;

namespace {

[[nodiscard]] int TickerInset(int value) {
	return style::ConvertScale(value);
}

[[nodiscard]] int TickerIconSize(int height) {
	return std::clamp(height - 2 * TickerInset(4) - TickerInset(3),
		0, TickerInset(16));
}

} // namespace

int CryptoTicker::preferredWidth(int height) const {
	return QFontMetrics(st::normalFont->f).horizontalAdvance(_quote)
		+ TickerIconSize(height)
		+ 2 * TickerInset(2) + TickerInset(10) + TickerInset(6);
}

int CryptoTicker::fittedWidth(int height, int maximum) const {
	const auto preferred = preferredWidth(height);
	if (preferred <= maximum) {
		return preferred;
	}
	const auto metrics = QFontMetrics(st::normalFont->f);
	return std::min(maximum, preferred - metrics.horizontalAdvance(_quote)
		+ metrics.horizontalAdvance(_price));
}

rpl::producer<> CryptoTicker::preferredWidthChanges() const {
	return _preferredWidthChanges.events();
}

void CryptoTicker::paintEvent(QPaintEvent *) {
	const auto symbol = CryptoTickerSymbol();
	const auto accent = Coins()[CoinIndex(symbol)].accent;
	auto p = QPainter(this);
	p.setRenderHint(QPainter::Antialiasing);
	auto fill = accent;
	fill.setAlpha(42);
	auto line = accent;
	line.setAlpha(145);
	const auto xInset = TickerInset(2);
	const auto yInset = TickerInset(4);
	const auto pill = QRectF(rect()).adjusted(xInset, yInset, -xInset, -yInset);
	p.setPen(line);
	p.setBrush(fill);
	p.drawRoundedRect(pill, pill.height() / 2., pill.height() / 2.);
	const auto size = TickerIconSize(height());
	if (size > 0) {
		auto svg = QSvgRenderer(CoinIcon(symbol));
		svg.render(&p, QRectF(pill.left() + TickerInset(6),
			pill.center().y() - size / 2., size, size));
	}
	const auto textRect = pill.adjusted(size + TickerInset(10), 0.,
		-TickerInset(6), 0.);
	p.setPen(accent);
	p.setFont(st::normalFont->f);
	const auto available = qMax(0, int(textRect.width()));
	const auto display = p.fontMetrics().horizontalAdvance(_quote) <= available ? _quote : _price;
	p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
		p.fontMetrics().elidedText(display, Qt::ElideRight, available));
}

void CryptoTicker::contextMenuEvent(QContextMenuEvent *event) {
	showMenu(event->globalPos());
}

void CryptoTicker::showMenu(QPoint position) {
	_menu = base::make_unique_q<Ui::PopupMenu>(this, st::popupMenuExpandedSeparator);
	auto coins = std::make_unique<Ui::PopupMenu>(_menu.get());
	for (const auto &symbol : CryptoSymbols()) {
		coins->addAction(symbol, [=] { SetCryptoTickerSymbol(symbol); });
	}
	_menu->addAction(FeatureText(u"Change"_q, u"Сменить"_q), std::move(coins));
	_menu->addAction(
		FeatureText(u"Hide quote"_q, u"Скрыть курс"_q),
		[] { SetCryptoTickerEnabled(false); },
		&st::menuIconDelete);
	_menu->popup(position);
}

} // namespace XGram
