#include <array>
#include <thread>
#include <vector>

#include <rstd/test/gtest.hpp>
#include <rstd/macro.hpp>
import rstd;
import rstd.core;

using namespace rstd::time;
using namespace rstd;

constexpr auto CALENDAR_EPOCH = OffsetDateTime::from_unix_time(i64(), u32());
static_assert(CALENDAR_EPOCH.is_ok());
static_assert(CALENDAR_EPOCH->date().year() == i32(1970));
static_assert(CALENDAR_EPOCH->date().month() == Month::January);
static_assert(CALENDAR_EPOCH->date().day() == u8(1));
static_assert(CALENDAR_EPOCH->time() == Time {});
static_assert(OffsetDateTime::UNIX_EPOCH == *CALENDAR_EPOCH);
static_assert(UtcOffset::UTC.is_utc());
static_assert(Impled<OffsetDateTime, convert::TryFrom<SystemTime>>);
static_assert(Impled<ComponentRange, error::Error>);
static_assert(Impled<IndeterminateOffset, error::Error>);
static_assert(*days_from_calendar_date(i32(1970), Month::January, u8(1)) == i64());
static_assert(calendar_date_from_days(i64())->year == i32(1970));
static_assert(mtp::same_as<decltype(Duration_ZERO.as_secs_f64()), double>);
static_assert(mtp::same_as<decltype(Duration_ZERO.as_millis_f64()), f64>);
static_assert(mtp::same_as<decltype(Duration_ZERO.as_nanos_f64()), f64>);
static_assert(Duration_ZERO.as_millis_f64() == f64());
static_assert(Duration_ZERO.as_nanos_f64() == f64());

