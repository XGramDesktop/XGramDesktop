#pragma once

#include "base/basic_types.h"

class HistoryItem;

namespace Ui {
class PopupMenu;
}

namespace Window {
class SessionController;
}

namespace XGram::Pdf {

void AddAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item,
	not_null<Window::SessionController*> controller);

}
