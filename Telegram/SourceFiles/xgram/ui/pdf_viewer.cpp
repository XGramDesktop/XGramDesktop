#include "xgram/ui/pdf_viewer.h"

#ifdef Q_OS_WIN
#include "xgram/ui/tool_strip.h"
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
		const auto scale = 2600. / std::max(size.Width, size.Height);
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

void Viewer(
		not_null<Ui::GenericBox*> box,
		QString title,
		QString path,
		QByteArray content,
		qint64 size,
		Fn<bool()> valid) {
	struct State {
		QByteArray bytes;
		Page page;
		int index = 0;
		bool busy = false;
		int zoom = 100;
		QPoint shift;
		std::optional<QPoint> cursor;
		rpl::variable<QString> progress;
		QPointer<Ui::RoundButton> back;
		QPointer<Ui::RoundButton> next;
	};
	const auto state = box->lifetime().make_state<State>();
	state->bytes = std::move(content);
	box->setTitle(rpl::single(std::move(title)));
	box->setAdditionalTitle(state->progress.value());
	box->setWidth(style::ConvertScale(600));
	const auto area = box->addRow(object_ptr<Ui::FixedHeightWidget>(
		box, style::ConvertScale(406)));
	const auto tools = box->addRow(object_ptr<Ui::FixedHeightWidget>(
		box, style::ConvertScale(42)));
	const auto smaller = UiTools::Icon(tools, tr::ayu_ToolZoomOut(tr::now), st::menuIconZoomOut);
	const auto larger = UiTools::Icon(tools, tr::ayu_ToolZoomIn(tr::now), st::menuIconZoomIn);
	const auto reset = Ui::CreateChild<Ui::LinkButton>(
		tools, tr::ayu_FileFit(tr::now));
	const auto label = Ui::CreateChild<Ui::FlatLabel>(tools, st::boxLabel);
	const auto update = [=] {
		const auto ready = !state->page.image.isNull() && !state->busy;
		smaller->setDisabled(!ready || state->zoom <= 100);
		larger->setDisabled(!ready || state->zoom >= 400);
		reset->setDisabled(!ready || state->zoom == 100);
		const auto side = smaller->width();
		const auto top = (tools->height() - side) / 2;
		const auto center = tools->width() / 2;
		label->setText(QString::number(state->zoom) + u"%"_q);
		label->resizeToNaturalWidth(style::ConvertScale(62));
		label->moveToLeft(center - label->width() / 2, (tools->height() - label->height()) / 2);
		smaller->moveToLeft(center - 2 * side, top);
		larger->moveToLeft(center + side, top);
		reset->moveToRight(0, (tools->height() - reset->height()) / 2);
		area->setCursor((state->zoom > 100) ? Qt::OpenHandCursor : Qt::ArrowCursor);
		area->setToolTip((state->zoom > 100) ? tr::ayu_PdfDrag(tr::now) : QString());
		area->update();
	};
	tools->widthValue() | rpl::on_next(update, tools->lifetime());
	area->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(area);
		auto hq = PainterHighQualityEnabler(p);
		const auto &image = state->page.image;
		if (state->busy || image.isNull()) {
			p.setPen(st::windowSubTextFg);
			p.drawText(area->rect(), Qt::AlignCenter | Qt::TextWordWrap,
				state->busy ? tr::ayu_PdfLoading(tr::now) : tr::ayu_PdfError(tr::now));
			return;
		}
		const auto extent = image.size().scaled(area->size(), Qt::KeepAspectRatio)
			* (state->zoom / 100.);
		const auto dx = std::max(0, (extent.width() - area->width()) / 2);
		const auto dy = std::max(0, (extent.height() - area->height()) / 2);
		state->shift = QPoint(std::clamp(state->shift.x(), -dx, dx),
			std::clamp(state->shift.y(), -dy, dy));
		auto rect = QRect(QPoint(), extent);
		rect.moveCenter(area->rect().center() + state->shift);
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		p.drawImage(rect, image);
	}, area->lifetime());
	area->events() | rpl::on_next([=](not_null<QEvent*> event) {
		if (event->type() == QEvent::MouseButtonPress && state->zoom > 100) {
			state->cursor = static_cast<QMouseEvent*>(event.get())->pos();
			area->setCursor(Qt::ClosedHandCursor);
		} else if (event->type() == QEvent::MouseButtonRelease) {
			state->cursor.reset();
			update();
		} else if (event->type() == QEvent::MouseMove && state->cursor) {
			const auto point = static_cast<QMouseEvent*>(event.get())->pos();
			state->shift += point - *state->cursor;
			state->cursor = point;
			area->update();
		}
	}, area->lifetime());
	smaller->setClickedCallback([=] { state->zoom -= 25; update(); });
	larger->setClickedCallback([=] { state->zoom += 25; update(); });
	reset->setClickedCallback([=] {
		state->shift = QPoint();
		state->zoom = 100;
		update();
	});
	const auto read = [=](int index) {
		if (!valid()) {
			box->closeBox();
			return;
		}
		if (state->busy || index < 0 || (index && index >= state->page.count)) {
			return;
		}
		state->busy = true;
		state->cursor.reset();
		update();
		const auto guard = QPointer<Ui::GenericBox>(box.get());
		const auto finish = [=](QByteArray data, Page page) {
			if (!guard) {
				return;
			} else if (!valid()) {
				guard->closeBox();
				return;
			}
			state->busy = false;
			state->bytes = std::move(data);
			state->page = std::move(page);
			state->index = index;
			state->shift = QPoint();
			state->progress = state->page.count
				? QString::number(index + 1) + u" / "_q + QString::number(state->page.count)
				: QString();
			state->back->setVisible(index > 0);
			state->next->setVisible(index + 1 < state->page.count);
			update();
		};
		const auto cached = state->bytes;
		crl::async([=] {
			auto data = cached;
			if (data.isEmpty()) {
				auto file = QFile(path);
				if (file.open(QIODevice::ReadOnly) && file.size() == size) {
					data = file.read(size);
				}
			}
			auto page = (data.size() == size) ? Render(data, index) : Page();
			crl::on_main([=] { finish(data, page); });
		});
	};
	state->back = box->addLeftButton(tr::ayu_GoBack(), [=] { read(state->index - 1); });
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	state->next = box->addButton(tr::ayu_FileNext(), [=] { read(state->index + 1); });
	state->next->hide();
	state->back->hide();
	read(0);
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
		weak->show(Box(Viewer, file->filename(), path, bytes, qint64(file->size), Fn<bool()>(valid)));
	}, &st::menuIconFile);
}

}
#endif
