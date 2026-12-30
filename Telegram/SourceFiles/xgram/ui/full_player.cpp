#include "xgram/ui/full_player.h"
#include "xgram/ui/loading_skeleton.h"
#include "xgram/ui/menu_check.h"
#include "xgram/ui/player_library.h"
#include "xgram/ui/player_queue.h"

#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_file_origin.h"
#include "ayu/ayu_settings.h"
#include "data/data_media_types.h"
#include <QtGui/QMouseEvent>
#include <QtGui/QPainterPath>
#include <QtGui/QWheelEvent>
#include <QtNetwork/QNetworkRequest>
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "data/data_saved_music.h"
#include "history/history_item.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_instance.h"
#include "ui/effects/animations.h"
#include "ui/image/image.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/style/style_core.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_session.h"
#include "data/data_peer.h"
#include "history/history.h"
#include "media/media_common.h"
#include "ui/layers/box_content.h"
#include "base/call_delayed.h"
#include "styles/style_media_player.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include <QtCore/QPointer>
#include "ui/widgets/buttons.h"
#include "ui/widgets/menu/menu_action.h"
#include "ui/widgets/popup_menu.h"
#include "styles/style_widgets.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QUrlQuery>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>

namespace XGram::FullPlayer {
namespace {

using Type = AudioMsgId::Type;
using PlayerLibrary::Tab;

[[nodiscard]] int S(int value) {
	return style::ConvertScale(value);
}

struct Line {
	crl::time time = 0;
	QString text;
	int top = 0;
	int height = 0;
};

enum class Lyrics {
	Loading,
	Synced,
	Plain,
	None,
};

enum class Button {
	None,
	Previous,
	Play,
	Next,
	Slider,
	Line,
	Shuffle,
	Repeat,
	Like,
	Artist,
	Mute,
	Volume,
	Speed,
	Sleep,
	More,
	Side,
	CopyLyrics,
};

[[nodiscard]] std::vector<Line> ParseSynced(const QString &text) {
	static const auto re = QRegularExpression(
		u"^\\[(\\d+):(\\d+(?:\\.\\d+)?)\\]\\s*(.*)$"_q);
	auto result = std::vector<Line>();
	for (const auto &line : text.split('\n')) {
		const auto match = re.match(line.trimmed());
		if (!match.hasMatch()) {
			continue;
		}
		result.push_back({
			.time = match.captured(1).toInt() * crl::time(60000)
				+ crl::time(match.captured(2).toDouble() * 1000),
			.text = match.captured(3).trimmed(),
		});
	}
	return result;
}

[[nodiscard]] QString CleanTitle(QString text) {
	static const auto brackets = QRegularExpression(
		u"\\s*[\\(\\[\\{][^\\)\\]\\}]*[\\)\\]\\}]"_q);
	static const auto feat = QRegularExpression(
		u"\\s+(feat\\.?|ft\\.?|featuring)\\s+.*$"_q,
		QRegularExpression::CaseInsensitiveOption);
	static const auto extra = QRegularExpression(
		u"\\s*-\\s*(official|lyrics?|audio|video|remaster).*$"_q,
		QRegularExpression::CaseInsensitiveOption);
	text.replace(brackets, QString());
	text.replace(feat, QString());
	text.replace(extra, QString());
	text.replace('_', ' ');
	return text.simplified();
}

[[nodiscard]] QString FirstArtist(const QString &artist) {
	static const auto split = QRegularExpression(
		u"\\s*(,|&|\\bx\\b|\\band\\b|;)\\s*"_q,
		QRegularExpression::CaseInsensitiveOption);
	const auto parts = artist.split(split, Qt::SkipEmptyParts);
	return parts.isEmpty() ? artist : parts.front().trimmed();
}

class View final : public Ui::RpWidget {
public:
	View(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		QSize size,
		Fn<void()> close,
		Fn<void()> resized);
	~View();

