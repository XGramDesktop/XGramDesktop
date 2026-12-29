#include "xgram/ui/chat_tools.h"
#include "xgram/features/message_tools.h"
#include "ayu/ayu_settings.h"
#include "chat_helpers/compose/compose_show.h"
#include "data/data_premium_limits.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include <QtCore/QMimeData>
#include <QtCore/QPointer>
#include <QtGui/QShortcut>
#include <QtGui/QTextDocument>

namespace XGram::Tools {
namespace {

using Show = std::shared_ptr<ChatHelpers::Show>;
using BoxPtr = not_null<Ui::GenericBox*>;

struct Draft {
	QPointer<Ui::InputField> field;
	base::weak_ptr<Window::SessionController> window;
	Dialogs::Key chat;
	int revision = 0;
	int position = 0;
	int anchor = 0;

	bool insert(const QString &text) const {
		if (!field || !window || window->activeChatCurrent() != chat
			|| !field->isEnabled() || field->isHidden()) {
			return false;
		}
		auto cursor = field->textCursor();
		if (cursor.document()->revision() != revision
			|| position > cursor.document()->characterCount() - 1
			|| anchor > cursor.document()->characterCount() - 1) {
			return false;
		}
		cursor.setPosition(anchor);
		cursor.setPosition(position, QTextCursor::KeepAnchor);
		cursor.insertText(text);
		field->setTextCursor(cursor);
		field->setFocusFast();
		return true;
	}
};

Draft Capture(const Show &show, not_null<Ui::InputField*> field) {
	const auto window = show->resolveWindow();
	const auto cursor = field->textCursor();
	return {
		.field = field.get(),
		.window = base::make_weak(window),
		.chat = window ? window->activeChatCurrent() : Dialogs::Key(),
		.revision = cursor.document()->revision(),
		.position = cursor.position(),
		.anchor = cursor.anchor(),
	};
}

void EditReply(Show show, int index, Fn<void()> refresh) {
	const auto session = base::make_weak(&show->session());
	const auto &list = session->settings().quickReplies();
	if (index < 0 && list.size() >= kMaxTemplates) {
		show->showToast(tr::ayu_QuickLimit(tr::now));
		return;
	}
	const auto previous = list.value(index);
	show->showBox(Box([=](BoxPtr box) {
		box->setTitle(index < 0 ? tr::ayu_NewQuickReply() : tr::ayu_EditQuickReply());
		const auto field = box->addRow(object_ptr<Ui::InputField>(
			box, st::defaultInputField, Ui::InputField::Mode::MultiLine,
			tr::ayu_QuickReplyText(), previous));
		field->setMaxLength(kMaxTemplateLength);
		field->setMaxHeight(style::ConvertScale(210));
		box->setFocusCallback([=] { field->setFocusFast(); });
		const auto apply = [=](bool erase) {
			if (!session) {
				return;
			}
			auto items = session->settings().quickReplies();
			const auto text = field->getLastText().trimmed();
			if ((index >= 0 && items.value(index) != previous)
				|| (index < 0 && items.size() >= kMaxTemplates)
				|| (!erase && (text.isEmpty()
					|| (items.contains(text) && text != previous)))) {
				field->showError();
				return;
			}
			if (erase && index >= 0) {
				items.removeAt(index);
			} else if (index >= 0) {
				items[index] = text;
			} else {
				items.push_back(text);
			}
			session->settings().setQuickReplies(std::move(items));
			session->saveSettingsDelayed();
			box->closeBox();
			refresh();
		};
		box->addButton(tr::lng_settings_save(), [=] { apply(false); });
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
		if (index >= 0) {
			box->addLeftButton(tr::lng_box_delete(), [=] { apply(true); });
		}
	}));
}

void Replies(const Show &show, Draft draft) {
	const auto session = base::make_weak(&show->session());
	show->showBox(Box([=](BoxPtr box) {
		const auto choosing = !draft.field.isNull();
		box->setTitle(choosing ? tr::ayu_QuickReplies() : tr::ayu_OpenReplies());
		const auto filter = box->addRow(object_ptr<Ui::InputField>(
			box, st::defaultInputField, tr::ayu_FilterReplies()));
		const auto list = box->addRow(object_ptr<Ui::VerticalLayout>(box), QMargins());
		const auto guard = QPointer<Ui::GenericBox>(box.get());
		const auto rebuild = box->lifetime().make_state<Fn<void()>>();
		*rebuild = [=] {
			if (!session || !guard) {
				return;
			}
			list->clear();
			const auto query = filter->getLastText().trimmed();
			const auto &items = session->settings().quickReplies();
			auto count = 0;
			for (auto i = 0; i != items.size(); ++i) {
				const auto text = items[i];
				if (!text.contains(query, Qt::CaseInsensitive)) {
					continue;
				}
				++count;
				const auto row = list->add(object_ptr<Ui::SettingsButton>(
					list, rpl::single(text.simplified())));
				row->setToolTip(text.toHtmlEscaped().left(300));
				row->setClickedCallback([=] {
					if (!session || !guard) {
						return;
					} else if (!choosing) {
						EditReply(show, i, [=] { if (guard) (*rebuild)(); });
					} else if (draft.insert(text)) {
						guard->closeBox();
					} else {
						show->showToast(tr::ayu_QuickUnavailable(tr::now));
					}
				});
			}
			if (!count) {
				list->add(object_ptr<Ui::FlatLabel>(list,
					items.isEmpty() ? tr::ayu_MsgToolsHelp() : tr::ayu_NoMatches(),
					st::boxLabel), st::boxRowPadding);
			}
		};
		filter->changes() | rpl::on_next([=] { (*rebuild)(); }, filter->lifetime());
		(*rebuild)();
		box->setFocusCallback([=] { filter->setFocusFast(); });
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
		box->addLeftButton(tr::ayu_NewQuickReply(), [=] {
			if (session) {
				EditReply(show, -1, [=] { if (guard) (*rebuild)(); });
			}
		});
	}));
}

}

void ManageReplies(not_null<Window::SessionController*> controller) {
	Replies(controller->uiShow(), {});
}

void Install(Show show, not_null<Ui::InputField*> field) {
	const auto choose = [=] {
		if (AyuSettings::getInstance().quickReplies() && show->valid()) {
			Replies(show, Capture(show, field));
		}
	};
	const auto shortcut = new QShortcut(
		QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Space), field.get());
	shortcut->setContext(Qt::WidgetWithChildrenShortcut);
	QObject::connect(shortcut, &QShortcut::activated, field.get(), choose);
	shortcut->setEnabled(AyuSettings::getInstance().quickReplies());
	AyuSettings::getInstance().quickRepliesChanges() | rpl::on_next([=](bool enabled) {
		shortcut->setEnabled(enabled);
	}, field->lifetime());
	field->addContextMenuHook([=](Ui::InputField::ContextMenuRequest request) {
		if (AyuSettings::getInstance().quickReplies()) {
			request.customizePopupMenu([=](not_null<Ui::PopupMenu*> menu) {
				if (!menu->empty()) {
					menu->addSeparator();
				}
				menu->addAction(tr::ayu_QuickReplies(tr::now), choose, &st::menuIconReply);
				menu->addAction(tr::ayu_OpenReplies(tr::now), [=] {
					Replies(show, {});
				}, &st::menuIconEdit);
			});
		}
	});
	const auto counter = Ui::CreateChild<Ui::FlatLabel>(
		field.get(), st::defaultSubTextLabel);
	counter->setAttribute(Qt::WA_TransparentForMouseEvents);
	counter->hide();
	const auto reserved = field->lifetime().make_state<int>(0);
	const auto update = [=] {
		const auto enabled = AyuSettings::getInstance().textCounter()
			&& field->width() >= style::ConvertScale(155)
			&& !field->getLastText().isEmpty() && show->valid();
		const auto limit = enabled ? Data::PremiumLimits(&show->session()).messageLengthCurrent() : 0;
		const auto count = enabled ? Ui::ComputeFieldCharacterCount(field) : 0;
		const auto text = CounterText(count, limit);
		if (!text.isEmpty()) {
			counter->setText(text);
			counter->resizeToNaturalWidth(field->width() / 2);
			counter->setTextColorOverride(count > limit
				? std::optional<QColor>(st::attentionButtonFg->c) : std::nullopt);
			counter->moveToRight(style::ConvertScale(4),
				(field->height() - counter->height()) / 2);
			counter->raise();
		}
		counter->setVisible(!text.isEmpty());
		const auto skip = text.isEmpty() ? 0 : counter->width() + style::ConvertScale(10);
		if (*reserved != skip) {
			*reserved = skip;
			const auto m = style::ConvertScale(4) - 4;
			field->setAdditionalMargins({ m, m, m + skip, m });
		}
	};
	field->sizeValue() | rpl::on_next(update, field->lifetime());
	field->changes() | rpl::on_next(update, field->lifetime());
	AyuSettings::getInstance().textCounterChanges() | rpl::on_next(update, field->lifetime());
}

bool GuardPaste(
		const Show &show,
		not_null<Ui::InputField*> field,
		not_null<const QMimeData*> data) {
	if (!show || !AyuSettings::getInstance().pasteWarning()
		|| data->hasUrls() || data->hasImage()) {
		return false;
	}
	const auto format = u"application/x-telegram-input-field"_q;
	const auto text = data->hasFormat(format)
		? QString::fromUtf8(data->data(format)) : data->text();
	if (!SensitiveText(text)) {
		return false;
	}
	const auto draft = Capture(show, field);
	show->showBox(Ui::MakeConfirmBox({
		.text = tr::ayu_PasteBody(tr::rich),
		.confirmed = [=](Fn<void()> &&close) {
			close();
			if (!draft.insert(text) && show->valid()) {
				show->showToast(tr::ayu_QuickUnavailable(tr::now));
			}
		},
		.confirmText = tr::ayu_PasteProceed(),
		.confirmStyle = &st::attentionBoxButton,
		.title = tr::ayu_PasteTitle(),
	}));
	return true;
}

}
