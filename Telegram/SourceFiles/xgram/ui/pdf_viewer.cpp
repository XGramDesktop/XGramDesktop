#include "xgram/ui/pdf_viewer.h"

#ifdef Q_OS_WIN
#include "data/data_file_click_handler.h"
#include "ui/abstract_button.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/vertical_layout.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_window.h"
#include <QtGui/QPainterPath>
#include <QtGui/QResizeEvent>
#include <QtGui/QWheelEvent>
#include "ayu/ayu_settings.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_media_types.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include <QtCore/QFile>
#include <QtCore/QPointer>
#include <QtGui/QMouseEvent>
#include "base/platform/win/base_windows_winrt.h"
#include <winrt/Windows.Data.Pdf.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>

namespace XGram::Pdf {
namespace {

constexpr auto kLimit = 64 * 1024 * 1024;

struct Page {
	QImage image;
	int count = 0;
};

Page Render(const QByteArray &bytes, int index) {
	using namespace winrt::Windows::Data::Pdf;
	using namespace winrt::Windows::Storage::Streams;
	auto result = Page();
	if (bytes.isEmpty() || bytes.size() > kLimit
		|| !bytes.left(1024).contains("%PDF-")
		|| !base::WinRT::Try([] { winrt::init_apartment(); })) {
		return result;
	}
	base::WinRT::Try([&] {
		auto source = InMemoryRandomAccessStream();
		auto writer = DataWriter(source.GetOutputStreamAt(0));
		const auto start = reinterpret_cast<const uint8_t*>(bytes.constData());
		writer.WriteBytes(winrt::array_view<const uint8_t>(start, start + bytes.size()));
		writer.StoreAsync().get();
		writer.FlushAsync().get();
		source.Seek(0);
		const auto document = PdfDocument::LoadFromStreamAsync(source).get();
		result.count = int(document.PageCount());
		if (index < 0 || index >= result.count) {
			return;
		}
		const auto page = document.GetPage(uint32_t(index));
		const auto size = page.Size();
		if (!(size.Width > 0 && size.Height > 0)
			|| size.Width > 100000 || size.Height > 100000) {
			return;
		}
		const auto scale = 1950. / std::max(size.Width, size.Height);
		auto options = PdfPageRenderOptions();
		options.DestinationWidth(std::max(1, int(scale * size.Width)));
		options.DestinationHeight(std::max(1, int(scale * size.Height)));
		auto stream = InMemoryRandomAccessStream();
		page.RenderToStreamAsync(stream, options).get();
		if (!stream.Size() || stream.Size() > kLimit) {
			return;
		}
		auto reader = DataReader(stream.GetInputStreamAt(0));
		const auto count = uint32_t(stream.Size());
		if (reader.LoadAsync(count).get() != count) {
			return;
		}
		auto pixels = std::vector<uint8_t>(count);
		reader.ReadBytes(pixels);
		result.image = QImage::fromData(pixels.data(), int(count));
	});
	winrt::uninit_apartment();
	return result;
}

[[nodiscard]] QColor Mix(QColor a, QColor b, float64 k) {
	return QColor(
		anim::interpolate(a.red(), b.red(), k),
		anim::interpolate(a.green(), b.green(), k),
		anim::interpolate(a.blue(), b.blue(), k));
}

[[nodiscard]] QColor CardColor() {
	return Mix(st::windowBg->c, st::windowFg->c, 0.055);
}

[[nodiscard]] QColor TonalColor(bool over) {
	return Mix(st::windowBg->c, st::windowBgActive->c, over ? 0.3 : 0.22);
}

void SetupHoverRepaint(not_null<Ui::AbstractButton*> button) {
	button->setCursor(style::cur_pointer);
	button->events() | rpl::filter([](not_null<QEvent*> e) {
		return (e->type() == QEvent::Enter) || (e->type() == QEvent::Leave);
	}) | rpl::on_next([=] {
		crl::on_main(button, [=] { button->update(); });
	}, button->lifetime());
}

not_null<Ui::RpWidget*> AddHeader(
		not_null<Ui::GenericBox*> box,
		const QString &title,
		rpl::producer<int> pages,
		Fn<void()> openExternal) {
	const auto margin = st::xgramPdfHeaderMargin;
	const auto height = st::xgramPdfHeaderHeight;
	const auto header = box->setPinnedToTopContent(
		object_ptr<Ui::RpWidget>(box));
	header->resize(st::boxWideWidth * 3 / 2, height + margin * 2);
	struct State {
		int pages = 0;
	};
	const auto state = header->lifetime().make_state<State>();
	std::move(pages) | rpl::on_next([=](int count) {
		state->pages = count;
		header->update();
	}, header->lifetime());

	const auto close = Ui::CreateChild<Ui::AbstractButton>(header);
	close->resize(st::xgramPdfCloseSize, st::xgramPdfCloseSize);
	close->setAccessibleName(tr::lng_close(tr::now));
	close->setClickedCallback([=] { box->closeBox(); });
	SetupHoverRepaint(close);
	close->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(close);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(Mix(
			st::windowBg->c,
			st::windowFg->c,
			close->isOver() ? 0.14 : 0.08));
		p.drawEllipse(close->rect());
		auto pen = QPen(st::windowFg->c);
		pen.setWidthF(style::ConvertScaleExact(2.));
		pen.setCapStyle(Qt::RoundCap);
		p.setPen(pen);
		const auto c = QRectF(close->rect()).center();
		const auto d = style::ConvertScaleExact(6.);
		p.drawLine(c + QPointF(-d, -d), c + QPointF(d, d));
		p.drawLine(c + QPointF(d, -d), c + QPointF(-d, d));
	}, close->lifetime());

