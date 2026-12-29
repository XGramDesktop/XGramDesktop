#include "xgram/data/log_store.h"
#include "ayu/libs/sqlite/sqlite3.h"

namespace XGram::Log {

Store::Store(const char *path, Id account) : _account(account) {
	_ok = (sqlite3_open_v2(path, &_db,
		SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
		nullptr) == SQLITE_OK);
	if (!_ok) {
		return;
	}
	sqlite3_busy_timeout(_db, 2000);
	run("PRAGMA secure_delete=ON");
	const auto version = run("PRAGMA user_version", {}, 1);
	if (version.empty() || version.front()[0] > 1) {
		_ok = false;
		return;
	}
	if (!version.front()[0]) {
		run("BEGIN IMMEDIATE");
		run("CREATE TABLE IF NOT EXISTS options (account INTEGER PRIMARY KEY,"
			" reads INTEGER, activity INTEGER, days INTEGER)");
		run("CREATE TABLE IF NOT EXISTS watched (account INTEGER, peer INTEGER,"
			" PRIMARY KEY(account,peer))");
		run("CREATE TABLE IF NOT EXISTS seen (account INTEGER, peer INTEGER,"
			" msg INTEGER, at INTEGER, PRIMARY KEY(account,peer,msg))");
		run("CREATE TABLE IF NOT EXISTS observed (account INTEGER, peer INTEGER,"
			" prev INTEGER, high INTEGER, at INTEGER, PRIMARY KEY(account,peer,high))");
		run("CREATE TABLE IF NOT EXISTS activity (id INTEGER PRIMARY KEY AUTOINCREMENT,"
			" account INTEGER, peer INTEGER, at INTEGER, last INTEGER, online INTEGER)");
		run("CREATE INDEX IF NOT EXISTS activity_peer ON activity(account,peer,id)");
		run("PRAGMA user_version=1");
		finish();
	}
}

Store::~Store() {
	if (_db) {
		sqlite3_close(_db);
	}
}

bool Store::ok() const {
	return _ok;
}

std::vector<Store::Row> Store::run(const char *sql, Row args, int columns) {
	auto result = std::vector<Row>();
	if (!_ok) {
		return result;
	}
	auto query = static_cast<sqlite3_stmt*>(nullptr);
	_ok = sqlite3_prepare_v2(_db, sql, -1, &query, nullptr) == SQLITE_OK;
	auto index = 0;
	for (const auto value : args) {
		_ok = _ok && sqlite3_bind_int64(query, ++index, value) == SQLITE_OK;
	}
	while (_ok) {
		const auto code = sqlite3_step(query);
		if (code != SQLITE_ROW) {
			_ok = (code == SQLITE_DONE);
			break;
		}
		if (columns) {
			auto &row = result.emplace_back();
			for (auto i = 0; i != columns; ++i) {
				row.push_back(sqlite3_column_int64(query, i));
			}
		}
	}
	sqlite3_finalize(query);
	return result;
}

void Store::finish() {
	run("COMMIT");
	if (!_ok && _db) {
		sqlite3_exec(_db, "ROLLBACK", nullptr, nullptr, nullptr);
	}
}

Settings Store::load() {
	auto settings = Settings();
	const auto options = run(
		"SELECT reads,activity,days FROM options WHERE account=?", { _account }, 3);
	if (!options.empty()) {
		settings.read = options[0][0] != 0;
		settings.activity = options[0][1] != 0;
		settings.days = int(options[0][2]);
	}
	for (const auto &row : run("SELECT peer FROM watched WHERE account=?", { _account }, 1)) {
		settings.watched.insert(row[0]);
	}
	return settings;
}

void Store::save(const Settings &settings) {
	run("BEGIN IMMEDIATE");
	run("INSERT OR REPLACE INTO options VALUES(?,?,?,?)",
		{ _account, settings.read, settings.activity, settings.days });
	run("DELETE FROM watched WHERE account=?", { _account });
	for (const auto peer : settings.watched) {
		run("INSERT INTO watched VALUES(?,?)", { _account, peer });
	}
	finish();
}

void Store::trim(int days, Id now) {
	if (days > 0) {
		const auto cutoff = now - Id(days) * 86400;
		run("DELETE FROM seen WHERE account=? AND at<?", { _account, cutoff });
		run("DELETE FROM observed WHERE account=? AND at<?", { _account, cutoff });
		run("DELETE FROM activity WHERE account=? AND at<?", { _account, cutoff });
	}
}

void Store::clear(Clear what, Id peer) {
	run("BEGIN IMMEDIATE");
	if (what != Clear::Activity) {
		run("DELETE FROM seen WHERE account=? AND (?=0 OR peer=?)",
			{ _account, peer, peer });
		run("DELETE FROM observed WHERE account=? AND (?=0 OR peer=?)",
			{ _account, peer, peer });
	}
	if (what != Clear::Read) {
		run("DELETE FROM activity WHERE account=? AND (?=0 OR peer=?)",
			{ _account, peer, peer });
	}
	if (what == Clear::Logout) {
		run("DELETE FROM options WHERE account=?", { _account });
		run("DELETE FROM watched WHERE account=?", { _account });
	}
	finish();
}

void Store::exact(Id peer, Id msg, Id at) {
	if (msg > 0 && at > 0) {
		run("INSERT OR REPLACE INTO seen VALUES(?,?,?,?)",
			{ _account, peer, msg, at });
	}
}

void Store::observed(Id peer, Id previous, Id through, Id at) {
	if (previous > 0 && through > previous && at > 0) {
		run("INSERT OR IGNORE INTO observed VALUES(?,?,?,?,?)",
			{ _account, peer, previous, through, at });
	}
}

Stamp Store::stamp(Id peer, Id msg, Id sent) {
	const auto result = run("SELECT at FROM seen WHERE account=? AND peer=? AND msg=? AND at>=?",
		{ _account, peer, msg, sent }, 1);
	if (!result.empty()) {
		return { result[0][0], true };
	}
	const auto observation = run("SELECT at FROM observed WHERE account=? AND peer=?"
		" AND prev<? AND high>=? AND at>=? ORDER BY high ASC LIMIT 1",
		{ _account, peer, msg, msg, sent }, 1);
	return observation.empty() ? Stamp() : Stamp{ observation[0][0], false };
}

void Store::addEvent(Id peer, Id now, Id last, bool online) {
	run("INSERT INTO activity(account,peer,at,last,online) VALUES(?,?,?,?,?)",
		{ _account, peer, now, last, online });
}

std::vector<Event> Store::events(Id peer, Id before) {
	auto result = std::vector<Event>();
	for (const auto &row : run("SELECT id,at,last,online FROM activity"
			" WHERE account=? AND peer=? AND (?=0 OR id<?) ORDER BY id DESC LIMIT 50",
			{ _account, peer, before, before }, 4)) {
		result.push_back({ row[0], row[1], row[2], row[3] != 0 });
	}
	return result;
}

}