	[[nodiscard]] int desiredWidth() const;

protected:
	int resizeGetHeight(int newWidth) override;
	void paintEvent(QPaintEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void leaveEventHook(QEvent *e) override;

private:
	void loadTrack();
	void cancelLyrics();
	bool _lyricsRequested = false;
	base::unique_qptr<Ui::PopupMenu> _menu;
	void checkCover();
	void applyCover(QImage image);
	void requestLyrics();
	void tryLyrics(
		int requestId,
		std::vector<std::pair<QUrl, bool>> urls,
		int index,
		int attempt = 0);
	void tryNetEase(int requestId);
	void loadNetEaseLyric(int requestId, qint64 id);
	bool applyLyrics(const QJsonObject &object);
	void layoutLines();
	void updateCurrentLine();
	void seekTo(float64 progress);
	void paintControls(QPainter &p);
	void paintSlider(
		QPainter &p,
		QRect rect,
		float64 value,
		bool over);
	void setTab(Tab tab);
	void setCollapsed(bool collapsed);
	void updateSide();
	void setVolume(float64 value);
	void showSpeedMenu();
	void showSleepMenu();
	void showMoreMenu();
	void popup(QPoint center);
	void copyLyrics();
	[[nodiscard]] bool narrow() const;
	[[nodiscard]] int sideWidth() const;
	[[nodiscard]] int titleTop() const;
	[[nodiscard]] QRect volumeRect() const;
	[[nodiscard]] QRect artistRect() const;
	[[nodiscard]] PlayerQueue::Track track() const;
	void paintLyrics(QPainter &p);
	[[nodiscard]] Button buttonAt(QPoint point, int *line = nullptr) const;
	[[nodiscard]] crl::time position() const;
	[[nodiscard]] crl::time length() const;
	[[nodiscard]] QRect coverRect() const;
	[[nodiscard]] QRect sliderRect() const;
	void updateProgress();
	[[nodiscard]] QPoint buttonCenter(Button button) const;
	[[nodiscard]] QRect lyricsRect() const;
	[[nodiscard]] QRect lyricsCardRect() const;

	const not_null<Window::SessionController*> _controller;
	const int _fullWidth = 0;
	const int _height = 0;
	const Fn<void()> _close;
	const Fn<void()> _resized;
	bool _collapsed = false;
	Tab _tab = Tab::Queue;
	PlayerLibrary::Tabs *_tabs = nullptr;
	PlayerLibrary::Panel *_panel = nullptr;
	Ui::IconButton *_closeButton = nullptr;
	bool _volumeDrag = false;
	bool _playing = false;
	Ui::Animations::Simple _playShape;
	const style::font _titleFont;
	const style::font _subtitleFont;
	const style::font _timeFont;
	const style::font _lineFont;
	const style::font _currentFont;

	DocumentData *_document = nullptr;
	FullMsgId _context;
	std::shared_ptr<Data::DocumentMedia> _media;
	QString _title;
	QString _performer;
	QImage _cover;
	QImage _coverRounded;
	qint64 _coverRoundedKey = 0;
	int _coverRoundedRadius = 0;

	Media::Player::TrackState _state;
	bool _seeking = false;
	float64 _seekValue = 0.;
	Button _over = Button::None;

	QNetworkAccessManager *_network = nullptr;
	std::vector<QPointer<QNetworkReply>> _replies;
	int _requestId = 0;
	Lyrics _lyrics = Lyrics::None;
	LoadingSkeleton *_pendingLyrics = nullptr;
	std::vector<Line> _lines;
	int _linesWidth = 0;
	int _linesHeight = 0;
	int _current = -1;
	float64 _scroll = 0.;
	float64 _scrollFrom = 0.;
	float64 _scrollTo = 0.;
	Ui::Animations::Simple _scrollAnimation;
	crl::time _shownSecond = -1;
	int _shownPixel = -1;

};

[[nodiscard]] Tab &LastTab() {
	static auto result = Tab::Queue;
	return result;
}

View::View(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	QSize size,
	Fn<void()> close,
	Fn<void()> resized)
: RpWidget(parent)
, _controller(controller)
, _fullWidth(size.width())
, _height(size.height())
, _close(std::move(close))
, _resized(std::move(resized))
, _collapsed(AyuSettings::getInstance().playerCollapsed())
, _titleFont(S(19), style::FontFlag::Bold, 0)
, _subtitleFont(S(14), style::FontFlags(), 0)
, _timeFont(S(12), style::FontFlags(), 0)
, _lineFont(S(18), style::FontFlags(), 0)
, _currentFont(S(21), style::FontFlag::Bold, 0)
, _network(new QNetworkAccessManager(this)) {
	setMouseTracking(true);
	_pendingLyrics = new LoadingSkeleton(this, LoadingSkeleton::Shape::Lyrics);
	_pendingLyrics->hide();
	sizeValue() | rpl::on_next([=] {
		_pendingLyrics->setGeometry(lyricsRect());
	}, lifetime());

	const auto instance = Media::Player::instance();
	instance->updatedNotifier(
	) | rpl::filter([](const Media::Player::TrackState &state) {
		return state.id.type() == Type::Song;
	}) | rpl::on_next([=](const Media::Player::TrackState &state) {
		const auto guard = QPointer<View>(this);
		const auto changed = (_state.state != state.state)
			|| (_state.id != state.id)
			|| (_state.length != state.length);
		_state = state;
		if (state.id.audio() != _document) {
			loadTrack();
		}
		if (!guard) {
			return;
		}
		updateCurrentLine();
		if (changed) {
			update();
		} else {
			updateProgress();
		}
	}, lifetime());

	instance->trackChanged(
	) | rpl::filter(
		rpl::mappers::_1 == Type::Song
	) | rpl::on_next([=] {
		loadTrack();
	}, lifetime());

	controller->session().downloaderTaskFinished(
	) | rpl::on_next([=] {
		checkCover();
	}, lifetime());

	_tab = LastTab();
	_tabs = Ui::CreateChild<PlayerLibrary::Tabs>(this, _tab, [=](Tab tab) {
		setTab(tab);
	});
	_panel = Ui::CreateChild<PlayerLibrary::Panel>(this, controller, _close, [=] {
		setTab(Tab::Music);
	});
	_closeButton = Ui::CreateChild<Ui::IconButton>(this, st::boxTitleClose);
	_closeButton->setAccessibleName(tr::lng_close(tr::now));
	_closeButton->setClickedCallback(_close);
	_closeButton->show();
	updateSide();
	sizeValue() | rpl::on_next([=](QSize size) {
		if (size.width() <= 0) {
			return;
		}
		if (_collapsed) {
			_closeButton->moveToLeft(
				size.width() - _closeButton->width() - S(2),
				narrow() ? S(8) : S(2),
				size.width());
			return;
		}
		const auto left = (narrow() ? 0 : sideWidth()) + S(20);
		const auto top = narrow() ? sideWidth() : 0;
		const auto width = size.width() - left - S(12);
		_closeButton->moveToLeft(
			size.width() - _closeButton->width() - S(8),
			top + S(16) + (S(44) - _closeButton->height()) / 2,
			size.width());
		_tabs->setGeometry(
			left,
			top + S(16),
			_closeButton->x() - left - S(6),
			S(44));
		const auto panelTop = top + S(16) + S(44) + S(12);
		_panel->setGeometry(left, panelTop, width, size.height() - panelTop);
	}, lifetime());

	AyuSettings::getInstance().playerLyricsChanges() | rpl::on_next([=] {
		requestLyrics();
		update();
	}, lifetime());
	AyuSettings::getInstance().audioQueueChanges() | rpl::on_next([=](bool enabled) {
		if (!enabled) {
			_close();
		}
	}, lifetime());
	PlayerQueue::Prepare();
	PlayerQueue::Changes() | rpl::on_next([=] {
		if (!PlayerQueue::Active()) {
			crl::on_main(this, [] { PlayerQueue::Prepare(); });
		}
		update();
	}, lifetime());
	controller->session().data().savedMusic().changed(
	) | rpl::on_next([=](PeerId) {
		update();
	}, lifetime());

	_state = instance->getState(Type::Song);
	loadTrack();
	_panel->setTab(_tab);
}

void View::setTab(Tab tab) {
	_tab = LastTab() = tab;
	_tabs->setTab(tab);
	_panel->setTab(tab);
	if (!_collapsed && tab == Tab::Lyrics && !_lyricsRequested) {
		requestLyrics();
	}
	if (!_collapsed
		&& tab == Tab::Lyrics
		&& _lyrics == Lyrics::Loading) {
		_pendingLyrics->setGeometry(lyricsRect());
		_pendingLyrics->begin();
	} else {
		_pendingLyrics->hide();
	}
	update();
}

int View::desiredWidth() const {
	return (_collapsed && !narrow()) ? sideWidth() : _fullWidth;
}

void View::updateSide() {
	_tabs->setVisible(!_collapsed);
	_panel->setVisible(!_collapsed);
}

void View::setCollapsed(bool collapsed) {
	if (_collapsed == collapsed) {
		return;
	}
	_collapsed = collapsed;
	AyuSettings::getInstance().setPlayerCollapsed(collapsed);
	_linesWidth = 0;
	updateSide();
	_resized();
	setTab(_tab);
}

PlayerQueue::Track View::track() const {
	return { _document, _context };
}

View::~View() {
	cancelLyrics();
}

void View::cancelLyrics() {
	++_requestId;
	_scrollAnimation.stop();
	for (const auto &reply : _replies) {
		if (reply) {
			QObject::disconnect(reply, nullptr, this, nullptr);
			reply->abort();
			reply->deleteLater();
		}
	}
	_replies.clear();
}

int View::resizeGetHeight(int newWidth) {
	_linesWidth = 0;
	return (_collapsed && narrow()) ? sideWidth() : _height;
}

crl::time View::length() const {
	if (_state.length > 0 && _state.frequency > 0) {
		return _state.length * 1000 / _state.frequency;
	}
	return _document ? _document->duration() : 0;
}

crl::time View::position() const {
	if (_seeking) {
		return crl::time(_seekValue * length());
	}
	return (_state.frequency > 0)
		? (_state.position * 1000 / _state.frequency)
		: 0;
}

void View::loadTrack() {
	const auto current = Media::Player::instance()->current(Type::Song);
	const auto document = current.audio();
	if (document && &document->session() != &_controller->session()) {
		crl::on_main(this, [=] { _close(); });
		return;
	}
	if (document == _document && current.contextId() == _context) {
		return;
	}
	_document = document;
	_context = current.contextId();
	_cover = QImage();
	_media = nullptr;
	_title = QString();
	_performer = QString();
	if (const auto song = document ? document->song() : nullptr) {
		_title = song->title;
		_performer = song->performer;
	}
	if (document && _title.isEmpty()) {
		_title = document->filename();
		const auto dot = _title.lastIndexOf('.');
		if (dot > 0) {
			_title = _title.mid(0, dot);
		}
	}
	if (_performer.isEmpty()) {
		const auto split = _title.indexOf(u" - "_q);
		if (split > 0) {
			_performer = _title.mid(0, split).trimmed();
			_title = _title.mid(split + 3).trimmed();
		}
	}
	if (document) {
		_media = document->createMediaView();
		_media->thumbnailWanted(Data::FileOriginMessage(_context));
	}
	applyCover(QImage());
	checkCover();
	requestLyrics();
	update();
}

void View::checkCover() {
	if (!_media || !_cover.isNull()) {
		return;
	}
	if (const auto image = _media->thumbnail()) {
		applyCover(image->original());
	}
}

void View::applyCover(QImage image) {
	_cover = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	update();
}

void View::requestLyrics() {
	cancelLyrics();
	const auto requestId = _requestId;
	_lyricsRequested = !_collapsed && (_tab == Tab::Lyrics);
	_pendingLyrics->hide();
	_lines.clear();
	_linesWidth = 0;
	_current = -1;
	_scroll = _scrollFrom = _scrollTo = 0.;
	if (!_lyricsRequested || !_document || _title.isEmpty()
		|| !PlayerQueue::CanExport(track())
		|| !AyuSettings::getInstance().playerLyrics()) {
		_lyrics = Lyrics::None;
		return;
	}
	_lyrics = Lyrics::Loading;
	if (_tab == Tab::Lyrics) {
		_pendingLyrics->setGeometry(lyricsRect());
		_pendingLyrics->begin();
	}
	const auto title = CleanTitle(_title);
	const auto artist = CleanTitle(_performer);
	const auto firstArtist = FirstArtist(artist);
	const auto duration = int(length() / 1000);
	auto urls = std::vector<std::pair<QUrl, bool>>();
	const auto add = [&](
			const QString &path,
			std::vector<std::pair<QString, QString>> items,
			bool single) {
		auto query = QUrlQuery();
		for (const auto &[key, value] : items) {
			if (!value.isEmpty()) {
				query.addQueryItem(key, value);
			}
		}
		auto url = QUrl(u"https://lrclib.net/api/"_q + path);
		url.setQuery(query);
		urls.emplace_back(url, single);
	};
	if (!artist.isEmpty()) {
		add(u"get"_q, {
			{ u"track_name"_q, title },
			{ u"artist_name"_q, artist },
			{ u"duration"_q, duration ? QString::number(duration) : QString() },
		}, true);
		add(u"search"_q, {
			{ u"track_name"_q, title },
			{ u"artist_name"_q, firstArtist },
		}, false);
		add(u"search"_q, { { u"q"_q, firstArtist + ' ' + title } }, false);
	}
	add(u"search"_q, { { u"track_name"_q, title } }, false);
	add(u"search"_q, { { u"q"_q, _title } }, false);
	tryLyrics(requestId, std::move(urls), 0);
}

void View::tryLyrics(
		int requestId,
		std::vector<std::pair<QUrl, bool>> urls,
		int index,
		int attempt) {
	if (index >= int(urls.size())) {
		tryNetEase(requestId);
		return;
	}
	auto request = QNetworkRequest(urls[index].first);
	request.setHeader(QNetworkRequest::UserAgentHeader, u"XGramDesktop/7.5.4"_q);
	const auto single = urls[index].second;
	request.setTransferTimeout(8000);
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
	const auto reply = _network->get(request);
	_replies.push_back(reply);
	connect(reply, &QNetworkReply::finished, this, [=] {
		reply->deleteLater();
		if (requestId != _requestId) {
			return;
		}
		const auto status = reply->attribute(
			QNetworkRequest::HttpStatusCodeAttribute).toInt();
		const auto failed = (status == 503 || status == 429 || status == 0)
			&& reply->error() != QNetworkReply::NoError;
		if (failed && attempt < 1) {
			base::call_delayed(1500 * (attempt + 1), this, [=] {
				if (requestId == _requestId) {
					tryLyrics(requestId, urls, index, attempt + 1);
				}
			});
			return;
		}
		const auto document = QJsonDocument::fromJson(reply->readAll());
		if (single) {
			if (applyLyrics(document.object())) {
				return;
			}
		} else {
			const auto duration = length() / 1000;
			auto best = QJsonObject();
			auto bestScore = -1;
			for (const auto &entry : document.array()) {
				const auto object = entry.toObject();
				const auto synced = !object.value(
					u"syncedLyrics"_q).toString().isEmpty();
				const auto plain = !object.value(
					u"plainLyrics"_q).toString().isEmpty();
				if (!synced && !plain) {
					continue;
				}
				const auto diff = duration
					? std::abs(object.value(u"duration"_q).toDouble()
						- duration)
					: 0.;
				if (duration && diff > 15.) {
					continue;
				}
				const auto score = (synced ? 100 : 0)
					+ (diff <= 3. ? 50 : diff <= 8. ? 20 : 0);
				if (score > bestScore) {
					bestScore = score;
					best = object;
				}
			}
			if (bestScore >= 0 && applyLyrics(best)) {
				return;
			}
		}
		tryLyrics(requestId, urls, index + 1);
	});
}

void View::tryNetEase(int requestId) {
	auto query = QUrlQuery();
	query.addQueryItem(
		u"s"_q,
		(CleanTitle(_performer) + ' ' + CleanTitle(_title)).trimmed());
	query.addQueryItem(u"type"_q, u"1"_q);
	query.addQueryItem(u"limit"_q, u"8"_q);
	auto url = QUrl(u"https://music.163.com/api/search/get"_q);
	url.setQuery(query);
	auto request = QNetworkRequest(url);
	request.setHeader(QNetworkRequest::UserAgentHeader, u"XGramDesktop/7.5.4"_q);
	request.setTransferTimeout(8000);
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
	const auto reply = _network->get(request);
	_replies.push_back(reply);
	connect(reply, &QNetworkReply::finished, this, [=] {
		reply->deleteLater();
		if (requestId != _requestId) {
			return;
		}
		const auto songs = QJsonDocument::fromJson(reply->readAll()).object(
		).value(u"result"_q).toObject().value(u"songs"_q).toArray();
		const auto duration = length();
		auto best = qint64(0);
		auto bestDiff = crl::time(-1);
		for (const auto &entry : songs) {
			const auto song = entry.toObject();
			const auto diff = duration
				? std::abs(crl::time(song.value(u"duration"_q).toDouble())
					- duration)
				: crl::time(0);
			if (duration && diff > 15000) {
				continue;
			}
			if (bestDiff < 0 || diff < bestDiff) {
				bestDiff = diff;
				best = qint64(song.value(u"id"_q).toDouble());
			}
		}
		if (best) {
			loadNetEaseLyric(requestId, best);
		} else {
			_lyrics = Lyrics::None;
			_pendingLyrics->hide();
			update();
		}
	});
}

void View::loadNetEaseLyric(int requestId, qint64 id) {
	auto url = QUrl(u"https://music.163.com/api/song/lyric"_q);
	auto query = QUrlQuery();
	query.addQueryItem(u"id"_q, QString::number(id));
	query.addQueryItem(u"lv"_q, u"1"_q);
	url.setQuery(query);
	auto request = QNetworkRequest(url);
	request.setHeader(QNetworkRequest::UserAgentHeader, u"XGramDesktop/7.5.4"_q);
	request.setTransferTimeout(8000);
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
	const auto reply = _network->get(request);
	_replies.push_back(reply);
	connect(reply, &QNetworkReply::finished, this, [=] {
		reply->deleteLater();
		if (requestId != _requestId) {
			return;
		}
		const auto lyric = QJsonDocument::fromJson(reply->readAll()).object(
		).value(u"lrc"_q).toObject().value(u"lyric"_q).toString();
		auto object = QJsonObject();
		object.insert(u"syncedLyrics"_q, lyric);
		if (lyric.isEmpty() || !applyLyrics(object)) {
			_lyrics = Lyrics::None;
			_pendingLyrics->hide();
			update();
		}
	});
}

bool View::applyLyrics(const QJsonObject &object) {
	const auto synced = object.value(u"syncedLyrics"_q).toString();
	const auto plain = object.value(u"plainLyrics"_q).toString();
	if (!synced.isEmpty()) {
		_lines = ParseSynced(synced);
		if (!_lines.empty()) {
			_lyrics = Lyrics::Synced;
		}
	}
	if (_lines.empty() && !plain.isEmpty()) {
		for (const auto &text : plain.split('\n')) {
			_lines.push_back({ .time = -1, .text = text.trimmed() });
		}
		_lyrics = Lyrics::Plain;
	}
	if (_lines.empty()) {
		return false;
	}
	_linesWidth = 0;
	_current = -1;
	_pendingLyrics->finish();
	updateCurrentLine();
	update();
	return true;
}

bool View::narrow() const {
	return _fullWidth < S(760);
}

int View::sideWidth() const {
	return S(narrow() ? 252 : 344);
}

int View::titleTop() const {
	return (narrow() ? sideWidth() : _height) - S(244);
}

QRect View::coverRect() const {
	const auto side = narrow() ? width() : sideWidth();
	const auto pad = S(28);
	if (narrow()) {
		return QRect(pad, S(8), side - 2 * pad, 0);
	}
	const auto size = std::min(side - 2 * pad, titleTop() - pad - S(16));
	return QRect(
		(side - size) / 2,
		pad + (titleTop() - pad - S(16) - size) / 2,
		size,
		size);
}

QRect View::artistRect() const {
	const auto text = _subtitleFont->width(_performer);
	const auto side = narrow() ? width() : sideWidth();
	return QRect(
		S(28),
		titleTop() + _titleFont->height + S(1),
		std::clamp(text, S(20), side - S(56) - S(52)),
		_subtitleFont->height);
}

QRect View::sliderRect() const {
	const auto side = narrow() ? width() : sideWidth();
	return QRect(S(28), titleTop() + S(84), side - S(56), S(8));
}

QRect View::volumeRect() const {
	const auto center = buttonCenter(Button::Mute);
	return QRect(center.x() + S(24), center.y() - S(4), S(82), S(8));
}

QPoint View::buttonCenter(Button button) const {
	const auto side = narrow() ? width() : sideWidth();
	const auto x = side / 2;
	const auto y = titleTop() + S(150);
	const auto row = titleTop() + S(212);
	const auto right = side - S(28);
	switch (button) {
	case Button::Previous: return QPoint(x - S(80), y);
	case Button::Next: return QPoint(x + S(80), y);
	case Button::Shuffle: return QPoint(x - S(132), y);
	case Button::Repeat: return QPoint(x + S(132), y);
	case Button::Like:
		return QPoint(
			right - S((_collapsed && narrow()) ? 58 : 18),
			titleTop() + S(24));
	case Button::Mute: return QPoint(S(38), row);
	case Button::Side: return QPoint(right - S(122), row);
	case Button::Speed: return QPoint(right - S(82), row);
	case Button::Sleep: return QPoint(right - S(44), row);
	case Button::More: return QPoint(right - S(8), row);
	case Button::CopyLyrics:
		return lyricsCardRect().topRight() + QPoint(-S(26), S(26));
	default: return QPoint(x, y);
	}
}

QRect View::lyricsCardRect() const {
	const auto left = (narrow() ? 0 : sideWidth()) + S(20);
	const auto top = (narrow() ? sideWidth() : 0) + S(72);
	return QRect(left, top, width() - left - S(20), _height - top - S(20));
}

QRect View::lyricsRect() const {
	return lyricsCardRect().marginsRemoved(
		QMargins(S(22), S(18), S(52), S(18)));
}

void View::layoutLines() {
	const auto rect = lyricsRect();
	if (_linesWidth == rect.width()) {
		return;
	}
	_linesWidth = rect.width();
	auto top = 0;
	for (auto i = 0; i != int(_lines.size()); ++i) {
		auto &line = _lines[i];
		const auto text = line.text.isEmpty() ? u"..."_q : line.text;
		const auto &font = (i == _current) ? _currentFont : _lineFont;
		line.top = top;
		line.height = QFontMetrics(font->f).boundingRect(
			QRect(0, 0, rect.width(), 10000),
			Qt::TextWordWrap,
			text).height();
		top += line.height + S(10);
	}
	_linesHeight = top;
}

void View::updateCurrentLine() {
	if (_collapsed || _lyrics != Lyrics::Synced || _lines.empty()) {
		return;
	}
	layoutLines();
	const auto now = position();
	auto current = -1;
	for (auto i = 0; i != int(_lines.size()); ++i) {
		if (_lines[i].time <= now) {
			current = i;
		} else {
			break;
		}
	}
	if (current == _current) {
		return;
	}
	_current = current;
	_linesWidth = 0;
	layoutLines();
	const auto rect = lyricsRect();
	const auto &line = _lines[std::max(current, 0)];
	const auto target = std::clamp(
		float64(line.top + line.height / 2 - rect.height() / 3),
		0.,
		float64(std::max(_linesHeight - rect.height() / 2, 0)));
	_scrollFrom = _scroll;
	_scrollTo = target;
	_scrollAnimation.stop();
	_scrollAnimation.start([=] {
		_scroll = _scrollFrom
			+ (_scrollTo - _scrollFrom) * _scrollAnimation.value(1.);
		update(lyricsCardRect());
	}, 0., 1., 420, anim::easeOutCirc);
}

void View::updateProgress() {
	const auto slider = sliderRect();
	const auto second = position() / 1000;
	const auto pixel = (_state.length > 0)
		? int(slider.width() * _state.position / _state.length)
		: 0;
	if (_shownSecond == second && _shownPixel == pixel) {
		return;
	}
	_shownSecond = second;
	_shownPixel = pixel;
	update(slider.marginsAdded({ S(16), S(16), S(16), S(40) }));
}

Button View::buttonAt(QPoint point, int *line) const {
	const auto close = [&](Button button, int radius) {
		const auto delta = point - buttonCenter(button);
		return (delta.x() * delta.x() + delta.y() * delta.y())
			<= radius * radius;
	};
	const auto play = QRect(
		buttonCenter(Button::Play) - QPoint(S(44), S(30)),
		QSize(S(88), S(60)));
	if (play.contains(point)) {
		return Button::Play;
	}
	for (const auto button : { Button::Previous, Button::Next }) {
		if (close(button, S(27))) {
			return button;
		}
	}
	for (const auto button : {
			Button::Shuffle,
			Button::Repeat,
			Button::Like,
			Button::Mute,
			Button::Side,
			Button::Sleep,
			Button::More }) {
		if (close(button, S(19))) {
			return button;
		}
	}
	if (_document
		&& AudioMsgId(_document, _context).changeablePlaybackSpeed()
		&& close(Button::Speed, S(20))) {
		return Button::Speed;
	}
	if (volumeRect().marginsAdded({ S(4), S(12), S(4), S(12) }).contains(point)) {
		return Button::Volume;
	}
	if (sliderRect().marginsAdded({ S(6), S(12), S(6), S(12) }).contains(point)) {
		return Button::Slider;
	}
	if (!_performer.isEmpty() && artistRect().contains(point)) {
		return Button::Artist;
	}
	if (_collapsed || _tab != Tab::Lyrics) {
		return Button::None;
	} else if (!_lines.empty() && close(Button::CopyLyrics, S(19))) {
		return Button::CopyLyrics;
	}
	const auto rect = lyricsRect();
	if (_lyrics == Lyrics::Synced && rect.contains(point)) {
		const auto y = point.y() - rect.y() + int(_scroll);
		for (auto i = 0; i != int(_lines.size()); ++i) {
			const auto &entry = _lines[i];
			if (y >= entry.top && y < entry.top + entry.height) {
				if (line) {
					*line = i;
				}
				return Button::Line;
			}
		}
	}
	return Button::None;
}

void View::seekTo(float64 progress) {
	const auto instance = Media::Player::instance();
	instance->startSeeking(Type::Song);
	instance->finishSeeking(Type::Song, std::clamp(progress, 0., 1.));
}

void View::mouseMoveEvent(QMouseEvent *e) {
	if (_volumeDrag) {
		const auto rect = volumeRect();
		setVolume(float64(e->pos().x() - rect.x()) / rect.width());
		return;
	}
	if (_seeking) {
		const auto rect = sliderRect();
		_seekValue = std::clamp(
			float64(e->pos().x() - rect.x()) / rect.width(),
			0.,
			1.);
		update();
		return;
	}
	const auto over = buttonAt(e->pos());
	if (_over != over) {
		_over = over;
		setCursor((over == Button::None)
			? style::cur_default
			: style::cur_pointer);
		update();
	}
}

void View::leaveEventHook(QEvent *e) {
	if (!_seeking && _over != Button::None) {
		_over = Button::None;
		setCursor(style::cur_default);
		update();
	}
}

void View::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	if (buttonAt(e->pos()) == Button::Volume) {
		const auto rect = volumeRect();
		_volumeDrag = true;
		setVolume(float64(e->pos().x() - rect.x()) / rect.width());
		return;
	}
	if (buttonAt(e->pos()) == Button::Slider && length() > 0) {
		_seeking = true;
		const auto rect = sliderRect();
		_seekValue = std::clamp(float64(e->pos().x() - rect.x()) / rect.width(), 0., 1.);
		update();
		Media::Player::instance()->startSeeking(Type::Song);
	}
}

void View::mouseReleaseEvent(QMouseEvent *e) {
	if (base::take(_volumeDrag)) {
		Core::App().saveSettingsDelayed();
		return;
	}
	if (e->button() != Qt::LeftButton) {
		return;
	}
	if (_seeking) {
		_seeking = false;
		Media::Player::instance()->finishSeeking(Type::Song, _seekValue);
		update();
		return;
	}
	auto line = -1;
	const auto instance = Media::Player::instance();
	switch (buttonAt(e->pos(), &line)) {
	case Button::Previous: instance->previous(Type::Song); break;
	case Button::Next: instance->next(Type::Song); break;
	case Button::Play: instance->playPause(Type::Song); break;
	case Button::Shuffle:
		PlayerQueue::ToggleShuffle();
		update();
		break;
	case Button::Like:
		if (_document) {
			auto &music = _document->owner().savedMusic();
			if (music.has(_document)) {
				music.remove(_document);
			} else if (PlayerQueue::CanExport(track())) {
				music.save(_document, Data::FileOriginMessage(_context));
			}
			update();
		}
		break;
	case Button::Artist: {
		const auto artist = _performer;
		setCollapsed(false);
		setTab(Tab::Music);
		_panel->search(artist);
	} break;
	case Button::Mute: {
		auto &settings = Core::App().settings();
		if (settings.songVolume() > 0.) {
			settings.setRememberedSongVolume(settings.songVolume());
			setVolume(0.);
		} else {
			setVolume(settings.rememberedSongVolume());
		}
		Core::App().saveSettingsDelayed();
	} break;
	case Button::Speed: showSpeedMenu(); break;
	case Button::Side: setCollapsed(!_collapsed); break;
	case Button::Sleep: showSleepMenu(); break;
	case Button::More: showMoreMenu(); break;
	case Button::Repeat: {
		auto &settings = Core::App().settings();
		const auto mode = settings.playerRepeatMode();
		settings.setPlayerRepeatMode((mode == Media::RepeatMode::None)
			? Media::RepeatMode::All
			: (mode == Media::RepeatMode::All)
			? Media::RepeatMode::One
			: Media::RepeatMode::None);
		Core::App().saveSettingsDelayed();
		update();
	} break;
	case Button::CopyLyrics: copyLyrics(); break;
	case Button::Line:
		if (line >= 0 && length() > 0) {
			seekTo(float64(_lines[line].time) / length());
		}
		break;
	default: break;
	}
}

void View::copyLyrics() {
	if (_lines.empty()) {
		return;
	}
	auto text = QStringList();
	for (const auto &entry : _lines) {
		text.push_back(entry.text);
	}
	QGuiApplication::clipboard()->setText(text.join('\n'));
	_controller->showToast(tr::ayu_PlayerLyricsCopied(tr::now));
}

void View::setVolume(float64 value) {
	const auto volume = std::clamp(value, 0., 1.);
	Core::App().settings().setSongVolume(volume);
	Media::Player::mixer()->setSongVolume(volume);
	update();
}

void View::popup(QPoint center) {
	if (!_menu->empty()) {
		_menu->popup(mapToGlobal(center + QPoint(-S(16), S(18))));
	}
}

void View::showSpeedMenu() {
	const auto instance = Media::Player::instance();
	const auto now = Core::App().settings().audioPlaybackSpeed();
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::defaultPopupMenu);
	for (const auto speed : { 0.5, 0.75, 1., 1.25, 1.5, 2. }) {
		AddCheck(
			_menu.get(),
			QString::number(speed) + QChar(0xD7),
			[=] {
				Core::App().settings().setAudioPlaybackSpeed(speed);
				instance->setPlaybackSpeed(speed);
				Core::App().saveSettingsDelayed();
				update();
			},
			std::abs(speed - now) < 0.01);
	}
	popup(buttonCenter(Button::Speed));
}

void View::showSleepMenu() {
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::defaultPopupMenu);
	const auto now = PlayerQueue::SleepMinutes();
	const auto add = [&](const QString &text, int minutes) {
		AddCheck(_menu.get(), text, [=] {
			PlayerQueue::SetSleep(minutes);
		}, now == minutes);
	};
	add(tr::ayu_PlayerSleepOff(tr::now), 0);
	for (const auto minutes : { 15, 30, 60 }) {
		add(tr::lng_minutes(tr::now, lt_count, minutes), minutes);
	}
	add(tr::ayu_PlayerSleepTrack(tr::now), -1);
	popup(buttonCenter(Button::Sleep));
}

