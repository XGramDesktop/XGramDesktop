#pragma once

#include "xgram/data/log_store.h"
#include "base/basic_types.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include <map>
#include <functional>

class HistoryItem;
class UserData;

namespace Main {
class Session;
}

namespace Ui {
class PopupMenu;
}

namespace Window {
class SessionController;
}

namespace XGram::Log {

class Recorder final : public base::has_weak_ptr {
public:
	explicit Recorder(not_null<Main::Session*> session);

	[[nodiscard]] const Settings &settings() const { return _settings; }
	[[nodiscard]] bool ready() const { return _ready && !_failed; }
	[[nodiscard]] bool failed() const { return _failed; }
	[[nodiscard]] Id generation() const { return _generation; }

	void save(Settings next);
	void clear(Clear what, Id peer = 0);
	void logout();
	void gap();
	void remember(Id generation, not_null<HistoryItem*> item, Id date);
	void outbox(not_null<UserData*> user, Id previous, Id through, bool live);
	void status(not_null<UserData*> user, Status next, Id when, bool live);
	void readTime(Id peer, Id msg, Id sent, Fn<void(Stamp)> done);
	void page(Id peer, Id before, Fn<void(std::vector<Event>)> done);

private:
	void fail();
	void run(Fn<void(Store &)> work, Fn<void()> done = nullptr);
	void tick();

	const not_null<Main::Session*> _session;
	const Id _account;
	Settings _settings;
	std::map<Id, Presence> _presence;
	std::set<Id> _liveDialogs;
	base::Timer _timer;
	Id _generation = 0;
	Id _lastTick = 0;
	Id _lastTrim = 0;
	bool _ready = false;
	bool _failed = false;
	bool _interrupted = false;
	bool _loggedOut = false;
};

void AddReadTime(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item,
	not_null<Window::SessionController*> controller);
void Activity(not_null<Window::SessionController*> controller, Id peer);
void Preferences(not_null<Window::SessionController*> controller);

}
