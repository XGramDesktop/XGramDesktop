#include "ffmpeg/ffmpeg_bytes_io_wrap.h"
#include "ffmpeg/ffmpeg_utility.h"
#include "lang/lang_keys.h"
#include "xgram/features/round_video.h"
#include "xgram/features/round_crop.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/widgets/buttons.h"
#include "editor/video/video_timeline.h"
#include "xgram/ui/tool_strip.h"
#include "ui/widgets/checkbox.h"
#include <QtCore/QPointer>
#include <QtGui/QPainterPath>
#include <QtGui/QMouseEvent>
#include <QtGui/QWheelEvent>
#include <QtCore/QTimer>
#include <atomic>
#include <thread>
#include <chrono>
#include "ui/layers/generic_box.h"
#include "ui/layers/layer_widget.h"
#include "ui/widgets/labels.h"
#include "ui/painter.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"

extern "C" {
#include <libavutil/audio_fifo.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace XGram::RoundVideo {
namespace {

constexpr auto kSide = 400;
constexpr auto kAudioFrequency = 48'000;
constexpr auto kAudioBitRate = 64 * 1024;
constexpr auto kVideoBitRate = 1536 * 1024;

struct Edit {
	QPointF center = { 0.5, 0.5 };
	double zoom = 1.;
	int from = 0;
	int till = 0;
};

struct Job {
	std::atomic<bool> stop = false;
	std::atomic<int> progress = 0;
};

class Transcoder final {
public:
	explicit Transcoder(const QString &path);

	[[nodiscard]] bool valid() const;
	~Transcoder();
	[[nodiscard]] int length() const;
	void preview(int from, int till, const std::shared_ptr<Job> &job,
		Fn<void(QImage, int)> show);
	[[nodiscard]] Result run(Edit edit, const std::shared_ptr<Job> &job);

private:
	[[nodiscard]] bool readPacket(FFmpeg::Packet &packet);
	[[nodiscard]] QImage toImage(not_null<AVFrame*> frame);
	[[nodiscard]] bool initOutput();
	[[nodiscard]] bool initVideoEncoder();
	[[nodiscard]] bool initAudioEncoder();
	bool encode(
		AVCodecContext *codec,
		AVStream *stream,
		AVFrame *frame);
	void writeVideo(not_null<AVFrame*> frame, const Edit &edit, crl::time time);
	void writeAudio(not_null<AVFrame*> frame);
	void drainAudio();

	FFmpeg::ReadFileWrap _input;
	FFmpeg::FormatPointer _format;
	FFmpeg::CodecPointer _videoDecoder;
	FFmpeg::CodecPointer _audioDecoder;
	FFmpeg::SwscalePointer _toImage;
	FFmpeg::SwscalePointer _toYuv;
	int _videoIndex = -1;
	int _audioIndex = -1;
	int _rotation = 0;

	FFmpeg::WriteBytesWrap _output;
	FFmpeg::FormatPointer _result;
	FFmpeg::CodecPointer _videoEncoder;
	FFmpeg::CodecPointer _audioEncoder;
	FFmpeg::SwresamplePointer _resampler;
	FFmpeg::FramePointer _videoFrame;
	AVStream *_videoStream = nullptr;
	AVStream *_audioStream = nullptr;
	AVAudioFifo *_fifo = nullptr;
	int64_t _audioPts = 0;
	int64_t _origin = 0;
	int64_t _written = 0;
	int64_t _lastFrame = -1;
	Edit _edit;
	crl::time _duration = 0;
	bool _failed = false;
};

Transcoder::Transcoder(const QString &path) {
	_input.file.setFileName(path);
	if (!_input.file.open(QIODevice::ReadOnly)) {
		return;
	}
	_format = FFmpeg::MakeFormatPointer(
		static_cast<void*>(&_input),
		&FFmpeg::ReadFileWrap::Read,
		nullptr,
		&FFmpeg::ReadFileWrap::Seek);
	if (!_format
		|| avformat_find_stream_info(_format.get(), nullptr) < 0) {
		_format = nullptr;
		return;
	}
	_videoIndex = av_find_best_stream(
		_format.get(),
		AVMEDIA_TYPE_VIDEO,
		-1,
		-1,
		nullptr,
		0);
	if (_videoIndex < 0) {
		_format = nullptr;
		return;
	}
	const auto video = _format->streams[_videoIndex];
	_rotation = FFmpeg::ReadRotationFromMetadata(video);
	_origin = (video->start_time != AV_NOPTS_VALUE)
		? FFmpeg::PtsToTime(video->start_time, video->time_base)
		: (_format->start_time != AV_NOPTS_VALUE)
		? _format->start_time / 1000 : 0;
	_videoDecoder = FFmpeg::MakeCodecPointer({
		.parameters = video->codecpar,
		.timeBase = video->time_base,
	});
	_audioIndex = av_find_best_stream(
		_format.get(),
		AVMEDIA_TYPE_AUDIO,
		-1,
		_videoIndex,
		nullptr,
		0);
	if (_audioIndex >= 0) {
		const auto audio = _format->streams[_audioIndex];
		_audioDecoder = FFmpeg::MakeCodecPointer({
			.parameters = audio->codecpar,
			.timeBase = audio->time_base,
		});
		if (!_audioDecoder) {
			_format = nullptr;
		}
	}
}

bool Transcoder::valid() const {
	return _format && _videoDecoder;
}

bool Transcoder::readPacket(FFmpeg::Packet &packet) {
	return av_read_frame(_format.get(), &packet.fields()) >= 0;
}

QImage Transcoder::toImage(not_null<AVFrame*> frame) {
	const auto size = QSize(frame->width, frame->height);
	if (size.isEmpty() || int64(size.width()) * size.height() > 34000000) {
		return {};
	}
	_toImage = FFmpeg::MakeSwscalePointer(
		size,
		frame->format,
		size,
		AV_PIX_FMT_BGRA,
		&_toImage);
	if (!_toImage) {
		return QImage();
	}
	auto image = QImage(size, QImage::Format_ARGB32);
	if (image.isNull()) {
		return {};
	}
	uint8_t *data[AV_NUM_DATA_POINTERS] = { image.bits() };
	int linesize[AV_NUM_DATA_POINTERS] = { int(image.bytesPerLine()) };
	sws_scale(
		_toImage.get(),
		frame->data,
		frame->linesize,
		0,
		frame->height,
		data,
		linesize);
	if (_rotation) {
		image = image.transformed(QTransform().rotate(_rotation));
	}
	return image;
}

Transcoder::~Transcoder() {
	if (_fifo) {
		av_audio_fifo_free(_fifo);
	}
}

int Transcoder::length() const {
	if (!valid()) {
		return 0;
	}
	const auto stream = _format->streams[_videoIndex];
	const auto ms = stream->duration > 0
		? FFmpeg::PtsToTime(stream->duration, stream->time_base)
		: _format->duration / 1000;
	return (ms > 0 && ms < 86400000) ? int(ms) : 0;
}

void Transcoder::preview(
		int from,
		int till,
		const std::shared_ptr<Job> &job,
		Fn<void(QImage, int)> show) {
	if (!valid()) {
		return;
	}
	const auto stream = _format->streams[_videoIndex];
	if (from > 0) {
		av_seek_frame(_format.get(), _videoIndex,
			FFmpeg::TimeToPts(_origin + from, stream->time_base),
			AVSEEK_FLAG_BACKWARD);
		avcodec_flush_buffers(_videoDecoder.get());
	}
	auto frame = FFmpeg::MakeFramePointer();
	auto packet = FFmpeg::Packet();
	auto last = -100;
	const auto start = crl::now();
	while (!job->stop && readPacket(packet)) {
		if (packet.fields().stream_index == _videoIndex
			&& avcodec_send_packet(_videoDecoder.get(), &packet.fields()) >= 0) {
			while (!job->stop && avcodec_receive_frame(
					_videoDecoder.get(), frame.get()) >= 0) {
				if (frame->best_effort_timestamp == AV_NOPTS_VALUE) {
					continue;
				}
				const auto time = int(FFmpeg::PtsToTime(
					frame->best_effort_timestamp,
					stream->time_base) - _origin);
				if (time < from || time - last < 65) {
					continue;
				} else if (till > from && time >= till) {
					return;
				}
				while (till > from && !job->stop
					&& crl::now() - start < time - from) {
					std::this_thread::sleep_for(std::chrono::milliseconds(8));
				}
				if (job->stop) {
					return;
				}
				show(toImage(frame.get()).scaled(
					640, 640, Qt::KeepAspectRatio, Qt::SmoothTransformation), time);
				if (till <= from) {
					return;
				}
				last = time;
			}
		}
		av_packet_unref(&packet.fields());
	}
}

bool Transcoder::initOutput() {
	_result = FFmpeg::MakeWriteFormatPointer(
		static_cast<void*>(&_output),
		nullptr,
		&FFmpeg::WriteBytesWrap::Write,
		&FFmpeg::WriteBytesWrap::Seek,
		"mp4"_q);
	if (!_result || !initVideoEncoder()) {
		return false;
	}
	if (_audioIndex >= 0 && !initAudioEncoder()) {
		return false;
	}
	return avformat_write_header(_result.get(), nullptr) >= 0;
}

bool Transcoder::initVideoEncoder() {
	auto codec = avcodec_find_encoder_by_name("libopenh264");
	if (!codec) {
		codec = avcodec_find_encoder(AV_CODEC_ID_H264);
	}
	if (!codec) {
		return false;
	}
	_videoStream = avformat_new_stream(_result.get(), codec);
	_videoEncoder = FFmpeg::CodecPointer(avcodec_alloc_context3(codec));
	if (!_videoStream || !_videoEncoder) {
		return false;
	}
	_videoEncoder->codec_id = codec->id;
	_videoEncoder->codec_type = AVMEDIA_TYPE_VIDEO;
	_videoEncoder->width = kSide;
	_videoEncoder->height = kSide;
	_videoEncoder->time_base = AVRational{ 1, 1'000'000 };
	_videoEncoder->framerate = AVRational{ 30, 1 };
	_videoEncoder->pix_fmt = AV_PIX_FMT_YUV420P;
	_videoEncoder->bit_rate = kVideoBitRate;
	if (_result->oformat->flags & AVFMT_GLOBALHEADER) {
		_videoEncoder->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
	}
	if (avcodec_open2(_videoEncoder.get(), codec, nullptr) < 0
		|| avcodec_parameters_from_context(
			_videoStream->codecpar,
			_videoEncoder.get()) < 0) {
		return false;
	}
	_videoFrame = FFmpeg::MakeFramePointer();
	_videoFrame->format = AV_PIX_FMT_YUV420P;
	_videoFrame->width = kSide;
	_videoFrame->height = kSide;
	_videoStream->time_base = _videoEncoder->time_base;
	return av_frame_get_buffer(_videoFrame.get(), 0) >= 0;
}

bool Transcoder::initAudioEncoder() {
	const auto codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
	if (!codec) {
		return false;
	}
	_audioStream = avformat_new_stream(_result.get(), codec);
	_audioEncoder = FFmpeg::CodecPointer(avcodec_alloc_context3(codec));
	if (!_audioStream || !_audioEncoder) {
		return false;
	}
	_audioEncoder->sample_fmt = AV_SAMPLE_FMT_FLTP;
	_audioEncoder->bit_rate = kAudioBitRate;
	_audioEncoder->sample_rate = kAudioFrequency;
	_audioEncoder->ch_layout = AV_CHANNEL_LAYOUT_MONO;
	_audioEncoder->time_base = AVRational{ 1, kAudioFrequency };
	if (_result->oformat->flags & AVFMT_GLOBALHEADER) {
		_audioEncoder->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
	}
	if (avcodec_open2(_audioEncoder.get(), codec, nullptr) < 0
		|| avcodec_parameters_from_context(
			_audioStream->codecpar,
			_audioEncoder.get()) < 0) {
		return false;
	}
	_audioStream->time_base = _audioEncoder->time_base;
	_resampler = FFmpeg::MakeSwresamplePointer(
		&_audioDecoder->ch_layout,
		_audioDecoder->sample_fmt,
		_audioDecoder->sample_rate,
		&_audioEncoder->ch_layout,
		_audioEncoder->sample_fmt,
		_audioEncoder->sample_rate);
	_fifo = av_audio_fifo_alloc(
		_audioEncoder->sample_fmt,
		1,
		_audioEncoder->frame_size);
	return _resampler && _fifo;
}

bool Transcoder::encode(
		AVCodecContext *codec,
		AVStream *stream,
		AVFrame *frame) {
	if (avcodec_send_frame(codec, frame) < 0) {
		return false;
	}
	auto packet = FFmpeg::Packet();
	while (avcodec_receive_packet(codec, &packet.fields()) >= 0) {
		av_packet_rescale_ts(
			&packet.fields(),
			codec->time_base,
			stream->time_base);
		packet.fields().stream_index = stream->index;
		if (av_interleaved_write_frame(_result.get(), &packet.fields()) < 0
			|| _output.content.size() > 32 * 1024 * 1024) {
			return false;
		}
		av_packet_unref(&packet.fields());
	}
	return true;
}

void Transcoder::writeVideo(
		not_null<AVFrame*> frame,
		const Edit &edit,
		crl::time time) {
	if (_lastFrame >= 0 && time - _lastFrame < 16) {
		return;
	}
	const auto image = toImage(frame);
	if (image.isNull()) {
		_failed = true;
		return;
	}
	const auto rect = Crop(image.size(), edit.center, edit.zoom);
	const auto square = image.copy(rect).scaled(
		kSide,
		kSide,
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
	_toYuv = FFmpeg::MakeSwscalePointer(
		QSize(kSide, kSide),
		AV_PIX_FMT_BGRA,
		QSize(kSide, kSide),
		AV_PIX_FMT_YUV420P,
		&_toYuv);
	if (!_toYuv || av_frame_make_writable(_videoFrame.get()) < 0) {
		_failed = true;
		return;
	}
	const uint8_t *data[AV_NUM_DATA_POINTERS] = { square.constBits() };
	int linesize[AV_NUM_DATA_POINTERS] = { int(square.bytesPerLine()) };
	sws_scale(
		_toYuv.get(),
		data,
		linesize,
		0,
		kSide,
		_videoFrame->data,
		_videoFrame->linesize);
	_videoFrame->pts = time * 1000;
	_lastFrame = time;
	_duration = std::min<crl::time>(edit.till - edit.from, time + 33);
	_failed = !encode(_videoEncoder.get(), _videoStream, _videoFrame.get());
}

void Transcoder::writeAudio(not_null<AVFrame*> frame) {
	const auto end = int64_t(_edit.till - _edit.from) * 48;
	if (_written >= end || frame->best_effort_timestamp == AV_NOPTS_VALUE) {
		return;
	}
	const auto stream = _format->streams[_audioIndex];
	const auto start = (FFmpeg::PtsToTime(
		frame->best_effort_timestamp,
		stream->time_base) - _origin - _edit.from) * 48;
	const auto count = swr_get_out_samples(_resampler.get(), frame->nb_samples);
	if (count <= 0 || count > 10 * kAudioFrequency) {
		_failed = true;
		return;
	}
	auto buffer = std::vector<float>(count);
	uint8_t *out[] = { reinterpret_cast<uint8_t*>(buffer.data()) };
	const auto converted = swr_convert(
		_resampler.get(),
		out,
		count,
		(const uint8_t**)frame->extended_data,
		frame->nb_samples);
	if (converted <= 0) {
		_failed = converted < 0;
		return;
	}
	const auto append = [&](float *samples, int size) {
		void *write[] = { samples };
		if (av_audio_fifo_write(_fifo, write, size) != size) {
			_failed = true;
			return;
		}
		_written += size;
		drainAudio();
	};
	if (start > _written + 96) {
		auto zeros = std::vector<float>(4096);
		while (!_failed && _written < std::min<int64_t>(start, end)) {
			append(zeros.data(), int(std::min<int64_t>(
				4096, std::min<int64_t>(start, end) - _written)));
		}
	}
	const auto skip = int(std::clamp<int64_t>(_written - start, 0, converted));
	const auto take = int(std::min<int64_t>(converted - skip, end - _written));
	if (take > 0 && !_failed) {
		append(buffer.data() + skip, take);
	}
}

void Transcoder::drainAudio() {
	const auto size = _audioEncoder->frame_size;
	while (!_failed && av_audio_fifo_size(_fifo) >= size) {
		auto frame = FFmpeg::MakeFramePointer();
		frame->nb_samples = size;
		frame->format = _audioEncoder->sample_fmt;
		frame->sample_rate = _audioEncoder->sample_rate;
		av_channel_layout_copy(&frame->ch_layout, &_audioEncoder->ch_layout);
		if (av_frame_get_buffer(frame.get(), 0) < 0
			|| av_audio_fifo_read(_fifo, (void**)frame->data, size) != size) {
			_failed = true;
			return;
		}
		frame->pts = _audioPts;
		_audioPts += size;
		_failed = !encode(_audioEncoder.get(), _audioStream, frame.get());
	}
}

Result Transcoder::run(Edit edit, const std::shared_ptr<Job> &job) {
	_edit = edit;
	if (!ValidSlice(edit.from, edit.till, length()) || !initOutput()) {
		return {};
	}
	const auto video = _format->streams[_videoIndex];
	if (edit.from > 0) {
		av_seek_frame(_format.get(), _videoIndex,
			FFmpeg::TimeToPts(_origin + edit.from, video->time_base),
			AVSEEK_FLAG_BACKWARD);
		avcodec_flush_buffers(_videoDecoder.get());
		if (_audioDecoder) {
			avcodec_flush_buffers(_audioDecoder.get());
		}
	}
	auto frame = FFmpeg::MakeFramePointer();
	auto packet = FFmpeg::Packet();
	auto finished = false;
	const auto feed = [&](int index, AVPacket *pkt) {
		const auto decoder = (index == _videoIndex)
			? _videoDecoder.get() : _audioDecoder.get();
		if (avcodec_send_packet(decoder, pkt) < 0) {
			_failed = true;
			return;
		}
		while (!_failed && !job->stop
				&& avcodec_receive_frame(decoder, frame.get()) >= 0) {
			if (index == _audioIndex) {
				writeAudio(frame.get());
				continue;
			}
			const auto pts = frame->best_effort_timestamp;
			if (pts == AV_NOPTS_VALUE) {
				continue;
			}
			const auto time = FFmpeg::PtsToTime(pts, video->time_base) - _origin;
			if (time >= edit.till) {
				finished = true;
				return;
			} else if (time >= edit.from) {
				writeVideo(frame.get(), edit, time - edit.from);
				job->progress = int(100 * (time - edit.from) / (edit.till - edit.from));
			}
		}
	};
	while (!_failed && !finished && !job->stop && readPacket(packet)) {
		const auto index = packet.fields().stream_index;
		if (index == _videoIndex || index == _audioIndex) {
			feed(index, &packet.fields());
		}
		av_packet_unref(&packet.fields());
	}
	if (!finished && !_failed && !job->stop) {
		feed(_videoIndex, nullptr);
		if (_audioDecoder) {
			feed(_audioIndex, nullptr);
		}
	}
	if (_failed || job->stop || !_duration
		|| !encode(_videoEncoder.get(), _videoStream, nullptr)) {
		return {};
	}
	if (_audioEncoder) {
		if (const auto rest = av_audio_fifo_size(_fifo)) {
			auto padding = std::vector<float>(_audioEncoder->frame_size - rest);
			void *silence[] = { padding.data() };
			av_audio_fifo_write(_fifo, silence, int(padding.size()));
			drainAudio();
		}
		if (_failed || !encode(_audioEncoder.get(), _audioStream, nullptr)) {
			return {};
		}
	}
	if (av_write_trailer(_result.get()) < 0) {
		return {};
	}
	_result = nullptr;
	return { std::move(_output.content), _duration };
}

}

void Editor(
		not_null<Ui::GenericBox*> box,
		QString path,
		Fn<void(Result)> ready) {
	struct State {
		Edit edit;
		QImage frame;
		std::optional<QPointF> drag;
		std::shared_ptr<Job> job;
		int length = 0;
		int position = 0;
		::Editor::VideoTimeline *timeline = nullptr;
		bool scrubbing = false;
		bool busy = false;
		bool playing = false;
	};
	const auto state = box->lifetime().make_state<State>();
	const auto cancel = [=] {
		if (state->job) {
			state->job->stop = true;
		}
	};
	box->boxClosing() | rpl::on_next(cancel, box->lifetime());
	box->lifetime().add(cancel);
	box->setTitle(tr::ayu_SendRound());
	box->setWidth(st::boxWideWidth);
	const auto guard = QPointer<Ui::GenericBox>(box.get());
	const auto area = box->addRow(object_ptr<Ui::FixedHeightWidget>(
		box, style::ConvertScale(234)));
	const auto strip = box->addRow(object_ptr<Ui::FixedHeightWidget>(
		box, style::ConvertScale(64)));
	strip->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(strip);
		auto hq = PainterHighQualityEnabler(p);
		const auto radius = style::ConvertScale(12);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(22, 27, 35));
		p.drawRoundedRect(strip->rect(), radius, radius);
	}, strip->lifetime());
	const auto actions = box->addRow(object_ptr<Ui::FixedHeightWidget>(
		box, style::ConvertScale(44)));
	const auto play = UiTools::Play(actions, tr::ayu_PlayToggle(tr::now),
		[=] { return state->playing; });
	const auto smaller = UiTools::Icon(actions, tr::ayu_ToolZoomOut(tr::now), st::menuIconZoomOut);
	const auto larger = UiTools::Icon(actions, tr::ayu_ToolZoomIn(tr::now), st::menuIconZoomIn);
	const auto reset = Ui::CreateChild<Ui::LinkButton>(
		actions, tr::ayu_RoundReset(tr::now));
	const auto clock = Ui::CreateChild<Ui::FlatLabel>(actions, st::boxLabel);
	const auto layout = [=] {
		const auto side = play->width();
		const auto top = (actions->height() - side) / 2;
		play->moveToLeft(0, top);
		smaller->moveToRight(side, top);
		larger->moveToRight(0, top);
		reset->moveToRight(side * 2 + style::ConvertScale(8),
			(actions->height() - reset->height()) / 2);
		const auto left = side + style::ConvertScale(10);
		const auto available = actions->width() - left - 2 * side
			- reset->width() - style::ConvertScale(20);
		clock->setVisible(available >= style::ConvertScale(72));
		clock->resizeToNaturalWidth(std::max(available, 1));
		clock->moveToLeft(left, (actions->height() - clock->height()) / 2);
	};
	actions->widthValue() | rpl::on_next(layout, actions->lifetime());
	const auto status = box->addRow(object_ptr<Ui::FlatLabel>(
		box, tr::ayu_RoundLoading(), st::boxDividerLabel));
	const auto silent = box->addRow(object_ptr<Ui::Checkbox>(
		box, tr::ayu_RoundQuietNotify(), false));
	const auto editing = [=](bool enabled) {
		actions->setEnabled(enabled);
		strip->setEnabled(enabled);
		silent->setEnabled(enabled);
	};
	editing(false);
	const auto refresh = [=] {
		clock->setText(UiTools::Time(state->position)
			+ u" / "_q + UiTools::Time(state->length));
		layout();
		if (state->timeline) {
			state->timeline->setPlaybackPosition(state->position);
		}
		const auto length = state->edit.till - state->edit.from;
		status->setText(tr::ayu_RoundSelection(tr::now) + u"  "_q
			+ UiTools::Time(state->edit.from) + u" – "_q + UiTools::Time(state->edit.till)
			+ u"   ·   "_q + UiTools::Time(length) + u"\n"_q
			+ tr::ayu_RoundDrag(tr::now));
		play->update();
		area->update();
	};

	const auto restart = [=] {
		if (state->job) {
			state->job->stop = true;
		}
		return state->job = std::make_shared<Job>();
	};
	const auto showFrame = box->lifetime().make_state<Fn<void(int, bool)>>();
	*showFrame = [=](int start, bool run) {
		if (state->busy) {
			return;
		}
		const auto job = restart();
		const auto end = run ? state->edit.till : start;
		state->playing = run;
		const auto present = [=](QImage frame, int when) {
			if (guard && !job->stop) {
				state->frame = frame;
				state->position = when;
				refresh();
			}
		};
		const auto finish = [=](int length) {
			if (!guard || job->stop) {
				return;
			}
			if (!length || state->frame.isNull()) {
				status->setText(tr::ayu_RoundFailed(tr::now));
				return;
			}
			if (!state->length) {
				state->length = length;
				state->edit.till = std::min(length, kLimit);
				const auto timeline = Ui::CreateChild<::Editor::VideoTimeline>(
					strip, ::Editor::VideoTimelineDescriptor{
						.path = path,
						.preview = state->frame,
						.dimensions = state->frame.size(),
						.duration = length,
						.maxDuration = kLimit,
						.minDuration = 100,
						.till = state->edit.till,
						.trimOnly = true,
					});
				state->timeline = timeline;
				strip->widthValue() | rpl::on_next([=](int width) {
					const auto margin = style::ConvertScale(14);
					timeline->resizeToWidth(std::max(1, width - 2 * margin));
					timeline->moveToLeft(margin, (strip->height() - timeline->height()) / 2);
				}, timeline->lifetime());
				const auto seek = [=](crl::time when) {
					if (state->busy) {
						return;
					}
					state->playing = false;
					state->edit.from = int(timeline->from());
					state->edit.till = int(timeline->till());
					state->position = int(std::clamp<crl::time>(when,
						timeline->from(), std::max(timeline->from(), timeline->till() - 70)));
					refresh();
					if (!state->scrubbing) {
						(*showFrame)(state->position, false);
					}
				};
				timeline->trimChanges() | rpl::on_next(seek, timeline->lifetime());
				timeline->coverChanges() | rpl::on_next(seek, timeline->lifetime());
				timeline->draggingChanges() | rpl::on_next([=](bool active) {
					state->scrubbing = active;
					if (active) {
						cancel();
						state->playing = false;
					} else if (!state->busy) {
						(*showFrame)(state->position, false);
					}
				}, timeline->lifetime());
				timeline->show();
				editing(true);
			}
			state->playing = false;
			refresh();
		};
		crl::async([=] {
			auto reader = Transcoder(path);
			const auto duration = reader.length();
			reader.preview(start, end, job, [=](QImage frame, int when) {
				crl::on_main([=] { present(frame, when); });
			});
			crl::on_main([=] { finish(duration); });
		});
	};
	const auto imageRect = [=] {
		const auto size = state->frame.size().scaled(area->size(), Qt::KeepAspectRatio);
		return QRect((area->width() - size.width()) / 2,
			(area->height() - size.height()) / 2, size.width(), size.height());
	};
	const auto zoom = [=](double delta) {
		state->edit.zoom = std::clamp(state->edit.zoom + delta, 0.3, 1.);
		area->update();
	};
	area->setCursor(Qt::SizeAllCursor);
	area->paintRequest() | rpl::on_next([=] {
		if (state->frame.isNull()) {
			return;
		}
		auto p = QPainter(area);
		auto hq = PainterHighQualityEnabler(p);
		const auto r = imageRect();
		const auto crop = Crop(r.size(), state->edit.center, state->edit.zoom)
			.translated(r.topLeft());
		auto mask = QPainterPath();
		const auto radius = style::ConvertScale(12);
		mask.addRoundedRect(r, radius, radius);
		p.setClipPath(mask);
		p.drawImage(r, state->frame);
		auto shade = QPainterPath();
		shade.addRect(r);
		shade.addEllipse(crop);
		p.fillPath(shade, QColor(0, 0, 0, 150));
		p.setPen(QPen(Qt::white, st::lineWidth * 2));
		p.drawEllipse(crop);
	}, area->lifetime());
	area->events() | rpl::on_next([=](not_null<QEvent*> event) {
		if (state->busy || state->frame.isNull()) {
			return;
		}
		if (event->type() == QEvent::Wheel) {
			zoom(static_cast<QWheelEvent*>(event.get())->angleDelta().y() > 0
				? -0.05 : 0.05);
		} else if (event->type() == QEvent::MouseButtonPress) {
			state->drag = static_cast<QMouseEvent*>(event.get())->position();
		} else if (event->type() == QEvent::MouseButtonRelease) {
			state->drag.reset();
		} else if (event->type() == QEvent::MouseMove && state->drag) {
			const auto now = static_cast<QMouseEvent*>(event.get())->position();
			const auto delta = now - *state->drag;
			state->drag = now;
			const auto r = imageRect();
			const auto size = r.size();
			auto &c = state->edit.center;
			c += QPointF(delta.x() / std::max(1, r.width()),
				delta.y() / std::max(1, r.height()));
			const auto clamped = QRectF(Crop(size, c, state->edit.zoom)).center();
			c = QPointF(clamped.x() / std::max(1, r.width()),
				clamped.y() / std::max(1, r.height()));
			area->update();
		}
	}, area->lifetime());
	play->setClickedCallback([=] {
		if (state->busy || !state->length) {
			return;
		}
		if (state->playing) {
			cancel();
			state->playing = false;
			refresh();
		} else {
			const auto current = state->position;
			const auto start = (current >= state->edit.from && current + 125 < state->edit.till)
				? current
				: state->edit.from;
			(*showFrame)(start, true);
		}
	});
	reset->setClickedCallback([=] {
		if (!state->busy && state->timeline) {
			state->edit = Edit{ .till = std::min(state->length, kLimit) };
			state->timeline->setTrim(0, state->edit.till);
			(*showFrame)(0, false);
		}
	});
	smaller->setClickedCallback([=] { zoom(0.1); });
	larger->setClickedCallback([=] { zoom(-0.1); });
	const auto timer = new QTimer(area);
	QObject::connect(timer, &QTimer::timeout, timer, [=] {
		status->setText(tr::ayu_RoundLoading(tr::now)
			+ u" "_q + QString::number(state->job->progress.load()) + u"%"_q);
	});
	box->addButton(tr::lng_send_button(), [=] {
		if (state->timeline) {
			state->timeline->commitPendingEdit();
		}
		const auto edit = state->edit;
		if (state->busy || state->frame.isNull()
			|| !ValidSlice(edit.from, edit.till, state->length)) {
			return;
		}
		state->busy = true;
		state->playing = false;
		editing(false);
		const auto quiet = silent->checked();
		const auto job = restart();
		timer->start(120);
		const auto finish = [=](Result result) {
			if (!guard || job->stop) {
				return;
			}
			timer->stop();
			if (result.content.isEmpty()) {
				state->busy = false;
				editing(true);
				refresh();
				status->setText(tr::ayu_RoundFailed(tr::now));
				return;
			}
			result.silent = quiet;
			guard->closeBox();
			ready(std::move(result));
		};
		crl::async([=] {
			const auto result = Transcoder(path).run(edit, job);
			crl::on_main([=] { finish(result); });
		});
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	(*showFrame)(0, false);
}

}