TEST(Time, Duration) {
    auto d1 = Duration::from_secs(u64(1));
    auto d2 = Duration::from_millis(u64(1000));
    EXPECT_EQ(d1, d2);

    auto d3 = Duration::from_nanos(u64(1'000'000'005));
    EXPECT_EQ(d3.as_secs(), u64(1));
    EXPECT_EQ(d3.subsec_nanos(), u32(5));

    auto d4 = d1 + Duration::from_nanos(u64(5));
    EXPECT_EQ(d4, d3);

    auto d5 = d4 - d1;
    EXPECT_EQ(d5, Duration::from_nanos(u64(5)));
}

TEST(Time, DurationFloatingUnits) {
    auto const partial = Duration::from_nanos(u64(125'000));
    EXPECT_EQ(partial.as_millis_f64(), f64(0.125));
    EXPECT_EQ(partial.as_nanos_f64(), f64(125'000.0));

    auto const mixed = Duration::new_(u64(1), u32(500'000));
    EXPECT_EQ(mixed.as_millis_f64(), f64(1'000.5));
    EXPECT_EQ(mixed.as_nanos_f64(), f64(1'000'500'000.0));

    EXPECT_EQ(Duration_MAX.as_millis_f64(), f64(0x1p64 * 1'000.0));
    EXPECT_EQ(Duration_MAX.as_nanos_f64(), f64(0x1p64 * 1'000'000'000.0));
}

TEST(Time, Instant) {
    auto now = Instant::now();
    // Busy wait for a bit to ensure some time passes
    int sum = 0;
    for (int i = 0; i < 1000000; ++i) {
        sum += i;
    }
    (void)sum;
    auto later = Instant::now();
    EXPECT_GE(later, now);

    auto elapsed = now.elapsed();
    EXPECT_GE(elapsed.as_nanos(), u128());
}

TEST(Time, SystemTime) {
    auto now = SystemTime::now();
    int  sum = 0;
    for (int i = 0; i < 1000000; ++i) {
        sum += i;
    }
    (void)sum;
    auto later = SystemTime::now();
    EXPECT_GE(later, now);

    auto res = later.duration_since(now);
    EXPECT_TRUE(res.is_ok());
    EXPECT_GE(res.unwrap().as_nanos(), u128());
}

TEST(Time, MonotonicEpoch) {
    auto before = Instant::now();
    auto after  = Instant::now();
    EXPECT_GE(after.duration_since_epoch(), before.duration_since_epoch());
    auto advanced = before + Duration::from_secs(u64(2));
    EXPECT_EQ(advanced.duration_since_epoch() - before.duration_since_epoch(),
              Duration::from_secs(u64(2)));
}

TEST(Time, UnixEpoch) {
    auto epoch = SystemTime::unix_epoch();
    auto zero  = epoch.duration_since(epoch);
    ASSERT_TRUE(zero.is_ok());
    EXPECT_EQ(zero.unwrap(), Duration::from_secs(u64()));

    auto since_epoch = SystemTime::now().duration_since(epoch);
    ASSERT_TRUE(since_epoch.is_ok());
    EXPECT_GT(since_epoch.unwrap().as_secs(), u64(1'000'000'000));
}

TEST(Time, UnixTimestampRoundTrip) {
    auto value = SystemTime::from_unix_time(i64(-1), u32(500'000'000)).unwrap();
    auto unix  = value.as_unix_time();

    EXPECT_EQ(unix.seconds, i64(-1));
    EXPECT_EQ(unix.nanoseconds, u32(500'000'000));

    auto before_epoch = SystemTime::unix_epoch().duration_since(value);
    ASSERT_TRUE(before_epoch.is_ok());
    EXPECT_EQ(before_epoch.unwrap(), Duration::from_millis(u64(500)));
}

TEST(Time, RejectsInvalidUnixNanoseconds) {
    EXPECT_TRUE(SystemTime::from_unix_time(i64(), NANOS_PER_SEC).is_none());
}

TEST(Time, Arithmetic) {
    auto now   = Instant::now();
    auto dur   = Duration::from_secs(u64(1));
    auto later = now + dur;
    EXPECT_EQ(later - now, dur);
    EXPECT_EQ(later - dur, now);
}

TEST(Time, DurationCheckedArithmeticPreservesBoundaries) {
    auto almost_second = Duration::new_(u64(), NANOS_PER_SEC - u32(1));
    auto normalized    = almost_second.checked_add(Duration_NANOSECOND).unwrap();
    EXPECT_EQ(normalized, Duration_SECOND);

    EXPECT_TRUE(Duration_MAX.checked_add(Duration_NANOSECOND).is_none());
    EXPECT_EQ(Duration_MAX.saturating_add(Duration_NANOSECOND), Duration_MAX);
    EXPECT_TRUE(Duration_MAX.checked_mul(u32(2)).is_none());
    EXPECT_EQ(Duration_MAX.saturating_mul(u32(2)), Duration_MAX);
    EXPECT_TRUE(Duration_SECOND.checked_sub(Duration_MAX).is_none());
    EXPECT_EQ(Duration_SECOND.saturating_sub(Duration_MAX), Duration_ZERO);
    EXPECT_TRUE(Duration_SECOND.checked_div(u32()).is_none());
}

TEST(Time, UnixTimestampCheckedArithmeticCoversSignedLimits) {
#if RSTD_OS_WINDOWS
    auto tick    = Duration::from_nanos(u64(100));
    auto maximum = SystemTime::from_unix_time(i64(1'833'029'933'770), u32(955'161'500)).unwrap();
    EXPECT_TRUE(maximum.checked_add(tick).is_none());

    auto minimum = SystemTime::from_unix_time(i64(-11'644'473'600), u32()).unwrap();
    EXPECT_TRUE(minimum.checked_sub(tick).is_none());
#else
    auto maximum = SystemTime::from_unix_time(i64::MAX, NANOS_PER_SEC - u32(1)).unwrap();
    EXPECT_TRUE(maximum.checked_add(Duration_NANOSECOND).is_none());

    auto minimum = SystemTime::from_unix_time(i64::MIN, u32()).unwrap();
    EXPECT_TRUE(minimum.checked_sub(Duration_NANOSECOND).is_none());
#endif
}

TEST(Time, MonthRange) {
    auto january  = Month::from_number(u8(1));
    auto december = Month::from_number(u8(12));
    ASSERT_TRUE(january.is_ok());
    ASSERT_TRUE(december.is_ok());
    EXPECT_EQ(january->number(), u8(1));
    EXPECT_EQ(december->number(), u8(12));

    auto zero = Month::from_number(u8());
    auto high = Month::from_number(u8(13));
    ASSERT_TRUE(zero.is_err());
    ASSERT_TRUE(high.is_err());
    EXPECT_EQ(zero.unwrap_err().name(), "month"_str);
    EXPECT_FALSE(high.unwrap_err().is_conditional());
}

TEST(Time, DateComponentRangesAndLeapYears) {
    auto leap = Date::from_calendar_date(i32(2000), Month::February, u8(29));
    ASSERT_TRUE(leap.is_ok());
    EXPECT_EQ(leap->ordinal(), u16(60));
    EXPECT_EQ(leap->month(), Month::February);
    EXPECT_EQ(leap->day(), u8(29));

    EXPECT_TRUE(Date::from_calendar_date(i32(1900), Month::February, u8(29)).is_err());
    EXPECT_TRUE(Date::from_calendar_date(i32(2001), Month::January, u8()).is_err());
    EXPECT_TRUE(Date::from_ordinal_date(i32(2001), u16(366)).is_err());
    EXPECT_TRUE(Date::from_ordinal_date(i32(2000), u16(366)).is_ok());
    EXPECT_TRUE(Date::from_calendar_date(i32(-9999), Month::January, u8(1)).is_ok());
    EXPECT_TRUE(Date::from_calendar_date(i32(9999), Month::December, u8(31)).is_ok());
    EXPECT_TRUE(Date::from_calendar_date(i32(-10'000), Month::January, u8(1)).is_err());
    EXPECT_TRUE(Date::from_calendar_date(i32(10'000), Month::January, u8(1)).is_err());
    EXPECT_TRUE(
        Date::from_calendar_date(i32(2000), Month(static_cast<Month::Value>(0)), u8(1)).is_err());

    auto invalid_day = Date::from_calendar_date(i32(2001), Month::February, u8(29));
    ASSERT_TRUE(invalid_day.is_err());
    EXPECT_EQ(invalid_day.unwrap_err().name(), "day"_str);
    EXPECT_TRUE(invalid_day.unwrap_err().is_conditional());
}

TEST(Time, CalendarDateWideYears) {
    struct Case {
        int       year;
        int       month;
        int       day;
        long long days;
    };
    constexpr Case cases[] {
        { 1970, 1, 1, 0 },           { 1969, 12, 31, -1 },          { 0, 1, 1, -719'528 },
        { 0, 2, 29, -719'469 },      { 0, 3, 1, -719'468 },         { -1, 1, 1, -719'893 },
        { 10'000, 1, 1, 2'932'897 }, { 100'000, 1, 1, 35'804'722 }, { -100'000, 1, 1, -37'243'778 },
    };
    for (auto value : cases) {
        auto month = Month::from_number(u8(value.month)).unwrap();
        auto days  = days_from_calendar_date(i32(value.year), month, u8(value.day));
        ASSERT_TRUE(days.is_ok());
        EXPECT_EQ(*days, i64(value.days));
        auto date = calendar_date_from_days(*days);
        ASSERT_TRUE(date.is_ok());
        EXPECT_EQ(date->year, i32(value.year));
        EXPECT_EQ(date->month, month);
        EXPECT_EQ(date->day, u8(value.day));
    }
}

TEST(Time, CalendarDateLeapYearsAndInvalidComponents) {
    for (auto year : { 0, -400, 400, -100'000, 100'000 }) {
        EXPECT_TRUE(days_from_calendar_date(i32(year), Month::February, u8(29)).is_ok());
    }
    for (auto year : { -100, 100, 1900, 100'001 }) {
        auto day = days_from_calendar_date(i32(year), Month::February, u8(29));
        ASSERT_TRUE(day.is_err());
        auto error = day.unwrap_err();
        EXPECT_EQ(error.name(), "day"_str);
        EXPECT_TRUE(error.is_conditional());
    }
    EXPECT_TRUE(days_from_calendar_date(i32(2000), Month::January, u8()).is_err());
    EXPECT_TRUE(days_from_calendar_date(i32(2000), Month::April, u8(31)).is_err());
    for (auto number : { 0, 13, 255 }) {
        auto month = Month(static_cast<Month::Value>(number));
        auto days  = days_from_calendar_date(i32(2000), month, u8(1));
        ASSERT_TRUE(days.is_err());
        auto error = days.unwrap_err();
        EXPECT_EQ(error.name(), "month"_str);
        EXPECT_FALSE(error.is_conditional());
    }
}

TEST(Time, CalendarDateCoversI32YearRange) {
    for (auto year : { i32::MIN, i32::MAX }) {
        for (auto month : { Month(Month::January), Month(Month::December) }) {
            auto day  = month == Month::January ? u8(1) : u8(31);
            auto days = days_from_calendar_date(year, month, day);
            ASSERT_TRUE(days.is_ok());
            EXPECT_TRUE(days->checked_mul(i64(86'400)).is_some());
            auto date = calendar_date_from_days(*days);
            ASSERT_TRUE(date.is_ok());
            EXPECT_EQ(date->year, year);
            EXPECT_EQ(date->month, month);
            EXPECT_EQ(date->day, day);
        }
    }
    EXPECT_TRUE(days_from_calendar_date(i32::MIN, Month::February, u8(29)).is_ok());
    EXPECT_TRUE(days_from_calendar_date(i32::MAX, Month::February, u8(29)).is_err());
}

TEST(Time, WideCalendarYears) {
    EXPECT_EQ(Month(Month::February).days_in(i32(-400)), u8(29));
    EXPECT_EQ(Month(Month::February).days_in(i32(-100)), u8(28));
    for (auto cycles : { i64(-50'000'000'000'000), i64(50'000'000'000'000) }) {
        auto year = i64(1970) + cycles * i64(400);
        auto days = days_from_calendar_date(year, Month::January, u8(1));
        ASSERT_TRUE(days.is_ok());
        EXPECT_EQ(*days, cycles * i64(146'097));
        EXPECT_TRUE(days_from_calendar_date(year, Month::February, u8(29)).is_err());
    }
    for (auto year : { i64::MIN, i64::MAX })
        EXPECT_TRUE(days_from_calendar_date(year, Month::January, u8(1)).is_err());
}

TEST(Time, CalendarDateRejectsUnrepresentableDays) {
    auto minimum = days_from_calendar_date(i32::MIN, Month::January, u8(1)).unwrap();
    auto maximum = days_from_calendar_date(i32::MAX, Month::December, u8(31)).unwrap();
    for (auto days : { i64::MIN, i64::MAX, minimum - i64(1), maximum + i64(1) }) {
        auto date = calendar_date_from_days(days);
        ASSERT_TRUE(date.is_err());
        auto error = date.unwrap_err();
        EXPECT_EQ(error.name(), "days"_str);
        EXPECT_FALSE(error.is_conditional());
    }
}

TEST(Time, DateYearRangeRemainsBounded) {
    for (auto year : { Date::MIN_YEAR, Date::MAX_YEAR }) {
        for (auto ordinal : { u16(1), u16(365) }) {
            auto date = Date::from_ordinal_date(year, ordinal);
            ASSERT_TRUE(date.is_ok());
            EXPECT_EQ(date->year(), year);
            EXPECT_EQ(date->ordinal(), ordinal);
            auto days = days_from_calendar_date(year, date->month(), date->day());
            ASSERT_TRUE(days.is_ok());
            auto instant = OffsetDateTime::from_unix_time(*days * i64(86'400), u32());
            ASSERT_TRUE(instant.is_ok());
            EXPECT_EQ(instant->date(), *date);
        }
    }
    for (auto year : { i32(-10'000), i32(10'000), i32::MIN, i32::MAX }) {
        auto days = days_from_calendar_date(year, Month::January, u8(1));
        ASSERT_TRUE(days.is_ok());
        EXPECT_TRUE(Date::from_calendar_date(year, Month::January, u8(1)).is_err());
        EXPECT_TRUE(Date::from_ordinal_date(year, u16(1)).is_err());
        EXPECT_TRUE(OffsetDateTime::from_unix_time(*days * i64(86'400), u32()).is_err());
    }
}

TEST(Time, TimeComponentRanges) {
    auto last = Time::from_hms_nano(u8(23), u8(59), u8(59), NANOS_PER_SEC - u32(1));
    ASSERT_TRUE(last.is_ok());
    EXPECT_EQ(last->hour(), u8(23));
    EXPECT_EQ(last->minute(), u8(59));
    EXPECT_EQ(last->second(), u8(59));
    EXPECT_EQ(last->nanosecond(), u32(999'999'999));

    EXPECT_TRUE(Time::from_hms_nano(u8(24), u8(), u8(), u32()).is_err());
    EXPECT_TRUE(Time::from_hms_nano(u8(), u8(60), u8(), u32()).is_err());
    EXPECT_TRUE(Time::from_hms_nano(u8(), u8(), u8(60), u32()).is_err());
    EXPECT_TRUE(Time::from_hms_nano(u8(), u8(), u8(), NANOS_PER_SEC).is_err());
}

TEST(Time, UtcOffsetRange) {
    EXPECT_TRUE(UtcOffset::UTC.is_utc());
    EXPECT_EQ(UtcOffset::from_whole_seconds(i32(3'661))->whole_seconds(), i32(3'661));
    EXPECT_EQ(UtcOffset::from_whole_seconds(i32(-3'661))->whole_seconds(), i32(-3'661));
    EXPECT_TRUE(UtcOffset::from_whole_seconds(i32(86'399)).is_ok());
    EXPECT_TRUE(UtcOffset::from_whole_seconds(i32(-86'399)).is_ok());
    EXPECT_TRUE(UtcOffset::from_whole_seconds(i32(86'400)).is_err());
    EXPECT_TRUE(UtcOffset::from_whole_seconds(i32(-86'400)).is_err());
}

TEST(Time, UnixTimestampCalendarBoundaries) {
    auto before_epoch_nanosecond = OffsetDateTime::from_unix_time(i64(-1), u32(999'999'999));
    ASSERT_TRUE(before_epoch_nanosecond.is_ok());
    EXPECT_EQ(before_epoch_nanosecond->date().year(), i32(1969));
    EXPECT_EQ(before_epoch_nanosecond->date().month(), Month::December);
    EXPECT_EQ(before_epoch_nanosecond->date().day(), u8(31));
    EXPECT_EQ(before_epoch_nanosecond->time().hour(), u8(23));
    EXPECT_EQ(before_epoch_nanosecond->time().minute(), u8(59));
    EXPECT_EQ(before_epoch_nanosecond->time().second(), u8(59));
    EXPECT_EQ(before_epoch_nanosecond->time().nanosecond(), u32(999'999'999));

    auto before_epoch_second = OffsetDateTime::from_unix_time(i64(-1), u32());
    ASSERT_TRUE(before_epoch_second.is_ok());
    EXPECT_EQ(before_epoch_second->date(), before_epoch_nanosecond->date());
    EXPECT_EQ(before_epoch_second->time().second(), u8(59));
    EXPECT_EQ(before_epoch_second->time().nanosecond(), u32());

    auto previous_day = OffsetDateTime::from_unix_time(i64(-86'400), u32());
    auto next_day     = OffsetDateTime::from_unix_time(i64(86'400), u32());
    ASSERT_TRUE(previous_day.is_ok());
    ASSERT_TRUE(next_day.is_ok());
    EXPECT_EQ(previous_day->date(), before_epoch_second->date());
    EXPECT_EQ(previous_day->time(), Time {});
    EXPECT_EQ(next_day->date().year(), i32(1970));
    EXPECT_EQ(next_day->date().month(), Month::January);
    EXPECT_EQ(next_day->date().day(), u8(2));

    auto leap_day = OffsetDateTime::from_unix_time(i64(951'782'400), u32(123));
    ASSERT_TRUE(leap_day.is_ok());
    EXPECT_EQ(leap_day->date().year(), i32(2000));
    EXPECT_EQ(leap_day->date().month(), Month::February);
    EXPECT_EQ(leap_day->date().day(), u8(29));
    EXPECT_EQ(leap_day->time().nanosecond(), u32(123));

    EXPECT_TRUE(OffsetDateTime::from_unix_time(i64(), NANOS_PER_SEC).is_err());
    EXPECT_TRUE(OffsetDateTime::from_unix_time(i64::MIN, u32()).is_err());
    EXPECT_TRUE(OffsetDateTime::from_unix_time(i64::MAX, u32()).is_err());
}

TEST(Time, OffsetConversionPreservesInstantAndCrossesCalendarBoundaries) {
    auto utc  = OffsetDateTime::from_unix_time(i64(), u32(123)).unwrap();
    auto east = UtcOffset::from_whole_seconds(i32(3'661)).unwrap();
    auto west = UtcOffset::from_whole_seconds(i32(-1)).unwrap();

    auto eastern = utc.checked_to_offset(east);
    auto western = utc.checked_to_offset(west);
    ASSERT_TRUE(eastern.is_some());
    ASSERT_TRUE(western.is_some());
    EXPECT_EQ(eastern->date(), utc.date());
    EXPECT_EQ(eastern->time().hour(), u8(1));
    EXPECT_EQ(eastern->time().minute(), u8(1));
    EXPECT_EQ(eastern->time().second(), u8(1));
    EXPECT_EQ(western->date().year(), i32(1969));
    EXPECT_EQ(western->date().month(), Month::December);
    EXPECT_EQ(western->date().day(), u8(31));
    EXPECT_EQ(western->time().hour(), u8(23));
    EXPECT_EQ(western->time().minute(), u8(59));
    EXPECT_EQ(western->time().second(), u8(59));
    EXPECT_EQ(eastern->unix_time().seconds, utc.unix_time().seconds);
    EXPECT_EQ(eastern->unix_time().nanoseconds, utc.unix_time().nanoseconds);
    EXPECT_EQ(*eastern, utc);

    auto minimum =
        PlainDateTime::make(Date::from_calendar_date(i32(-9999), Month::January, u8(1)).unwrap(),
                            Time {})
            .assume_utc();
    auto maximum =
        PlainDateTime::make(Date::from_calendar_date(i32(9999), Month::December, u8(31)).unwrap(),
                            Time::from_hms_nano(u8(23), u8(59), u8(59), u32()).unwrap())
            .assume_utc();
    EXPECT_TRUE(minimum.checked_to_offset(west).is_none());
    EXPECT_TRUE(maximum.checked_to_offset(east).is_none());
}

TEST(Time, SystemTimeCalendarInteropIsFallible) {
    auto epoch = rstd::try_from<OffsetDateTime>(SystemTime::unix_epoch());
    ASSERT_TRUE(epoch.is_ok());
    EXPECT_EQ(*epoch, OffsetDateTime::UNIX_EPOCH);

    auto before    = SystemTime::from_unix_time(i64(-1), u32(500'000'000)).unwrap();
    auto converted = rstd::try_from<OffsetDateTime>(before);
    ASSERT_TRUE(converted.is_ok());
    EXPECT_EQ(converted->unix_time().seconds, i64(-1));
    EXPECT_EQ(converted->unix_time().nanoseconds, u32(500'000'000));

    auto out_of_range = SystemTime::from_unix_time(i64(253'402'300'800), u32());
    ASSERT_TRUE(out_of_range.is_some());
    EXPECT_TRUE(rstd::try_from<OffsetDateTime>(*out_of_range).is_err());
}

TEST(Time, LocalDateTimeUsesTheOffsetForItsInstant) {
    auto before = OffsetDateTime::now_utc();
    auto local  = OffsetDateTime::now_local();
    auto after  = OffsetDateTime::now_utc();
    ASSERT_TRUE(local.is_ok());
    EXPECT_GE(*local, before);
    EXPECT_LE(*local, after);
    EXPECT_GE(local->time().hour(), u8());
    EXPECT_LT(local->time().hour(), u8(24));
    EXPECT_LT(local->time().minute(), u8(60));
    EXPECT_LT(local->time().second(), u8(60));
    EXPECT_LT(local->time().nanosecond(), NANOS_PER_SEC);
}

TEST(Time, LocalOffsetLookupIsConsistentAcrossThreads) {
    constexpr int      unset = 100'000;
    auto               fixed = OffsetDateTime::from_unix_time(i64(1'700'000'000), u32()).unwrap();
    std::array<int, 8> offsets;
    offsets.fill(unset);

    std::vector<std::thread> workers;
    workers.reserve(offsets.size());
    for (std::size_t index = 0; index < offsets.size(); ++index) {
        workers.emplace_back([fixed, index, &offsets] {
            auto offset = UtcOffset::local_offset_at(fixed);
            if (offset.is_ok()) offsets[index] = offset->whole_seconds().to_primitive();
        });
    }
    for (auto& worker : workers) worker.join();

    ASSERT_NE(offsets.front(), unset);
    for (auto offset : offsets) EXPECT_EQ(offset, offsets.front());
}
