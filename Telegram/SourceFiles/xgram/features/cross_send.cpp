#include "xgram/features/cross_send.h"
#include "xgram/features/transfer_rules.h"
#include "api/api_common.h"
#include "apiwrap.h"
#include "ayu/ayu_settings.h"
#include "boxes/peer_list_controllers.h"
#include "chat_helpers/compose/compose_show.h"
#include "core/application.h"
#include "data/data_chat_participant_status.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_file_origin.h"
#include "data/data_forum_topic.h"
#include "data/data_media_types.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_helpers.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "storage/localimageloader.h"
#include "storage/storage_media_prepare.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/image/image.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_utilities.h"
#include "ui/userpic_view.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/padding_wrap.h"
#include "styles/style_boxes.h"
#include <QtCore/QFileInfo>
#include <QtCore/QFile>
#include <QtCore/QBuffer>
#include <QtCore/QTimer>
#include <QtGui/QPainter>

namespace XGram::Transfer {
namespace {

constexpr auto kBytes = 256 * 1024 * 1024;

struct Part {
	FullMsgId id;
	MessageGroupId group;
	TextWithTags text;
	ChatRestriction right = ChatRestriction::SendOther;
	QString name;
	QString path;
	QByteArray bytes;
	QImage image;
	crl::time duration = 0;
	uint64 mediaId = 0;
	bool spoiler = false;
	std::shared_ptr<Data::PhotoMedia> photo;
	std::shared_ptr<Data::DocumentMedia> document;
};

struct Operation {
	base::weak_ptr<Main::Session> source;
	base::weak_ptr<Main::Session> target;
	base::weak_ptr<Data::Thread> thread;
	MessageIdsList ids;
	std::vector<Part> parts;
	std::vector<Ui::PreparedList> lists;
	Mode mode = Mode::Blocked;
	Submission submission;
	bool plainMentions = false;
	qint64 totalBytes = 0;
};

using Task = std::shared_ptr<Operation>;

bool Allowed(HistoryItem *item) {
	return item && item->isRegular() && !item->isService()
		&& !item->isScheduled() && !item->isDeleted() && !item->ttlDestroyAt()
		&& !item->isAyuNoForwards()
		&& !item->history()->peer->isAyuNoForwards()
		&& item->allowsForward()
		&& (!item->media()
			|| (!item->media()->ttlSeconds() && !item->media()->invoice()));
}

bool Valid(const Task &task) {
	const auto thread = task->thread.get();
	if (!thread || !task->source || !task->target
		|| !AyuSettings::getInstance().crossAccountSending()
		|| &thread->session() != task->target.get()
		|| thread->peer()->starsPerMessageChecked() != 0
		|| thread->peer()->slowmodeSecondsLeft()
		|| task->source->isTestMode() != task->target->isTestMode()) {
		return false;
	}
	return ranges::all_of(task->ids, [&](FullMsgId id) {
		return Allowed(task->source->data().message(id));
	});
}

HistoryItemsList Resolve(const Task &task) {
	auto result = HistoryItemsList();
	for (const auto id : task->ids) {
		const auto item = task->target->data().message(id);
		const auto original = task->source->data().message(id);
		if (!Allowed(item) || !Allowed(original)
			|| !original->history()->peer->isChannel()
			|| !item->history()->peer->isChannel()
			|| item->date() != original->date()
			|| item->originalText().text != original->originalText().text) {
			return {};
		}
		result.push_back(item);
	}
	return result;
}

bool Collect(const Task &task) {
	for (const auto id : task->ids) {
		const auto item = task->source->data().message(id);
		if (!Allowed(item)) {
			return false;
		}
		auto text = item->originalText();
		if (text.entities.removeIf([](const EntityInText &entity) {
				return entity.type() == EntityType::MentionName;
			})) {
			task->plainMentions = true;
		}
		auto part = Part{
			.id = id,
			.group = item->groupId(),
			.text = { text.text, TextUtilities::ConvertEntitiesToTextTags(text.entities) },
		};
		const auto media = item->media();
		if (!media || media->webpage()) {
			if (part.group || text.text.trimmed().isEmpty()) {
				return false;
			}
		} else if (const auto photo = media->photo()) {
			part.mediaId = photo->id;
			part.spoiler = media->hasSpoiler();
			part.right = ChatRestriction::SendPhotos;
			part.photo = photo->createMediaView();
			part.photo->wanted(Data::PhotoSize::Large, id);
		} else if (const auto doc = media->document()) {
			part.mediaId = doc->id;
			part.spoiler = media->hasSpoiler();
			part.right = doc->isVideoMessage() ? ChatRestriction::SendVideoMessages
				: doc->isVoiceMessage() ? ChatRestriction::SendVoiceMessages
				: doc->sticker() ? ChatRestriction::SendStickers
				: doc->isVideoFile() ? ChatRestriction::SendVideos
				: doc->isSong() ? ChatRestriction::SendMusic
				: ChatRestriction::SendFiles;
			part.duration = doc->duration();
			part.name = QFileInfo(doc->filename()).fileName();
			task->totalBytes += doc->size;
			if (doc->size <= 0 || task->totalBytes > kBytes) {
				return false;
			}
			part.document = doc->createMediaView();
			if (!part.document->loaded() && doc->saveToCache() && !doc->loading()) {
				doc->save(id, QString());
			}
			if ((part.right == ChatRestriction::SendVoiceMessages
				|| part.right == ChatRestriction::SendVideoMessages)
				&& (!text.text.isEmpty() || part.group || part.duration <= 0)) {
				return false;
			}
		} else {
			return false;
		}
		if (!Data::CanSend(task->thread.get(), part.right)) {
			return false;
		}
		task->parts.push_back(std::move(part));
	}
	return true;
}

bool Loaded(const Task &task) {
	for (auto &part : task->parts) {
		if (part.photo) {
			const auto image = part.photo->image(Data::PhotoSize::Large);
			if (!image || !part.photo->loaded()) {
				return false;
			}
			part.bytes = part.photo->imageBytes(Data::PhotoSize::Large);
			if (part.bytes.isEmpty()) {
				part.image = image->original();
			}
		} else if (part.document) {
			if (!part.document->loaded()) {
				return false;
			}
			part.bytes = part.document->bytes();
			if (part.bytes.isEmpty()) {
				part.path = part.document->owner()->filepath();
			}
		}
	}
	return true;
}

bool PrepareCopies(std::vector<Part> &parts, std::vector<Ui::PreparedList> &lists) {
	auto remaining = qint64(kBytes);
	for (auto &part : parts) {
		auto &list = lists.emplace_back();
		if (part.right == ChatRestriction::SendOther) {
			continue;
		}
		if (!part.path.isEmpty()) {
			auto file = QFile(part.path);
			if (!file.open(QIODevice::ReadOnly) || file.size() > remaining) {
				return false;
			}
			part.bytes = file.read(remaining + 1);
			if (part.bytes.size() != file.size()) {
				return false;
			}
		} else if (!part.image.isNull()) {
			auto buffer = QBuffer(&part.bytes);
			if (!buffer.open(QIODevice::WriteOnly)
				|| !part.image.save(&buffer, "JPEG", 92)) {
				return false;
			}
		}
		if (part.bytes.isEmpty() || (remaining -= part.bytes.size()) < 0) {
			return false;
		}
		auto &entry = list.files.emplace_back(QString());
		entry.content = part.bytes;
		entry.displayName = part.name;
		entry.caption = part.text;
		entry.size = entry.content.size();
		entry.spoiler = part.spoiler;
		Storage::PrepareDetails(entry, st::sendMediaPreviewSize, 2560);
		if (!entry.information
			|| (part.right == ChatRestriction::SendPhotos
				&& entry.type != Ui::PreparedFile::Type::Photo)
			|| (part.right == ChatRestriction::SendVideos
				&& entry.type != Ui::PreparedFile::Type::Video)) {
			return false;
		}
	}
	return true;
}

class TextTask final : public ::Task {
public:
	explicit TextTask(Fn<void()> callback) : _callback(std::move(callback)) {
	}

