#pragma once

#include "base/basic_types.h"

class DocumentData;
class HistoryItem;

namespace Ui {
class PopupMenu;
}

namespace Window {
class SessionController;
}

namespace XGram::Music {

[[nodiscard]] DocumentData *Track(HistoryItem *item);
void Show(not_null<Window::SessionController*> controller);
void AddActions(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item,
	not_null<Window::SessionController*> controller);

}