	const auto open = Ui::CreateChild<Ui::AbstractButton>(header);
	const auto openText = tr::ayu_PdfExternal(tr::now);
	const auto &font = st::semiboldFont;
	const auto &openIcon = st::menuIconNewWindow;
	const auto openPadding = st::xgramPdfButtonPadding;
	open->resize(
		openPadding + openIcon.width() + st::xgramPdfButtonIconSkip
			+ font->width(openText) + openPadding,
		st::xgramPdfButtonHeight);
	open->setAccessibleName(openText);
	open->setToolTip(openText);
	open->setClickedCallback(openExternal);
	SetupHoverRepaint(open);
	open->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(open);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(TonalColor(open->isOver()));
		const auto radius = open->height() / 2.;
		p.drawRoundedRect(open->rect(), radius, radius);
		const auto compact = (open->width() == open->height());
		openIcon.paint(
			p,
			compact ? (open->width() - openIcon.width()) / 2 : openPadding,
			(open->height() - openIcon.height()) / 2,
			open->width(),
			st::windowBgActive->c);
		if (compact) {
			return;
		}
		p.setPen(st::windowBgActive);
		p.setFont(font);
		p.drawText(
			openPadding + openIcon.width() + st::xgramPdfButtonIconSkip,
			(open->height() - font->height) / 2 + font->ascent,
			openText);
	}, open->lifetime());

	const auto fullWidth = open->width();
	header->widthValue() | rpl::on_next([=](int width) {
		const auto plaque = QRect(margin, margin, width - margin * 2, height);
		open->resize((width < fullWidth + style::ConvertScale(250))
			? open->height() : fullWidth, open->height());
		close->moveToLeft(
			plaque.x() + plaque.width() - st::xgramPdfInnerSkip - close->width(),
			plaque.y() + (plaque.height() - close->height()) / 2);
		open->moveToLeft(
			close->x() - st::xgramPdfInnerSkip - open->width(),
			plaque.y() + (plaque.height() - open->height()) / 2);
	}, header->lifetime());

	header->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(header);
		auto hq = PainterHighQualityEnabler(p);
		const auto plaque = QRect(
			margin,
			margin,
			header->width() - margin * 2,
			height);
		p.setPen(Qt::NoPen);
		p.setBrush(CardColor());
		p.drawRoundedRect(
			plaque,
			st::xgramPdfHeaderRadius,
			st::xgramPdfHeaderRadius);
		const auto tile = st::xgramPdfTileSize;
		const auto tileRect = QRect(
			plaque.x() + st::xgramPdfInnerSkip + st::xgramPdfInnerSkip / 2,
			plaque.y() + (plaque.height() - tile) / 2,
			tile,
			tile);
		p.setBrush(TonalColor(false));
		p.drawRoundedRect(tileRect, st::xgramPdfTileRadius, st::xgramPdfTileRadius);
		st::menuIconFile.paintInCenter(p, tileRect, st::windowBgActive->c);
		const auto textLeft = tileRect.x() + tile + st::xgramPdfInnerSkip;
		const auto textWidth = std::max(open->x() - st::xgramPdfInnerSkip - textLeft, 0);
		const auto &sub = st::normalFont;
		const auto textTop = plaque.y()
			+ (plaque.height() - font->height - sub->height) / 2;
		p.setPen(st::windowBoldFg);
		p.setFont(font);
		p.drawText(
			textLeft,
			textTop + font->ascent,
			font->elided(title, textWidth));
		if (state->pages > 0) {
			p.setPen(st::windowSubTextFg);
			p.setFont(sub);
			p.drawText(
				textLeft,
				textTop + font->height + sub->ascent,
				sub->elided(
					tr::ayu_PdfPages(tr::now) + QChar(' ') + QString::number(state->pages),
					textWidth));
		}
	}, header->lifetime());
	return header;
}