	void process() override {
	}

	void finish() override {
		_callback();
	}

private:
	Fn<void()> _callback;
};

bool Queue(const Task &task) {
	if (!Valid(task) || task->submission.submitted()) {
		return false;
	}
	const auto thread = task->thread.get();
	auto action = Api::SendAction(thread);
	action.clearDraft = false;
	const auto api = &task->target->api();
	if (task->mode == Mode::Forward) {
		auto resolved = Resolve(task);
		if (resolved.empty() || GetErrorForSending(thread, {
				.topicRootId = thread->topicRootId(),
				.forward = &resolved,
				.messagesCount = int(resolved.size()),
			})) {
			return false;
		}
		if (!task->submission.confirm(true)) {
			return false;
		}
		api->forwardMessages({ .items = std::move(resolved) }, action);
		return true;
	}
	if (task->mode != Mode::Copy || task->lists.size() != task->ids.size()
		|| GetErrorForSending(thread, {
			.topicRootId = thread->topicRootId(),
			.messagesCount = int(task->ids.size()),
		})) {
		return false;
	}
	for (const auto &part : task->parts) {
		const auto source = task->source->data().message(part.id);
		const auto media = source ? source->media() : nullptr;
		if (!source || !Data::CanSend(thread, part.right)
			|| source->originalText().text != part.text.text
			|| (part.mediaId && (!media
				|| (media->photo() ? media->photo()->id
					: media->document() ? media->document()->id : 0) != part.mediaId))) {
			return false;
		}
	}
	if (!task->submission.confirm(true)) {
		return false;
	}
	auto pendingFiles = false;
	for (auto i = 0; i < int(task->parts.size());) {
		const auto &part = task->parts[i];
		const auto j = i++;
		if (part.right == ChatRestriction::SendOther) {
			const auto send = [task, j] {
				if (!Valid(task) || !Data::CanSend(task->thread.get(), ChatRestriction::SendOther)) {
					return;
				}
				auto action = Api::SendAction(task->thread.get());
				action.clearDraft = false;
				auto message = Api::MessageToSend(action);
				message.textWithTags = task->parts[j].text;
				task->target->api().sendMessage(std::move(message));
			};
			if (pendingFiles) {
				api->fileLoader()->addTask(std::make_unique<TextTask>(send));
			} else {
				send();
			}
			continue;
		}
		pendingFiles = true;
		if (part.right == ChatRestriction::SendVoiceMessages
				|| part.right == ChatRestriction::SendVideoMessages) {
			api->sendVoiceMessage(part.bytes, {}, part.duration,
				part.right == ChatRestriction::SendVideoMessages, nullptr, action);
			continue;
		}
		auto list = std::move(task->lists[j]);
		while (part.group && i < int(task->parts.size())
			&& !task->lists[i].files.empty()
			&& task->parts[i].group == part.group) {
			list.files.push_back(std::move(task->lists[i++].files.front()));
		}
		const auto album = (list.files.size() > 1)
			? std::make_shared<SendingAlbum>() : nullptr;
		const auto compress = part.right == ChatRestriction::SendPhotos
			|| part.right == ChatRestriction::SendVideos;
		api->sendFiles(std::move(list),
			compress ? SendMediaType::Photo : SendMediaType::File, album, action);
	}
	return true;
}

void Confirm(
		not_null<Ui::GenericBox*> box,
		Task task,
		Fn<void()> complete) {
	if (!Valid(task)) {
		box->addRow(object_ptr<Ui::FlatLabel>(
			box, tr::ayu_CrossBlocked(), st::boxLabel));
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
		return;
	}
	const auto show = QPointer<Ui::GenericBox>(box.get());
	const auto thread = task->thread.get();
	const auto topic = thread->asTopic();
	const auto name = thread->peer()->isSelf()
		? tr::lng_saved_messages(tr::now) : thread->peer()->name();
	box->setTitle(tr::ayu_CrossSend());
	box->addRow(object_ptr<Ui::FlatLabel>(box,
		task->target->user()->name() + u"  →  "_q + name
		+ (topic ? u"  /  "_q + topic->title() : QString())
		+ u"  ·  "_q + QString::number(task->ids.size()), st::boxLabel));
	const auto status = box->addRow(object_ptr<Ui::FlatLabel>(
		box, tr::ayu_CrossPreparing(), st::boxLabel));
	const auto timer = new QTimer(box);
	const auto deadline = crl::now() + 30000;
	const auto direct = [=] {
		if (!Valid(task)) {
			return false;
		}
		return Resolve(task).size() == task->ids.size();
	};
	const auto display = [=](bool ok) {
		if (!show) {
			return;
		}
		timer->stop();
		if (!ok || !Valid(task)) {
			status->setText(tr::ayu_CrossBlocked(tr::now));
			return;
		}
		const auto forward = task->mode == Mode::Forward;
		status->setText(forward
			? tr::ayu_CrossOriginal(tr::now)
			: tr::ayu_CrossCopyInfo(tr::now) + (task->plainMentions
				? u"\n"_q + tr::ayu_CrossMentions(tr::now) : QString()));
		for (auto i = 0; i != std::min(int(task->ids.size()), 5); ++i) {
			const auto item = task->source->data().message(task->ids[i]);
			const auto media = item->media();
			const auto text = item->originalText();
			const auto spoiler = ranges::any_of(text.entities, [](const EntityInText &e) {
				return e.type() == EntityType::Spoiler;
			});
			auto label = spoiler ? QStringLiteral("••••••")
				: text.text.simplified().left(96);
			if (media && media->document()) {
				label = media->document()->filename() + u"  "_q + label;
			}
			if (label.trimmed().isEmpty()) {
				label = tr::ayu_CrossMedia(tr::now);
			}
			if (!forward && media && !media->hasSpoiler()
				&& !task->lists[i].files.empty()) {
				const auto &preview = task->lists[i].files.front().preview;
				if (!preview.isNull()) {
					const auto size = style::ConvertScale(64);
					const auto thumb = preview.scaled(
						size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
					const auto row = show->addRow(
						object_ptr<Ui::FixedHeightWidget>(show.data(), thumb.height()));
					row->paintRequest() | rpl::on_next([=] {
						auto p = QPainter(row);
						p.drawImage(0, 0, thumb);
					}, row->lifetime());
				}
			}
			show->addRow(object_ptr<Ui::FlatLabel>(
				show.data(), label, st::boxLabel));
		}
		show->addButton(forward ? tr::lng_send_button() : tr::ayu_CrossCopy(), [=] {
			if (!Queue(task)) {
				status->setText(tr::ayu_CrossBlocked(tr::now));
				return;
			}
			show->closeBox();
			complete();
		});
	};
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	const auto canResolve = ranges::all_of(task->ids, [&](FullMsgId id) {
		const auto peer = task->target->data().peerLoaded(id.peer);
		return peer && peer->isChannel();
	});
	if (canResolve) {
		for (const auto id : task->ids) {
			if (!task->target->data().message(id)) {
				task->target->api().requestMessageData(
					task->target->data().peerLoaded(id.peer), id.msg, [] {});
			}
		}
	}
	const auto waitUntil = crl::now() + (canResolve ? 3500 : 0);
	QObject::connect(timer, &QTimer::timeout, timer, [=] {
		if (!Valid(task) || crl::now() >= deadline) {
			display(false);
			return;
		}
		if (task->mode == Mode::Blocked) {
			const auto same = canResolve && direct();
			if (!same && crl::now() < waitUntil) {
				return;
			}
			task->mode = Pick(true, canResolve, same);
			if (task->mode == Mode::Forward) {
				display(true);
				return;
			} else if (!Collect(task)) {
				display(false);
				return;
			}
		}
		if (!Loaded(task)) {
			return;
		}
		timer->stop();
		for (auto &part : task->parts) {
			part.photo.reset();
			part.document.reset();
		}
		auto snapshot = task->parts;
		const auto finished = [=](std::vector<Ui::PreparedList> lists) {
			if (show) {
				task->lists = std::move(lists);
				display(!task->lists.empty());
			}
		};
		crl::async([snapshot = std::move(snapshot), finished]() mutable {
			auto lists = std::vector<Ui::PreparedList>();
			if (!PrepareCopies(snapshot, lists)) {
				lists.clear();
			}
			crl::on_main([finished, lists = std::move(lists)]() mutable {
				finished(std::move(lists));
			});
		});
	});
	timer->start(125);
}

void Choose(
		std::shared_ptr<ChatHelpers::Show> show,
		not_null<Main::Session*> target,
		MessageIdsList ids,
		Fn<void()> done) {
	const auto source = base::make_weak(&show->session());
	const auto to = base::make_weak(target);
	const auto recipient = std::make_shared<QPointer<PeerListBox>>();
	auto controller = std::make_unique<ChooseRecipientBoxController>(
		target,
		[=](not_null<Data::Thread*> thread) {
			if (!to || !source || &thread->session() != to.get()) {
				return;
			}
			const auto task = std::make_shared<Operation>();
			task->source = source;
			task->target = to;
			task->thread = base::make_weak(thread);
			task->ids = ids;
			const auto complete = [=] {
				if (*recipient) {
					(*recipient)->closeBox();
				}
				done();
			};
			show->showBox(Box(Confirm, task, Fn<void()>(complete)));
		});
	auto box = Box<PeerListBox>(std::move(controller), [=](not_null<PeerListBox*> box) {
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	});
	*recipient = box.data();
	target->account().sessionChanges() | rpl::on_next([=] {
		if (*recipient) {
			(*recipient)->closeBox();
		}
	}, box->lifetime());
	show->showBox(std::move(box));
}

}

bool Available(not_null<Main::Session*> source) {
	if (!AyuSettings::getInstance().crossAccountSending()) {
		return false;
	}
	for (const auto account : Core::App().domain().orderedAccounts()) {
		if (account->sessionExists() && &account->session() != source.get()
			&& account->session().isTestMode() == source->isTestMode()) {
			return true;
		}
	}
	return false;
}

void AddAccounts(
		not_null<Ui::PopupMenu*> menu,
		Fn<bool()> allowed,
		std::shared_ptr<ChatHelpers::Show> show,
		MessageIdsList ids,
		Fn<void()> done) {
	const auto source = base::make_weak(&show->session());
	if (!Available(source.get())) {
		return;
	}
	for (const auto account : Core::App().domain().orderedAccounts()) {
		if (!account->sessionExists() || &account->session() == source.get()
			|| account->session().isTestMode() != source->isTestMode()) {
			continue;
		}
		const auto target = base::make_weak(&account->session());
		const auto action = menu->addAction(
			tr::ayu_CrossSendAs(tr::now) + u"  ·  "_q + target->user()->name(),
			[=] {
				if (target && source && allowed() && Available(source.get())) {
					Choose(show, target.get(), ids, done);
				}
			});
		const auto avatar = Ui::CreateChild<Ui::RpWidget>(action.get());
		avatar->setAttribute(Qt::WA_TransparentForMouseEvents);
		const auto side = style::ConvertScale(24);
		avatar->resize(side, side);
		action->sizeValue() | rpl::on_next([=](QSize size) {
			avatar->moveToLeft(style::ConvertScale(12), (size.height() - side) / 2);
		}, avatar->lifetime());
		const auto view = avatar->lifetime().make_state<Ui::PeerUserpicView>();
		avatar->paintRequest() | rpl::on_next([=] {
			if (target) {
				auto painter = QPainter(avatar);
				target->user()->paintUserpic(painter, *view, 0, 0, side);
			}
		}, avatar->lifetime());
		avatar->show();
	}
}

}