void View::showMoreMenu() {
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	PlayerLibrary::FillTrackMenu(_menu.get(), _controller, track(), {
		.close = _close,
		.search = crl::guard(this, [=](QString text) {
			setCollapsed(false);
			setTab(Tab::Music);
			_panel->search(text);
		}),
	});
	popup(buttonCenter(Button::More));
}

void View::wheelEvent(QWheelEvent *e) {
	if (_collapsed
		|| _tab != Tab::Lyrics
		|| (_lyrics != Lyrics::Plain && _lyrics != Lyrics::Synced)) {
		return;
	}
	layoutLines();
	const auto rect = lyricsRect();
	_scrollAnimation.stop();
	_scroll = std::clamp(
		_scroll - e->angleDelta().y() / 2.,
		0.,
		float64(std::max(_linesHeight - rect.height() / 2, 0)));
	update();
}

void View::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	const auto colors = PlayerLibrary::Palette();
	const auto radius = st::boxRadius;
	auto clip = QPainterPath();
	clip.addRoundedRect(rect(), radius, radius);
	p.setClipPath(clip);
	p.fillRect(rect(), colors.bg);
	p.fillRect(
		narrow()
			? QRect(0, 0, width(), sideWidth())
			: QRect(0, 0, sideWidth(), height()),
		colors.side);
	if (!_collapsed && _tab == Tab::Lyrics) {
		auto card = QPainterPath();
		card.addRoundedRect(lyricsCardRect(), S(20), S(20));
		p.fillPath(card, colors.card);
	}

	if (!narrow() && e->rect().x() >= sideWidth()) {
		if (!_collapsed && _tab == Tab::Lyrics) {
			paintLyrics(p);
		}
		return;
	}
	const auto cover = coverRect();
	auto path = QPainterPath();
	const auto coverRadius = S(24);
	path.addRoundedRect(cover, coverRadius, coverRadius);
	p.save();
	if (cover.height() <= 0) {
		p.setOpacity(0.);
	}
	if (!_cover.isNull()) {
		const auto ratio = style::DevicePixelRatio();
		if (_coverRounded.size() != cover.size() * ratio
			|| _coverRoundedKey != _cover.cacheKey()
			|| _coverRoundedRadius != coverRadius) {
			_coverRoundedKey = _cover.cacheKey();
			_coverRoundedRadius = coverRadius;
			_coverRounded = QImage(
				cover.size() * ratio,
				QImage::Format_ARGB32_Premultiplied);
			_coverRounded.fill(Qt::transparent);
			auto scaled = _cover.scaled(
				_coverRounded.size(),
				Qt::KeepAspectRatioByExpanding,
				Qt::SmoothTransformation);
			scaled.setDevicePixelRatio(1.);
			auto brush = QBrush(scaled);
			brush.setTransform(QTransform::fromTranslate(
				-(scaled.width() - _coverRounded.width()) / 2,
				-(scaled.height() - _coverRounded.height()) / 2));
			auto q = QPainter(&_coverRounded);
			q.setRenderHint(QPainter::Antialiasing);
			q.setPen(Qt::NoPen);
			q.setBrush(brush);
			q.drawRoundedRect(
				QRect(QPoint(), _coverRounded.size()),
				coverRadius * ratio,
				coverRadius * ratio);
			q.end();
			_coverRounded.setDevicePixelRatio(ratio);
		}
		p.drawImage(cover.topLeft(), _coverRounded);
	} else if (_document && _document->thumbnailLoading()) {
		XGram::PaintLoading(p, cover, coverRadius);
	} else {
		p.fillPath(path, colors.raised);
		p.setPen(colors.sub);
		p.setFont(style::font(S(72), style::FontFlags(), 0)->f);
		p.drawText(cover, Qt::AlignCenter, QString(QChar(0x266B)));
	}

	p.restore();
	paintControls(p);
	if (!_collapsed && _tab == Tab::Lyrics) {
		paintLyrics(p);
	}
}

