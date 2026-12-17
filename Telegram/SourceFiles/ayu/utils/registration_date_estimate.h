// Registration bands adapted from WireCatLabs/tg-cli (Apache-2.0).
// https://github.com/WireCatLabs/tg-cli/blob/8ac850e23810ae3bc3b9746deafb034ed65cd502/src/telegram/profile.ts
// The C++ lookup and result type are adapted for XGram Desktop.
// See Telegram/Resources/xgram/NOTICE-registration.txt.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <optional>

namespace XGram {

struct RegistrationMonth {
	int year = 0;
	int month = 0;
};

[[nodiscard]] inline std::optional<RegistrationMonth> EstimateRegistrationMonth(
		std::uint64_t id) {
	struct DateBand {
		std::uint64_t firstId;
		RegistrationMonth date;
	};
	static constexpr auto kBands = std::array{
	DateBand{ 1ULL, { 2013, 8 } },
	DateBand{ 2'000'000ULL, { 2013, 11 } },
	DateBand{ 5'000'000ULL, { 2013, 12 } },
	DateBand{ 10'000'000ULL, { 2014, 2 } },
	DateBand{ 30'000'000ULL, { 2014, 3 } },
	DateBand{ 40'000'000ULL, { 2014, 5 } },
	DateBand{ 50'000'000ULL, { 2014, 9 } },
	DateBand{ 60'000'000ULL, { 2014, 10 } },
	DateBand{ 100'000'000ULL, { 2015, 3 } },
	DateBand{ 102'000'000ULL, { 2015, 5 } },
	DateBand{ 112'000'000ULL, { 2015, 7 } },
	DateBand{ 124'000'000ULL, { 2015, 8 } },
	DateBand{ 125'000'000ULL, { 2015, 9 } },
	DateBand{ 132'000'000ULL, { 2015, 10 } },
	DateBand{ 140'000'000ULL, { 2015, 12 } },
	DateBand{ 145'000'000ULL, { 2016, 1 } },
	DateBand{ 160'000'000ULL, { 2016, 3 } },
	DateBand{ 180'000'000ULL, { 2016, 4 } },
	DateBand{ 200'000'000ULL, { 2016, 6 } },
	DateBand{ 250'000'000ULL, { 2016, 9 } },
	DateBand{ 280'000'000ULL, { 2016, 10 } },
	DateBand{ 290'000'000ULL, { 2016, 11 } },
	DateBand{ 295'000'000ULL, { 2016, 12 } },
	DateBand{ 300'000'000ULL, { 2017, 1 } },
	DateBand{ 330'000'000ULL, { 2017, 2 } },
	DateBand{ 360'000'000ULL, { 2017, 3 } },
	DateBand{ 400'000'000ULL, { 2017, 7 } },
	DateBand{ 500'000'000ULL, { 2018, 1 } },
	DateBand{ 550'000'000ULL, { 2018, 4 } },
	DateBand{ 600'000'000ULL, { 2018, 6 } },
	DateBand{ 650'000'000ULL, { 2018, 8 } },
	DateBand{ 700'000'000ULL, { 2018, 9 } },
	DateBand{ 750'000'000ULL, { 2018, 11 } },
	DateBand{ 800'000'000ULL, { 2019, 1 } },
	DateBand{ 805'000'000ULL, { 2019, 3 } },
	DateBand{ 900'000'000ULL, { 2019, 5 } },
	DateBand{ 950'000'000ULL, { 2019, 7 } },
	DateBand{ 1'000'000'000ULL, { 2019, 9 } },
	DateBand{ 1'100'000'000ULL, { 2020, 2 } },
	DateBand{ 1'200'000'000ULL, { 2020, 6 } },
	DateBand{ 1'300'000'000ULL, { 2020, 10 } },
	DateBand{ 1'400'000'000ULL, { 2021, 1 } },
	DateBand{ 1'500'000'000ULL, { 2021, 4 } },
	DateBand{ 1'600'000'000ULL, { 2021, 6 } },
	DateBand{ 1'700'000'000ULL, { 2021, 8 } },
	DateBand{ 1'800'000'000ULL, { 2021, 10 } },
	DateBand{ 5'000'000'000ULL, { 2021, 12 } },
	DateBand{ 5'040'000'000ULL, { 2022, 1 } },
	DateBand{ 5'100'000'000ULL, { 2022, 2 } },
	DateBand{ 5'150'000'000ULL, { 2022, 3 } },
	DateBand{ 5'300'000'000ULL, { 2022, 4 } },
	DateBand{ 5'350'000'000ULL, { 2022, 5 } },
	DateBand{ 5'434'000'000ULL, { 2022, 6 } },
	DateBand{ 5'440'000'000ULL, { 2022, 7 } },
	DateBand{ 5'550'000'000ULL, { 2022, 10 } },
	DateBand{ 5'780'000'000ULL, { 2022, 11 } },
	DateBand{ 5'800'000'000ULL, { 2022, 12 } },
	DateBand{ 5'865'000'000ULL, { 2023, 1 } },
	DateBand{ 5'990'000'000ULL, { 2023, 5 } },
	DateBand{ 6'300'000'000ULL, { 2023, 7 } },
	DateBand{ 6'400'000'000ULL, { 2023, 11 } },
	DateBand{ 6'530'000'000ULL, { 2023, 12 } },
	DateBand{ 6'550'000'000ULL, { 2024, 1 } },
	DateBand{ 7'000'000'000ULL, { 2024, 4 } },
	DateBand{ 7'050'000'000ULL, { 2024, 5 } },
	DateBand{ 7'243'000'000ULL, { 2024, 6 } },
	DateBand{ 7'260'000'000ULL, { 2024, 7 } },
	DateBand{ 7'450'000'000ULL, { 2024, 8 } },
	DateBand{ 7'500'000'000ULL, { 2024, 12 } },
	DateBand{ 7'800'000'000ULL, { 2025, 1 } },
	DateBand{ 7'834'000'000ULL, { 2025, 6 } },
	DateBand{ 7'900'000'000ULL, { 2025, 7 } },
	DateBand{ 8'090'000'000ULL, { 2025, 8 } },
	DateBand{ 8'200'000'000ULL, { 2025, 10 } },
	DateBand{ 8'420'000'000ULL, { 2025, 12 } },
	DateBand{ 8'580'000'000ULL, { 2026, 1 } },
	DateBand{ 8'680'000'000ULL, { 2026, 3 } },
	DateBand{ 8'760'000'000ULL, { 2026, 4 } },
	DateBand{ 8'950'000'000ULL, { 2026, 8 } },
	DateBand{ 8'960'000'000ULL, { 2026, 8 } },
	};
	if (id < kBands.front().firstId || id >= kBands.back().firstId) {
		return std::nullopt;
	}
	const auto next = std::upper_bound(
		kBands.begin(),
		kBands.end(),
		id,
		[](std::uint64_t value, const DateBand &band) {
			return value < band.firstId;
		});
	return std::prev(next)->date;
}

} // namespace XGram
