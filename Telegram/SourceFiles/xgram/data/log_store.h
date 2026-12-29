#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <vector>

struct sqlite3;

namespace XGram::Log {

using Id = std::int64_t;

enum class Status { Unknown, Online, Offline };

struct Presence {
	Status status = Status::Unknown;
	Id expires = 0;

	bool apply(Status next, Id now, Id expiry) {
		if (status == Status::Online && expires <= now) {
			status = Status::Unknown;
		}
		if (next == Status::Online && expiry <= now) {
			next = Status::Unknown;
		}
		const auto changed = (status != Status::Unknown)
			&& (next != Status::Unknown) && (status != next);
		status = next;
		expires = (next == Status::Online) ? expiry : 0;
		return changed;
	}
};

struct Settings {
	bool read = false;
	bool activity = false;
	int days = 30;
	std::set<Id> watched;
};

struct Stamp {
	Id time = 0;
	bool exact = false;
};

struct Event {
	Id row;
	Id at;
	Id last;
	bool online;
};

enum class Clear { Read, Activity, All, Logout };

class Store final {
public:
	Store(const char *path, Id account);
	~Store();
	Store(const Store &) = delete;
	Store &operator=(const Store &) = delete;

	[[nodiscard]] bool ok() const;
	[[nodiscard]] Settings load();
	void save(const Settings &settings);
	void trim(int days, Id now);
	void clear(Clear what, Id peer = 0);
	void exact(Id peer, Id msg, Id at);
	void observed(Id peer, Id previous, Id through, Id at);
	[[nodiscard]] Stamp stamp(Id peer, Id msg, Id sent);
	void addEvent(Id peer, Id now, Id last, bool online);
	[[nodiscard]] std::vector<Event> events(Id peer, Id before);

private:
	using Row = std::vector<Id>;
	std::vector<Row> run(const char *sql, Row args = {}, int columns = 0);
	void finish();
	sqlite3 *_db = nullptr;
	Id _account = 0;
	bool _ok = false;
};

}