struct Sheet {
	QRect rect;
	QImage image;
	double ratio = 1.;
	bool failed = false;
};

class Canvas final : public Ui::RpWidget {
public:
	Canvas(
			not_null<Ui::GenericBox*> box,
			rpl::variable<int> *count,
			Fn<bool()> valid)
	: RpWidget(box)
	, _box(box)
	, _count(count)
	, _valid(std::move(valid))
	, _counter(Ui::CreateChild<Ui::RpWidget>(box.get())) {
		resize(st::boxWideWidth * 3 / 2, style::ConvertScale(630));
		_counter->hide();
		_counter->setAttribute(Qt::WA_TransparentForMouseEvents);
		_counter->paintRequest() | rpl::on_next([=] {
			auto p = QPainter(_counter);
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(Mix(st::windowBg->c, st::windowFg->c, 0.1));
			const auto radius = _counter->height() / 2.;
			p.drawRoundedRect(_counter->rect(), radius, radius);
			p.setPen(st::windowFg);
			p.setFont(st::semiboldFont);
			p.drawText(_counter->rect(), Qt::AlignCenter, _position);
		}, lifetime());
		box->setInitScrollCallback([this] {
			_box->scrolls() | rpl::on_next([this] { refresh(); }, lifetime());
		});
		box->sizeValue() | rpl::on_next([=] { refresh(); }, lifetime());
		setToolTip(tr::ayu_PdfZoomHint(tr::now));
	}

	void open(QString path, QByteArray bytes, qint64 size) {
		const auto guard = QPointer<Canvas>(this);
		crl::async([=] {
			auto data = bytes;
			if (data.isEmpty()) {
				auto file = QFile(path);
				if (file.open(QIODevice::ReadOnly) && file.size() == size) {
					data = file.read(size);
				}
			}
			auto page = (data.size() == size) ? Render(data, 0) : Page();
			crl::on_main([=] {
				if (guard) {
					guard->ready(data, page);
				}
			});
		});
	}

private:
	void ready(QByteArray data, const Page &page) {
		if (!_valid()) {
			_box->closeBox();
			return;
		}
		_loading = false;
		if (page.count <= 0 || page.count > 100000 || page.image.isNull()) {
			update();
			return;
		}
		_bytes = std::move(data);
		*_count = page.count;
		_sheets.resize(page.count);
		const auto ratio = double(page.image.height()) / page.image.width();
		for (auto &sheet : _sheets) {
			sheet.ratio = ratio;
		}
		_sheets.front().image = page.image;
		layoutPages();
		refresh();
	}

	int pageAt(int y) const {
		const auto it = std::upper_bound(_sheets.begin(), _sheets.end(), y,
			[](int y, const Sheet &sheet) { return y < sheet.rect.top(); });
		return std::max(int(it - _sheets.begin()) - 1, 0);
	}

	void layoutPages() {
		if (_sheets.empty() || _layingOut) {
			return;
		}
		_layingOut = true;
		const auto gap = st::xgramPdfPageSkip;
		const auto available = std::max(1, width() - 2 * gap);
		auto y = gap;
		const auto maxHeight = std::max(
			1, (QWIDGETSIZE_MAX - 2 * gap) / int(_sheets.size()) - gap);
		for (auto &sheet : _sheets) {
			const auto base = (sheet.ratio < 1.) ? available : width() * 62 / 100;
			const auto w = std::max(1, base * _zoom / 100);
			const auto h = int(std::clamp(sheet.ratio * w, 1., double(maxHeight)));
			sheet.rect = QRect((width() - w) / 2, y, w, h);
			y += h + gap;
		}
		resize(width(), y);
		_layingOut = false;
		update();
	}

	QRect bounds(int index) const {
		const auto rect = _sheets[index].rect;
		const auto limit = std::max(0, (rect.width() - width()) / 2);
		return rect.translated(std::clamp(_pan, -limit, limit), 0);
	}