void View::paintSlider(
		QPainter &p,
		QRect rect,
		float64 value,
		bool over) {
	const auto colors = PlayerLibrary::Palette();
	const auto handleWidth = S(4);
	const auto handleHeight = S(over ? 24 : 20);
	const auto gap = S(4);
	const auto radius = rect.height() / 2.;
	const auto handle = rect.x()
		+ int((rect.width() - handleWidth) * std::clamp(value, 0., 1.));
	p.setPen(Qt::NoPen);
	if (handle - gap > rect.x()) {
		p.setBrush(colors.accent);
		p.drawRoundedRect(
			QRectF(rect.x(), rect.y(), handle - gap - rect.x(), rect.height()),
			radius,
			radius);
	}
	const auto from = handle + handleWidth + gap;
	const auto till = rect.x() + rect.width();
	if (from < till) {
		p.setBrush(colors.raised);
		p.drawRoundedRect(
			QRectF(from, rect.y(), till - from, rect.height()),
			radius,
			radius);
	}
	p.setBrush(colors.accent);
	p.drawRoundedRect(
		QRectF(
			handle,
			rect.y() + (rect.height() - handleHeight) / 2.,
			handleWidth,
			handleHeight),
		handleWidth / 2.,
		handleWidth / 2.);
}

void View::paintControls(QPainter &p) {
	const auto colors = PlayerLibrary::Palette();
	const auto side = narrow() ? width() : sideWidth();
	const auto left = S(28);
	const auto textWidth = side
		- 2 * left
		- S((_collapsed && narrow()) ? 88 : 48);
	p.setPen(colors.fg);
	p.setFont(_titleFont->f);
	p.drawText(
		QRect(left, titleTop(), textWidth, _titleFont->height),
		Qt::AlignLeft | Qt::AlignVCenter,
		_titleFont->elided(_title, textWidth));
	p.setPen((_over == Button::Artist)
		? colors.link
		: colors.sub);
	p.setFont(_subtitleFont->f);
	p.drawText(
		QRect(left, artistRect().y(), textWidth, _subtitleFont->height),
		Qt::AlignLeft | Qt::AlignVCenter,
		_subtitleFont->elided(_performer, textWidth));
	const auto source = [&] {
		const auto known = PlayerQueue::Source();
		if (!known.isEmpty() || !_document) {
			return known;
		}
		const auto item = _document->owner().message(_context);
		return (item && item->isRegular())
			? item->history()->peer->name()
			: QString();
	}();
	p.setPen(colors.sub);
	p.setFont(_timeFont->f);
	p.drawText(
		QRect(
			left,
			artistRect().y() + artistRect().height() + S(2),
			textWidth,
			_timeFont->height),
		Qt::AlignLeft | Qt::AlignVCenter,
		_timeFont->elided(source, textWidth));

	const auto slider = sliderRect();
	const auto total = length();
	const auto now = position();
	paintSlider(
		p,
		slider,
		(total > 0) ? (float64(now) / total) : 0.,
		(_over == Button::Slider) || _seeking);
	p.setFont(_timeFont->f);
	p.setPen(colors.sub);
	const auto times = QRect(
		slider.x(),
		slider.y() + slider.height() + S(10),
		slider.width(),
		_timeFont->height);
	p.drawText(times, Qt::AlignLeft, PlayerLibrary::FormatTime(now));
	p.drawText(times, Qt::AlignRight, (total > now ? u"-"_q : QString())
		+ PlayerLibrary::FormatTime(std::max(total - now, crl::time(0))));

	const auto paintSkip = [&](Button button, bool forward) {
		const auto center = buttonCenter(button);
		p.setPen(Qt::NoPen);
		p.setBrush((_over == button) ? colors.tonal : colors.raised);
		p.drawEllipse(QPointF(center), S(26), S(26));
		const auto h = S(7);
		const auto w = S(10);
		const auto dir = forward ? 1 : -1;
		const auto start = center.x() - dir * S(6);
		auto pen = QPen(colors.fg, style::ConvertScaleExact(1.6));
		pen.setJoinStyle(Qt::RoundJoin);
		pen.setCapStyle(Qt::RoundCap);
		p.setPen(pen);
		p.setBrush(colors.fg);
		p.drawPolygon(QPolygonF{
			QPointF(start, center.y() - h),
			QPointF(start + dir * w, center.y()),
			QPointF(start, center.y() + h) });
		const auto bar = start + dir * (w + S(3));
		p.drawLine(
			QPointF(bar, center.y() - h),
			QPointF(bar, center.y() + h));
	};
	paintSkip(Button::Previous, false);
	paintSkip(Button::Next, true);

	const auto &settings = Core::App().settings();
	const auto repeat = settings.playerRepeatMode();
	const auto paintIcon = [&](
			Button button,
			const style::icon &icon,
			bool active,
			int size = 38) {
		const auto center = buttonCenter(button);
		const auto rect = QRect(
			center.x() - S(size) / 2,
			center.y() - S(size) / 2,
			S(size),
			S(size));
		const auto over = (_over == button);
		if (active || over) {
			p.setPen(Qt::NoPen);
			p.setBrush(active ? colors.tonal : colors.raised);
			p.drawEllipse(rect);
		}
		icon.paintInCenter(
			p,
			rect,
			active ? colors.link : over ? colors.fg : colors.sub);
	};
	paintIcon(
		Button::Shuffle,
		st::mediaPlayerShuffleIcon,
		settings.playerOrderMode() == Media::OrderMode::Shuffle);
	paintIcon(
		Button::Repeat,
		(repeat == Media::RepeatMode::One)
			? st::mediaPlayerRepeatOneIcon
			: st::mediaPlayerRepeatButton.icon,
		repeat != Media::RepeatMode::None);
	const auto liked = _document
		&& _document->owner().savedMusic().has(_document);
	if (liked || PlayerQueue::CanExport(track())) {
		paintIcon(Button::Like, st::menuIconFave, liked);
	}
	const auto volume = settings.songVolume();
	paintIcon(
		Button::Mute,
		(volume > 0.)
			? st::mediaPlayerVolumeToggle.icon
			: st::mediaPlayerVolumeIcon0,
		false,
		34);
	paintSlider(
		p,
		volumeRect(),
		volume,
		(_over == Button::Volume) || _volumeDrag);
	paintIcon(
		Button::Sleep,
		st::menuIconTimer,
		PlayerQueue::SleepMinutes() != 0,
		34);
	paintIcon(Button::More, st::infoTopBarMenuActive, false, 34);
	{
		const auto center = QPointF(buttonCenter(Button::Side));
		const auto over = (_over == Button::Side);
		if (over) {
			p.setPen(Qt::NoPen);
			p.setBrush(colors.raised);
			p.drawEllipse(center, S(17), S(17));
		}
		const auto color = over ? colors.fg : colors.sub;
		const auto frame = QRectF(
			center.x() - S(9),
			center.y() - S(7),
			S(18),
			S(14));
		p.setPen(QPen(color, style::ConvertScaleExact(1.5)));
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(frame, S(4), S(4));
		const auto line = frame.x() + S(11);
		p.drawLine(
			QPointF(line, frame.top()),
			QPointF(line, frame.bottom()));
		if (!_collapsed) {
			auto fill = QPainterPath();
			fill.addRoundedRect(frame, S(4), S(4));
			p.save();
			p.setClipRect(
				QRectF(line, frame.top(), frame.right() - line, frame.height()),
				Qt::IntersectClip);
			p.fillPath(fill, color);
			p.restore();
		}
	}
	if (_document
		&& AudioMsgId(_document, _context).changeablePlaybackSpeed()) {
		const auto speed = settings.audioPlaybackSpeed();
		const auto center = buttonCenter(Button::Speed);
		const auto rect = QRect(
			center.x() - S(21),
			center.y() - S(17),
			S(42),
			S(34));
		const auto active = std::abs(speed - 1.) > 0.01;
		if (active || _over == Button::Speed) {
			p.setPen(Qt::NoPen);
			p.setBrush(active ? colors.tonal : colors.raised);
			p.drawRoundedRect(rect, S(17), S(17));
		}
		p.setPen(active ? colors.link : colors.sub);
		p.setFont(st::semiboldFont);
		p.drawText(
			rect,
			Qt::AlignCenter,
			QString::number(speed) + QChar(0xD7));
	}

	const auto play = QPointF(buttonCenter(Button::Play));
	const auto playing = Media::Player::ShowPauseIcon(_state.state);
	if (_playing != playing) {
		_playing = playing;
		_playShape.start(
			[=] { update(); },
			playing ? 0. : 1.,
			playing ? 1. : 0.,
			220,
			anim::easeOutCubic);
	}
	const auto shape = _playShape.value(playing ? 1. : 0.);
	const auto rounding = S(30) - shape * S(11);
	auto background = colors.accent;
	if (_over == Button::Play) {
		background = anim::color(background, colors.fg, .12);
	}
	p.setPen(Qt::NoPen);
	p.setBrush(background);
	p.drawRoundedRect(
		QRectF(play.x() - S(44), play.y() - S(30), S(88), S(60)),
		rounding,
		rounding);
	p.setBrush(colors.onAccent);
	if (playing) {
		for (const auto shift : { -S(8), S(3) }) {
			p.drawRoundedRect(
				QRectF(play.x() + shift, play.y() - S(10), S(5), S(20)),
				S(2),
				S(2));
		}
	} else {
		auto pen = QPen(colors.onAccent, style::ConvertScaleExact(2.));
		pen.setJoinStyle(Qt::RoundJoin);
		p.setPen(pen);
		p.drawPolygon(QPolygonF{
			play + QPointF(-S(5), -S(9)),
			play + QPointF(S(9), 0),
			play + QPointF(-S(5), S(9)) });
	}
}

