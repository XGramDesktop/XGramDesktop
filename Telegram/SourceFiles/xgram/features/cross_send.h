#pragma once

#include "data/data_types.h"

namespace ChatHelpers {
class Show;
}

namespace Ui {
class PopupMenu;
}

namespace Main {
class Session;
}

namespace XGram::Transfer {

[[nodiscard]] bool Available(not_null<Main::Session*> source);
void AddAccounts(
	not_null<Ui::PopupMenu*> menu,
	Fn<bool()> allowed,
	std::shared_ptr<ChatHelpers::Show> show,
	MessageIdsList ids,
	Fn<void()> done);

}