	int currentPage(int top, int viewport) const {
		if (top <= 0) {
			return 0;
		} else if (top + viewport >= height()) {
			return int(_sheets.size()) - 1;
		}
		return pageAt(top + viewport / 2);
	}

	void refresh() {
		if (_sheets.empty() || _layingOut) {
			return;
		}
		const auto top = _box->scrollTop();
		const auto viewport = std::max(1, _box->scrollHeight());
		const auto current = currentPage(top, viewport);
		_position = QString::number(current + 1)
			+ u" / "_q + QString::number(int(_sheets.size()));
		_counter->resize(st::semiboldFont->width(_position) + 2 * st::xgramPdfCounterPadding,
			st::xgramPdfCounterHeight);
		_counter->moveToLeft((_box->width() - _counter->width()) / 2,
			_box->height() - st::xgramPdfCounterSkip - _counter->height());
		_counter->show();
		_counter->raise();
		_counter->update();
		if (_busy) {
			return;
		}
		auto next = -1;
		for (auto i = 0; i != int(_sheets.size()); ++i) {
			auto &sheet = _sheets[i];
			const auto distance = std::abs(i - current);
			if (distance > 3 && (sheet.rect.bottom() < top || sheet.rect.top() > top + viewport)) {
				sheet.image = {};
			} else if (sheet.image.isNull() && !sheet.failed
				&& (distance <= 1 || (sheet.rect.bottom() >= top && sheet.rect.top() < top + viewport))
				&& (next < 0 || distance < std::abs(next - current))) {
				next = i;
			}
		}
		if (next < 0) {
			return;
		}
		if (!_valid()) {
			_box->closeBox();
			return;
		}
		_busy = true;
		const auto bytes = _bytes;
		const auto guard = QPointer<Canvas>(this);
		crl::async([=] {
			const auto page = Render(bytes, next);
			crl::on_main([=] {
				if (guard) {
					guard->loaded(next, page.image);
				}
			});
		});
	}

	void loaded(int index, QImage image) {
		if (!_valid()) {
			_box->closeBox();
			return;
		}
		auto &sheet = _sheets[index];
		sheet.failed = image.isNull();
		if (!sheet.failed) {
			const auto ratio = double(image.height()) / image.width();
			sheet.image = std::move(image);
			if (std::abs(sheet.ratio - ratio) > 0.0005) {
				const auto top = _box->scrollTop();
				const auto anchor = pageAt(top);
				const auto offset = top - _sheets[anchor].rect.y();
				sheet.ratio = ratio;
				layoutPages();
				_box->scrollToY(_sheets[anchor].rect.y() + offset);
			}
		}
		_busy = false;
		update();
		refresh();
	}

	void zoomTo(int zoom) {
		if (_sheets.empty() || _zoom == zoom) {
			return;
		}
		const auto center = _box->scrollHeight() / 2;
		const auto y = _box->scrollTop() + center;
		const auto anchor = pageAt(y);
		const auto &rect = _sheets[anchor].rect;
		const auto fraction = double(y - rect.top()) / rect.height();
		_zoom = zoom;
		_pan = 0;
		setCursor((_zoom > 100) ? Qt::OpenHandCursor : Qt::ArrowCursor);
		layoutPages();
		_box->scrollToY(rect.top() + int(rect.height() * fraction) - center);
		refresh();
	}

	void wheelEvent(QWheelEvent *e) override {
		if (e->modifiers() & Qt::ControlModifier) {
			const auto delta = e->angleDelta().y();
			if (delta) {
				zoomTo(std::clamp(_zoom + (delta > 0 ? 25 : -25), 100, 400));
			}
			e->accept();
		} else {
			e->ignore();
		}
	}

