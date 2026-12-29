#include "xgram/data/recorder.h"

#include "base/unixtime.h"
#include <crl/crl_queue.h>
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "mtproto/facade.h"
#include "mtproto/mtp_instance.h"
#include "window/window_session_controller.h"

namespace XGram::Log {
namespace {

constexpr auto kPath = "./tdata/xgram-journal.sqlite";

crl::queue &Queue() {
	static const auto queue = new crl::queue();
	return *queue;
}

bool Personal(not_null<UserData*> user) {
	return !user->isBot() && !user->isSelf() && !user->isServiceUser()
		&& !user->isSupport() && !user->isVerifyCodes();
}

}

Recorder::Recorder(not_null<Main::Session*> session)
: _session(session)
, _account(session->uniqueId())
, _timer([=] { tick(); }) {
	const auto data = std::make_shared<Settings>();
	const auto now = Id(base::unixtime::now());
	run([=](Store &store) {
		*data = store.load();
		store.trim(data->days, now);
	}, [=] {
		_settings = *data;
		_ready = true;
		_lastTrim = now;
		_lastTick = now;
		_timer.callEach(5000);
	});
}

void Recorder::tick() {
	const auto now = Id(base::unixtime::now());
	if (now < _lastTick || (now - _lastTick > 15)
		|| _session->mtp().dcstate() != MTP::ConnectedState) {
		gap();
	}
	_lastTick = now;
	if (now - _lastTrim >= 3600 && ready()) {
		_lastTrim = now;
		run([=, days = _settings.days](Store &store) { store.trim(days, now); });
	}
}

void Recorder::gap() {
	_interrupted = true;
	_liveDialogs.clear();
	_presence.clear();
}

void Recorder::fail() {
	if (!_failed) {
		_failed = true;
		gap();
		for (const auto window : _session->windows()) {
			window->showToast(tr::ayu_JournalError(tr::now));
		}
	}
}

void Recorder::run(Fn<void(Store &)> work, Fn<void()> done) {
	if (_loggedOut || _failed) {
		return;
	}
	const auto account = _account;
	const auto weak = base::make_weak(this);
	const auto generation = _generation;
	Queue().async([=] {
		const auto ok = [&] {
			auto store = Store(kPath, account);
			if (store.ok()) {
				work(store);
			}
			return store.ok();
		}();
		crl::on_main([=] {
			if (!weak || weak->_loggedOut) {
				return;
			} else if (!ok) {
				weak->fail();
			} else if (done && generation == weak->_generation) {
				done();
			}
		});
	});
}

void Recorder::save(Settings next) {
	if (!ready()) {
		return;
	}
	if (_settings.activity != next.activity
		|| _settings.watched != next.watched) {
		_presence.clear();
	}
	++_generation;
	_settings = next;
	const auto now = Id(base::unixtime::now());
	run([=](Store &store) {
		store.save(next);
		store.trim(next.days, now);
	});
}

void Recorder::clear(Clear what, Id peer) {
	++_generation;
	if (what != Clear::Read) {
		if (peer) {
			_presence.erase(peer);
		} else {
			_presence.clear();
		}
	}
	run([=](Store &store) { store.clear(what, peer); });
}

void Recorder::logout() {
	_loggedOut = true;
	_ready = false;
	_timer.cancel();
	gap();
	_settings = {};
	const auto account = _account;
	auto ok = false;
	Queue().sync([&] {
		auto store = Store(kPath, account);
		store.clear(Clear::Logout);
		ok = store.ok();
	});
	if (!ok) {
		fail();
	}
}

void Recorder::remember(Id generation, not_null<HistoryItem*> item, Id date) {
	const auto user = item->history()->peer->asUser();
	if (!ready() || !_settings.read || generation != _generation
		|| !user || !Personal(user) || user->readDatesPrivate()
		|| !item->out() || !item->isRegular() || item->isScheduled()
		|| item->isService() || !IsServerMsgId(item->id)
		|| date < item->date() || date <= 0) {
		return;
	}
	const auto peer = Id(user->id.value);
	const auto id = item->id.bare;
	run([=](Store &store) { store.exact(peer, id, date); });
}

void Recorder::outbox(not_null<UserData*> user, Id previous, Id through, bool live) {
	if (!ready() || !_settings.read || !Personal(user)) {
		return;
	}
	const auto peer = Id(user->id.value);
	const auto now = Id(base::unixtime::now());
	if (!live || now - _lastTick > 15 || now < _lastTick) {
		gap();
		return;
	}
	if (_interrupted && _liveDialogs.insert(peer).second) {
		return;
	}
	if (previous > 0 && through > previous && !user->readDatesPrivate()
		&& _session->mtp().dcstate() == MTP::ConnectedState) {
		run([=](Store &store) { store.observed(peer, previous, through, now); });
	}
}

void Recorder::status(
		not_null<UserData*> user,
		Status next,
		Id when,
		bool live) {
	const auto peer = Id(user->id.value);
	if (!ready() || !_settings.activity || !_settings.watched.contains(peer)) {
		return;
	}
	if (!user->isContact() || !Personal(user) || !live
		|| _session->mtp().dcstate() != MTP::ConnectedState) {
		_presence.erase(peer);
		return;
	}
	const auto now = Id(base::unixtime::now());
	if (now < _lastTick || now - _lastTick > 15) {
		gap();
	}
	if (_presence[peer].apply(next, now, when)) {
		const auto online = (next == Status::Online);
		const auto last = (!online && when > 0 && when <= now) ? when : 0;
		run([=](Store &store) { store.addEvent(peer, now, last, online); });
	}
}

void Recorder::page(Id peer, Id before, Fn<void(std::vector<Event>)> done) {
	const auto page = std::make_shared<std::vector<Event>>();
	run([=](Store &store) {
		*page = store.events(peer, before);
	}, [=] { done(std::move(*page)); });
}

void Recorder::readTime(Id peer, Id msg, Id sent, Fn<void(Stamp)> done) {
	const auto result = std::make_shared<Stamp>();
	run([=](Store &store) {
		*result = store.stamp(peer, msg, sent);
	}, [=] { done(*result); });
}

}