void View::paintLyrics(QPainter &p) {
	const auto rect = lyricsRect();
	const auto colors = PlayerLibrary::Palette();
	if (_lyrics == Lyrics::Loading) {
		return;
	}
	if (_lyrics == Lyrics::None) {
		p.setPen(colors.sub);
		p.setFont(_subtitleFont->f);
		p.drawText(
			rect,
			Qt::AlignCenter | Qt::TextWordWrap,
			AyuSettings::getInstance().playerLyrics()
				? tr::ayu_PlayerLyricsNone(tr::now)
				: tr::ayu_PlayerLyricsDisabled(tr::now));
		return;
	}
	{
		const auto center = buttonCenter(Button::CopyLyrics);
		const auto area = QRect(center - QPoint(S(18), S(18)), QSize(S(36), S(36)));
		if (_over == Button::CopyLyrics) {
			p.setPen(Qt::NoPen);
			p.setBrush(colors.raised);
			p.drawEllipse(area);
		}
		st::menuIconCopy.paintInCenter(
			p,
			area,
			(_over == Button::CopyLyrics) ? colors.fg : colors.sub);
	}
	layoutLines();
	p.save();
	p.setClipRect(rect);
	const auto synced = (_lyrics == Lyrics::Synced);
	for (auto i = 0; i != int(_lines.size()); ++i) {
		const auto &line = _lines[i];
		const auto top = rect.y() + line.top - int(_scroll);
		if (top + line.height < rect.y() || top > rect.bottom()) {
			continue;
		}
		const auto current = synced && (i == _current);
		const auto passed = synced && (i < _current);
		const auto edge = std::min(
			top + line.height - rect.y(),
			rect.bottom() - top);
		const auto edgeFade = std::clamp(edge / float64(S(48)), 0., 1.);
		auto color = (current || !synced) ? colors.fg : colors.sub;
		color.setAlphaF(color.alphaF()
			* (current ? 1. : passed ? 0.6 : 1.)
			* edgeFade);
		p.setPen(color);
		p.setFont((current ? _currentFont : _lineFont)->f);
		p.drawText(
			QRect(rect.x(), top, rect.width(), line.height),
			Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
			line.text.isEmpty() ? QString(QChar(0x266A)) : line.text);
	}
	p.restore();
}

} // namespace

class PlayerBox final : public Ui::BoxContent {
public:
	PlayerBox(QWidget*, not_null<Window::SessionController*> controller)
	: _controller(controller) {
	}

protected:
	void prepare() override {
		const auto outer = _controller->widget()->size();
		const auto width = std::max(
			std::min(outer.width() - S(40), S(1040)),
			S(360));
		const auto height = std::max(
			std::min(outer.height() - S(56), S(600)),
			S(420));
		const auto view = Ui::CreateChild<View>(
			this,
			_controller,
			QSize(width, height),
			[=] { closeBox(); },
			[=] { refreshSize(); });
		_view = view;
		setStyle(st::xgramPlayerBox);
		setNoContentMargin(true);
		refreshSize();
		view->moveToLeft(0, 0);
		view->show();
	}

private:
	void refreshSize() {
		const auto width = _view->desiredWidth();
		_view->resizeToWidth(width);
		setDimensions(width, _view->height());
	}

	const not_null<Window::SessionController*> _controller;
	View *_view = nullptr;

};

void Show(not_null<Window::SessionController*> controller) {
	controller->show(Box<PlayerBox>(controller));
}

} // namespace XGram::FullPlayer
