#include "ayu/ui/crypto_ticker.h"

#include "ayu/ui/xgram_feature_text.h"
#include "styles/style_chat.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "ui/painter.h"
#include "ui/widgets/popup_menu.h"

#include <QtCore/QDateTime>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtCore/QMap>
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QFontMetrics>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtSvg/QSvgRenderer>

#include <algorithm>
#include <array>
#include <cmath>

namespace XGram {
namespace {

constexpr auto kRefreshSeconds = 3 * 60;
constexpr auto kMaxAgeSeconds = 15 * 60;
constexpr auto kRequestTimeoutMs = 15 * 1000;
constexpr auto kMaxBackoff = 6;

struct Coin {
	int id;
	QString symbol;
	QString name;
	QColor accent;
};

[[nodiscard]] const auto &Coins() {
	static const auto result = std::array{
		Coin{ 1, u"BTC"_q, u"Bitcoin"_q, QColor(0xF7931A) },
		Coin{ 1027, u"ETH"_q, u"Ethereum"_q, QColor(0x7C83F7) },
		Coin{ 11419, u"TON"_q, u"Toncoin"_q, QColor(0x0098EA) },
		Coin{ 5426, u"SOL"_q, u"Solana"_q, QColor(0x149975) },
		Coin{ 1839, u"BNB"_q, u"BNB"_q, QColor(0xC58C00) },
		Coin{ 74, u"DOGE"_q, u"Dogecoin"_q, QColor(0xAD8519) },
		Coin{ 328, u"XMR"_q, u"Monero"_q, QColor(0xFF6600) },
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

struct Quote {
	double price = 0.;
	qint64 updated = 0;
	bool stale = false;

	[[nodiscard]] bool valid(qint64 now) const {
		return std::isfinite(price)
			&& price > 0.
			&& updated > now - kMaxAgeSeconds
			&& updated <= now + kRefreshSeconds;
	}
};

[[nodiscard]] QNetworkRequest QuoteRequest(const QByteArray &key) {
	auto ids = QStringList();
	for (const auto &coin : Coins()) {
		ids.push_back(QString::number(coin.id));
	}
	const auto prefix = key.isEmpty() ? u"/public-api"_q : QString();
	const auto url = u"https://pro-api.coinmarketcap.com%1/v2/simple/price"
		u"?id=%2&convert=USD&include_last_updated=true"_q.arg(
			prefix,
			ids.join(u','));
	auto request = QNetworkRequest(QUrl(url));
	request.setTransferTimeout(kRequestTimeoutMs);
	request.setRawHeader("Accept", "application/json");
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::SameOriginRedirectPolicy);
	if (!key.isEmpty()) {
		request.setRawHeader("X-CMC_PRO_API_KEY", key);
	}
	return request;
}

[[nodiscard]] QMap<QString, Quote> ParseQuotes(
		const QByteArray &bytes,
		qint64 now) {
	const auto json = QJsonDocument::fromJson(bytes).object();
	const auto error = json.value(u"status"_q).toObject().value(u"error_code"_q);
	if (error.toInt(-1) != 0 && error.toString() != u"0"_q) {
		return {};
	}
	auto result = QMap<QString, Quote>();
	const auto &coins = Coins();
	const auto data = json.value(u"data"_q).toArray();
	for (const auto &entry : data) {
		const auto item = entry.toObject();
		const auto id = item.value(u"id"_q).toInt();
		const auto coin = std::ranges::find(coins, id, &Coin::id);
		if (coin == coins.end()) {
			continue;
		}
		const auto quotes = item.value(u"quotes"_q).toArray();
		for (const auto &value : quotes) {
			const auto quote = value.toObject();
			const auto price = quote.value(u"price"_q).toDouble();
			if (quote.value(u"symbol"_q).toString() != u"USD"_q) {
				continue;
			}
			const auto time = QDateTime::fromString(
				quote.value(u"last_updated"_q).toString(),
				Qt::ISODateWithMs);
			const auto parsed = Quote{ price, time.toSecsSinceEpoch() };
			if (time.isValid() && parsed.valid(now)) {
				result.insert(coin->symbol, parsed);
			}
			break;
		}
	}
	return result;
}

[[nodiscard]] int QuoteRetrySeconds(int failures, const QByteArray &retryAfter) {
	const auto delay = std::min(5 << std::min(failures, kMaxBackoff), kRefreshSeconds);
	const auto seconds = retryAfter.toInt();
	if (seconds > 0) {
		return std::clamp(seconds, delay, 24 * 60 * 60);
	}
	const auto time = QDateTime::fromString(
		QString::fromLatin1(retryAfter),
		Qt::RFC2822Date);
	return time.isValid()
		? int(std::clamp<qint64>(
			QDateTime::currentDateTimeUtc().secsTo(time),
			delay,
			24 * 60 * 60))
		: delay;
}

class Quotes final : public QObject {
public:
	explicit Quotes(QObject *parent)
	: QObject(parent)
	, settings(cWorkingDir() + u"tdata/xgram/display.ini"_q, QSettings::IniFormat) {
		enabled = settings.value(u"crypto/enabled"_q, false).toBool();
		const auto stored = settings.value(u"crypto/symbol"_q).toString();
		symbol = (CoinIndex(stored) < 0) ? Coins().front().symbol : stored;
		const auto now = QDateTime::currentSecsSinceEpoch();
		for (const auto &coin : Coins()) {
			const auto prefix = u"crypto/cmcUSD/"_q + coin.symbol;
			const auto quote = Quote{
				settings.value(prefix + u"/price"_q).toDouble(),
				settings.value(prefix + u"/updated"_q).toLongLong(),
				true,
			};
			if (quote.valid(now)) {
				cache.insert(coin.symbol, quote);
			}
		}
		const auto last = settings.value(u"crypto/cmcFetched"_q).toLongLong();
		if (last <= now && cache.size() == Coins().size()) {
			nextFetch = last + kRefreshSeconds;
		}
		timer.setSingleShot(true);
		connect(&timer, &QTimer::timeout, this, [=] { updateSchedule(); });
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
	rpl::variable<QString> tooltip;

private:
	void updateSchedule() {
		timer.stop();
		if (!enabled.current()) {
			if (const auto previous = std::exchange(reply, nullptr)) {
				previous->abort();
			}
			text = QString();
			tooltip = QString();
			return;
		}
		const auto now = QDateTime::currentSecsSinceEpoch();
		const auto quote = cache.value(symbol.current());
		const auto expires = quote.updated + kMaxAgeSeconds;
		const auto valid = quote.valid(now);
		if (valid) {
			const auto price = quote.price;
			const auto digits = (price < 1.) ? 5 : (price < 100.) ? 2 : 0;
			const auto stale = quote.stale || (now - quote.updated >= 2 * kRefreshSeconds);
			text = u"$"_q + QLocale().toString(price, 'f', digits)
				+ (stale ? u"*"_q : QString());
			const auto time = QDateTime::fromSecsSinceEpoch(quote.updated);
			tooltip = u"CoinMarketCap · "_q + time.toString(u"HH:mm:ss"_q)
				+ (stale ? FeatureText(u" (last known price)"_q, u" (последняя известная цена)"_q) : QString());
		} else {
			const auto waiting = !reply && nextFetch > now;
			text = waiting ? u"—"_q : QString();
			tooltip = waiting
				? retryText()
				: FeatureText(u"Loading CoinMarketCap prices…"_q, u"Загрузка курсов CoinMarketCap…"_q);
		}
		if (reply) {
			return;
		}
		if (nextFetch <= now) {
			refresh();
		} else {
			const auto wake = valid ? std::min(nextFetch, expires) : nextFetch;
			timer.start(int(wake - now) * 1000);
		}
	}

	[[nodiscard]] QString retryText() const {
		const auto time = QDateTime::fromSecsSinceEpoch(nextFetch).toString(u"HH:mm:ss"_q);
		const auto reason = (httpError == 429)
			? FeatureText(u"Rate limit (429)"_q, u"Лимит запросов (429)"_q)
			: (httpError > 0)
			? u"HTTP %1"_q.arg(httpError)
			: FeatureText(u"Price unavailable"_q, u"Курс недоступен"_q);
		return u"CoinMarketCap · "_q + reason
			+ FeatureText(u" · Retry at "_q, u" · Повтор в "_q) + time;
	}

	void refresh() {
		const auto key = qgetenv("XGRAM_CMC_API_KEY").trimmed();
		const auto pending = manager.get(QuoteRequest(key));
		reply = pending;
		if (pending->isFinished()) {
			finish(pending);
			return;
		}
		connect(pending, &QNetworkReply::finished, this, [=] {
			finish(pending);
		});
		QTimer::singleShot(kRequestTimeoutMs, pending, [=] {
			if (!pending->isFinished()) {
				pending->abort();
			}
		});
	}

	void finish(QNetworkReply *pending) {
		pending->deleteLater();
		if (reply != pending) {
			return;
		}
		reply = nullptr;
		const auto now = QDateTime::currentSecsSinceEpoch();
		const auto fresh = (pending->error() == QNetworkReply::NoError)
			? ParseQuotes(pending->readAll(), now)
			: QMap<QString, Quote>();
		for (auto &quote : cache) {
			quote.stale = true;
		}
		for (auto i = fresh.cbegin(); i != fresh.cend(); ++i) {
			if (i->updated >= cache.value(i.key()).updated) {
				cache.insert(i.key(), i.value());
				const auto prefix = u"crypto/cmcUSD/"_q + i.key();
				settings.setValue(prefix + u"/price"_q, i->price);
				settings.setValue(prefix + u"/updated"_q, i->updated);
			}
		}
		const auto status = pending->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		httpError = (status >= 400) ? status : 0;
		if (fresh.isEmpty()) {
			nextFetch = now + QuoteRetrySeconds(failures, pending->rawHeader("Retry-After"));
			failures = std::min(failures + 1, kMaxBackoff);
		} else {
			failures = 0;
			nextFetch = now + kRefreshSeconds;
			settings.setValue(u"crypto/cmcFetched"_q, now);
		}
		updateSchedule();
	}

	QMap<QString, Quote> cache;
	qint64 nextFetch = 0;
	int failures = 0;
	int httpError = 0;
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
	QuoteState().tooltip.value() | rpl::on_next([=](const QString &text) {
		setToolTip(text);
	}, lifetime());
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
	p.setPen(accent);
	p.setFont(st::normalFont->f);
	const auto size = TickerIconSize(height());
	const auto textRect = pill.adjusted(size + TickerInset(10), 0.,
		-TickerInset(6), 0.);
	const auto metrics = p.fontMetrics();
	const auto priceWidth = metrics.horizontalAdvance(_price);
	if (priceWidth > textRect.width() && priceWidth > 0) {
		const auto room = pill.width() - 2 * TickerInset(4);
		if (room > 0.) {
			const auto scale = std::min(1., room / priceWidth);
			p.translate(pill.center());
			p.scale(scale, scale);
			p.drawText(QRectF(-priceWidth / 2., -height() / 2., priceWidth, height()),
				Qt::AlignCenter, _price);
		}
		return;
	}
	if (size > 0) {
		auto svg = QSvgRenderer(CoinIcon(symbol));
		svg.render(&p, QRectF(pill.left() + TickerInset(6),
			pill.center().y() - size / 2., size, size));
	}
	const auto display = (metrics.horizontalAdvance(_quote) <= textRect.width())
		? _quote
		: _price;
	p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, display);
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