	void mouseDoubleClickEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton) {
			zoomTo((_zoom == 100) ? 175 : 100);
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (_zoom > 100 && e->button() == Qt::LeftButton) {
			_cursor = e->globalPosition().toPoint();
			setCursor(Qt::ClosedHandCursor);
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		if (_cursor) {
			const auto point = e->globalPosition().toPoint();
			const auto delta = point - *_cursor;
			_cursor = point;
			const auto &rect = _sheets[pageAt(e->pos().y())].rect;
			const auto limit = std::max(0, (rect.width() - width()) / 2);
			_pan = std::clamp(_pan + delta.x(), -limit, limit);
			_box->scrollToY(_box->scrollTop() - delta.y());
			update();
		}
	}

	void mouseReleaseEvent(QMouseEvent *) override {
		_cursor.reset();
		setCursor((_zoom > 100) ? Qt::OpenHandCursor : Qt::ArrowCursor);
	}

	void resizeEvent(QResizeEvent *e) override {
		RpWidget::resizeEvent(e);
		if (e->oldSize().width() != width()) {
			layoutPages();
			refresh();
		}
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		if (_sheets.empty()) {
			p.drawText(e->rect().adjusted(12, 0, -12, 0), Qt::AlignCenter | Qt::TextWordWrap,
				_loading ? tr::ayu_PdfLoading(tr::now) : tr::ayu_PdfError(tr::now));
			return;
		}
		const auto last = pageAt(e->rect().bottom());
		for (auto i = pageAt(e->rect().top()); i <= last; ++i) {
			const auto &sheet = _sheets[i];
			const auto rect = bounds(i);
			const auto radius = st::xgramPdfPageRadius;
			auto clip = QPainterPath();
			clip.addRoundedRect(QRectF(rect), radius, radius);
			p.save();
			p.setClipPath(clip);
			if (sheet.image.isNull()) {
				p.fillRect(rect, CardColor());
				p.drawText(rect.adjusted(8, 0, -8, 0), Qt::AlignCenter | Qt::TextWordWrap,
					sheet.failed ? tr::ayu_PdfError(tr::now) : tr::ayu_PdfLoading(tr::now));
			} else {
				p.setRenderHint(QPainter::SmoothPixmapTransform);
				p.drawImage(rect, sheet.image);
			}
			p.restore();
		}
	}

	const not_null<Ui::GenericBox*> _box;
	rpl::variable<int> *const _count;
	Fn<bool()> _valid;
	Ui::RpWidget *const _counter;
	QString _position;
	QByteArray _bytes;
	std::vector<Sheet> _sheets;
	std::optional<QPoint> _cursor;
	int _zoom = 100;
	int _pan = 0;
	bool _loading = true;
	bool _busy = false;
	bool _layingOut = false;
};

void Viewer(
		not_null<Ui::GenericBox*> box,
		QString title,
		QString path,
		QByteArray content,
		qint64 size,
		Fn<bool()> valid,
		Fn<void()> openExternal) {
	const auto count = box->lifetime().make_state<rpl::variable<int>>(0);
	box->setStyle(st::xgramPdfBox);
	box->setNoContentMargin(true);
	box->setWidth(st::boxWideWidth * 3 / 2);
	box->setMaxHeight(st::boxWideWidth * 2);
	AddHeader(box, title, count->value(), [=] {
		if (valid()) {
			openExternal();
		}
	});
	const auto canvas = box->addRow(
		object_ptr<Canvas>(box, count, std::move(valid)),
		QMargins());
	canvas->open(std::move(path), std::move(content), size);
}

DocumentData *File(HistoryItem *item) {
	const auto media = item ? item->media() : nullptr;
	const auto file = media ? media->document() : nullptr;
	return (file && !item->isDeleted() && !media->ttlSeconds()
		&& !media->hasSpoiler() && !item->forbidsSaving()
		&& !item->isAyuNoForwards() && !item->history()->peer->isAyuNoForwards()
		&& file->filename().endsWith(u".pdf"_q, Qt::CaseInsensitive)
		&& AyuSettings::getInstance().internalPdf()) ? file : nullptr;
}

}

void AddAction(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item,
		not_null<Window::SessionController*> controller) {
	const auto file = File(item);
	if (!file) {
		return;
	}
	const auto id = item->fullId();
	const auto weak = base::make_weak(controller);
	const auto valid = [=] {
		return weak && File(weak->session().data().message(id)) == file;
	};
	menu->addAction(tr::ayu_InternalPdf(tr::now), [=] {
		if (!valid()) {
			return;
		} else if (file->size > kLimit || file->size <= 0) {
			weak->showToast(tr::ayu_PdfLimit(tr::now));
			return;
		}
		const auto view = file->createMediaView();
		const auto path = file->filepath(true);
		const auto bytes = view->bytes();
		if (path.isEmpty() && bytes.isEmpty()) {
			weak->showToast(tr::ayu_PdfDownload(tr::now));
			return;
		}
		weak->show(Box(Viewer,
			file->filename(),
			path,
			bytes,
			qint64(file->size),
			Fn<bool()>(valid),
			Fn<void()>([=] {
				if (valid()) {
					DocumentOpenWithClickHandler::Open(Data::FileOriginMessage(id), file);
				}
			})));
	}, &st::menuIconFile);
}

}
#endif
