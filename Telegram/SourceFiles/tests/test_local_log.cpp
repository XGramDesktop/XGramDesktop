#include "xgram/data/log_store.h"
#include "ayu/libs/sqlite/sqlite3.h"
#include <cassert>
#include <cstdio>

int main(int argc, char **argv) {
	using namespace XGram::Log;
	assert(argc == 2);
	const auto path = argv[1];
	const auto account = Id(1) << 56;
	auto db = static_cast<sqlite3*>(nullptr);
	assert(sqlite3_open(path, &db) == SQLITE_OK);
	assert(!sqlite3_exec(db, "CREATE TABLE unrelated(id INTEGER);"
		"INSERT INTO unrelated VALUES(40);BEGIN; CREATE TABLE seen(bad);ROLLBACK;",
		nullptr, nullptr, nullptr));
	sqlite3_close(db);
	{
		auto store = Store(path, account);
		assert(store.ok());
		const auto settings = store.load();
		assert(!settings.read && !settings.activity && settings.watched.empty());
		store.save({ true, true, 7, { 45, 99 } });
		store.observed(45, 100, 104, 603);
		store.observed(45, 100, 104, 605);
		store.observed(45, 104, 102, 606);
		store.observed(45, 104, 110, 607);
		assert(!store.stamp(45, 100, 0).time);
		assert(!store.stamp(45, 101, 604).time);
		assert(store.stamp(45, 101, 0).time == 603);
		assert(store.stamp(45, 104, 0).time == 603);
		assert(store.stamp(45, 105, 0).time == 607);
		store.exact(45, 103, 602);
		assert(store.stamp(45, 103, 0).exact);
		assert(store.stamp(45, 103, 0).time == 602);
		assert(!store.stamp(45, 102, 0).exact);
		assert(!store.stamp(99, 103, 0).time);
		auto status = Presence();
		assert(!status.apply(Status::Offline, 1, 0));
		assert(status.apply(Status::Online, 2, 30));
		assert(!status.apply(Status::Online, 3, 35));
		assert(status.apply(Status::Offline, 4, 0));
		assert(!status.apply(Status::Offline, 5, 0));
		assert(status.apply(Status::Online, 6, 8));
		assert(!status.apply(Status::Offline, 12, 0));
		assert(!status.apply(Status::Unknown, 13, 0));
		assert(!status.apply(Status::Online, 14, 45));
		assert(!status.apply(Status::Online, 50, 51));
		for (auto i = 0; i != 55; ++i) {
			store.addEvent(45, 500 + i, 0, (i % 2) != 0);
		}
		assert(store.ok());
	}
	{
		auto store = Store(path, account);
		auto other = Store(path, 123);
		assert(store.load().watched.size() == 2);
		assert(store.stamp(45, 103, 0).exact);
		assert(!other.stamp(45, 103, 0).time);
		other.exact(45, 103, 444);
		const auto page = store.events(45, 0);
		assert(page.size() == 50 && page[0].at == 554);
		assert(store.events(45, page.back().row).size() == 5);
		store.clear(Clear::Activity, 45);
		assert(store.events(45, 0).empty());
		store.trim(7, 7 * 86400 + 605);
		assert(!store.stamp(45, 101, 0).time);
		assert(store.stamp(45, 105, 0).time == 607);
		store.clear(Clear::Logout);
		assert(!store.stamp(45, 105, 0).time);
		assert(store.load().watched.empty());
		assert(other.stamp(45, 103, 0).time == 444);
		assert(store.ok() && other.ok());
	}
	assert(sqlite3_open(path, &db) == SQLITE_OK);
	sqlite3_stmt *stmt = nullptr;
	assert(!sqlite3_prepare_v2(db, "SELECT id FROM unrelated", -1, &stmt, nullptr));
	assert(sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_int(stmt, 0) == 40);
	sqlite3_finalize(stmt);
	sqlite3_close(db);
	std::puts("Read ranges, exact dates, presence, isolation, migration and cleanup passed.");
}
