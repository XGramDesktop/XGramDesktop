#pragma once

#include "base/basic_types.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/popup_menu.h"

namespace ChatHelpers {
class Show;
}
namespace Window {
class SessionController;
}
class HistoryItem;

namespace XGram::Tools {

void Install(
	std::shared_ptr<ChatHelpers::Show> show,
	not_null<Ui::InputField*> field);

[[nodiscard]] bool GuardPaste(
	const std::shared_ptr<ChatHelpers::Show> &show,
	not_null<Ui::InputField*> field,
	not_null<const QMimeData*> data);

void ManageReplies(not_null<Window::SessionController*> controller);
void ConfigureActions(not_null<Window::SessionController*> controller);

void Action(
	not_null<Ui::PopupMenu*> menu,
	QString label,
	Fn<void()> callback,
	const style::icon *icon,
	const style::icon *over = nullptr);

void FinishMenu(not_null<Ui::PopupMenu*> menu);

void MessageDetails(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item,
	not_null<Window::SessionController*> controller);

}
