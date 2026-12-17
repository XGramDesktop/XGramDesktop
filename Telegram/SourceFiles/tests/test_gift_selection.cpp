/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/peer_gifts/info_peer_gifts_selection.h"

#include <cstdio>

int main() {
	using namespace Info::PeerGifts;
	auto failures = 0;
	const auto check = [&](bool result, const char *name) {
		if (!result) {
			std::fprintf(stderr, "Failed %s\n", name);
			++failures;
		}
	};
	auto stroke = GiftSelectionStroke{
		.start = QPoint(250, 150),
		.previous = QPoint(50, 50),
		.selecting = true,
	};
	check(!stroke.activate({ 253, 152 }, 10), "ordinary click");
	check(stroke.activate({ 260, 150 }, 10), "drag threshold");
	check(stroke.activate(stroke.start, 10), "drag returning to its origin");

	const auto hits = [](QPoint from, QPoint to) {
		auto mask = 0;
		for (auto i = 0; i != 9; ++i) {
			const auto card = QRect(i % 3 * 100 + 10, i / 3 * 100 + 10, 80, 80);
			if (CrossesGift(from, to, card)) {
				mask |= (1 << i);
			}
		}
		return mask;
	};
	check(hits({ 50, 50 }, { 250, 50 }) == 0b000000111, "fast horizontal");
	check(hits({ 250, 50 }, { 50, 50 }) == 0b000000111, "reverse horizontal");
	check(hits({ 50, 250 }, { 50, 50 }) == 0b001001001, "fast vertical");
	check(hits({ 151, 0 }, { 150, 300 }) == 0b010010010, "one pixel drift");
	check(hits({ 50, 50 }, { 250, 250 }) == 0b100010001, "diagonal");
	check(hits({ 250, 50 }, { 50, 250 }) == 0b001010100, "reverse diagonal");
	check(hits({ 50, 100 }, { 250, 100 }) == 0, "row gap");
	check(hits({ 100, 50 }, { 100, 250 }) == 0, "column gap");
	check(hits({ 150, 150 }, { 150, 150 }) == 0b000010000, "stationary pointer");
	return failures ? 1 : 0;
}
