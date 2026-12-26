/* The budget's periods: which one a day is in, and amounts seen per week, month and year. */
#include <nexus.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

static FaustusDay f_day(const char *text) {
  NexusDateTime date;

  F_CHECK(nexus_time_date_parse(text, &date));

  return nexus_time_date_to_days(date);
}

static FaustusPeriodRule f_rule(const char *start, uint32 every, FaustusRhythmUnit unit, const char *from) {
  FaustusPeriodRule rule;

  rule.rhythm.start = f_day(start);
  rule.rhythm.every = every;
  rule.rhythm.unit  = unit;
  rule.from         = f_day(from);

  return rule;
}

/* The period a day is in runs from first to last. */
static void f_period_check(const FaustusPeriodRule *rules, uint32 count, const char *day, const char *first, const char *last) {
  FaustusPeriod period;

  F_CHECK(faustus_period_containing(rules, count, f_day(day), &period) == FF_NONE);
  F_CHECK(period.first == f_day(first));
  F_CHECK(period.last == f_day(last));
}

static void f_month_end_test(void) {
  FaustusPeriodRule rule = f_rule("2026-01-31", 1u, FRU_MONTHS, "2026-01-31");

  f_period_check(&rule, 1u, "2026-02-15", "2026-01-31", "2026-02-27");
  f_period_check(&rule, 1u, "2026-02-28", "2026-02-28", "2026-03-30");
  /* Counted from the start, so February does not pull the 31st down for good. */
  f_period_check(&rule, 1u, "2026-03-31", "2026-03-31", "2026-04-29");
  f_period_check(&rule, 1u, "2028-02-29", "2028-02-29", "2028-03-30");
  f_period_check(&rule, 1u, "2025-12-15", "2025-11-30", "2025-12-30");
}

static void f_week_test(void) {
  FaustusPeriodRule week  = f_rule("2026-12-28", 1u, FRU_WEEKS, "2026-12-28");
  FaustusPeriodRule weeks = f_rule("2026-12-28", 4u, FRU_WEEKS, "2026-12-28");

  f_period_check(&week, 1u, "2027-01-01", "2026-12-28", "2027-01-03");
  f_period_check(&week, 1u, "2026-12-27", "2026-12-21", "2026-12-27");
  f_period_check(&weeks, 1u, "2027-01-24", "2026-12-28", "2027-01-24");
  f_period_check(&weeks, 1u, "2027-12-31", "2027-12-27", "2028-01-23");
}

static void f_change_test(void) {
  FaustusPeriodRule rules[3];

  rules[0] = f_rule("2026-01-01", 1u, FRU_MONTHS, "2026-01-01");

  /* To the 23rd on the 10th: the open period ends the day before the 23rd comes round. */
  rules[1] = f_rule("2026-12-23", 1u, FRU_MONTHS, "2026-12-10");
  f_period_check(rules, 2u, "2026-11-15", "2026-11-01", "2026-11-30");
  f_period_check(rules, 2u, "2026-12-01", "2026-12-01", "2026-12-22");
  f_period_check(rules, 2u, "2026-12-23", "2026-12-23", "2027-01-22");

  /* After this month's 23rd it comes round in January, and the open period is long. */
  rules[1] = f_rule("2026-12-23", 1u, FRU_MONTHS, "2026-12-26");
  f_period_check(rules, 2u, "2026-12-26", "2026-12-01", "2027-01-22");
  f_period_check(rules, 2u, "2027-01-23", "2027-01-23", "2027-02-22");

  /* On the 23rd itself it comes round that day. */
  rules[1] = f_rule("2026-12-23", 1u, FRU_MONTHS, "2026-12-23");
  f_period_check(rules, 2u, "2026-12-22", "2026-12-01", "2026-12-22");
  f_period_check(rules, 2u, "2026-12-23", "2026-12-23", "2027-01-22");

  /* A second change before the first takes effect replaces it. */
  rules[1] = f_rule("2026-12-23", 1u, FRU_MONTHS, "2026-12-10");
  rules[2] = f_rule("2026-12-15", 1u, FRU_MONTHS, "2026-12-12");
  f_period_check(rules, 3u, "2026-12-12", "2026-12-01", "2026-12-14");
  f_period_check(rules, 3u, "2026-12-23", "2026-12-15", "2027-01-14");

  /* Changing back before it takes effect leaves no trace. */
  rules[1] = f_rule("2026-12-23", 1u, FRU_MONTHS, "2026-12-26");
  rules[2] = f_rule("2026-01-01", 1u, FRU_MONTHS, "2026-12-27");
  f_period_check(rules, 3u, "2026-12-27", "2026-12-01", "2026-12-31");

  /* A change in the stretched period keeps its first day. */
  rules[2] = f_rule("2027-01-05", 1u, FRU_MONTHS, "2027-01-02");
  f_period_check(rules, 3u, "2027-01-02", "2026-12-01", "2027-01-04");

  /* A change after an earlier one took effect. */
  rules[1] = f_rule("2026-12-23", 1u, FRU_MONTHS, "2026-12-10");
  rules[2] = f_rule("2027-01-05", 1u, FRU_MONTHS, "2026-12-30");
  f_period_check(rules, 3u, "2026-12-12", "2026-12-01", "2026-12-22");
  f_period_check(rules, 3u, "2026-12-30", "2026-12-23", "2027-01-04");
  f_period_check(rules, 3u, "2027-01-05", "2027-01-05", "2027-02-04");

  /* From months to weeks. */
  rules[1] = f_rule("2026-12-28", 1u, FRU_WEEKS, "2026-12-26");
  f_period_check(rules, 2u, "2026-12-26", "2026-12-01", "2026-12-27");
  f_period_check(rules, 2u, "2026-12-28", "2026-12-28", "2027-01-03");

  /* From weeks to months: the open week stretches to the new day. */
  rules[0] = f_rule("2026-12-07", 1u, FRU_WEEKS, "2026-12-07");
  rules[1] = f_rule("2027-01-01", 1u, FRU_MONTHS, "2026-12-10");
  f_period_check(rules, 2u, "2026-12-06", "2026-11-30", "2026-12-06");
  f_period_check(rules, 2u, "2026-12-20", "2026-12-07", "2026-12-31");
  f_period_check(rules, 2u, "2027-01-01", "2027-01-01", "2027-01-31");
}

static void f_refusal_test(void) {
  FaustusPeriodRule rule = f_rule("2026-01-01", 1u, FRU_MONTHS, "2026-01-01");
  FaustusPeriod     period;

  period.first = 0;

  rule.rhythm.every = 0u;
  F_CHECK(faustus_period_containing(&rule, 1u, f_day("2026-05-01"), &period) == FF_RHYTHM_INVALID);
  rule.rhythm.every = 1u;
  rule.rhythm.unit  = FRU_YEARS;
  F_CHECK(faustus_period_containing(&rule, 1u, f_day("2026-05-01"), &period) == FF_RHYTHM_INVALID);
  rule.rhythm.unit = FRU_MONTHS;
  F_CHECK(faustus_period_containing(&rule, 1u, f_day("9999-12-15"), &period) == FF_OVERFLOW);
  F_CHECK(faustus_period_containing(&rule, 1u, f_day("9999-12-31") + 1, &period) == FF_OVERFLOW);
  F_CHECK(period.first == 0);
}

static uint32 f_starts(const char *start, uint32 every, FaustusRhythmUnit unit, const char *first, const char *last) {
  FaustusRhythm rhythm;
  FaustusPeriod stretch;

  rhythm.start  = f_day(start);
  rhythm.every  = every;
  rhythm.unit   = unit;
  stretch.first = f_day(first);
  stretch.last  = f_day(last);

  return faustus_period_starts(&rhythm, stretch);
}

static void f_starts_test(void) {
  /* EUR 80 a week is EUR 320 or 400 a month: by the Mondays in it. */
  F_CHECK(f_starts("2026-01-05", 1u, FRU_WEEKS, "2026-11-01", "2026-11-30") == 5u);
  F_CHECK(f_starts("2026-01-05", 1u, FRU_WEEKS, "2026-12-01", "2026-12-31") == 4u);
  F_CHECK(f_starts("2026-01-31", 1u, FRU_MONTHS, "2026-02-01", "2026-02-28") == 1u);
  F_CHECK(f_starts("2026-03-15", 1u, FRU_YEARS, "2027-03-15", "2027-03-15") == 1u);
  F_CHECK(f_starts("2026-03-15", 1u, FRU_YEARS, "2027-03-16", "2028-03-14") == 0u);
  F_CHECK(f_starts("2026-01-15", 1u, FRU_MONTH_END, "2026-02-01", "2026-03-31") == 2u);
  F_CHECK(f_starts("2026-01-01", 10u, FRU_DAYS, "2026-01-01", "2026-01-31") == 4u);

  /* None starts before the rhythm does. */
  F_CHECK(f_starts("2026-12-14", 1u, FRU_WEEKS, "2026-12-01", "2026-12-31") == 3u);
  F_CHECK(f_starts("2027-01-04", 1u, FRU_WEEKS, "2026-12-01", "2026-12-31") == 0u);
  F_CHECK(f_starts("2026-01-05", 0u, FRU_WEEKS, "2026-11-01", "2026-11-30") == 0u);
}

static FaustusAmount f_view(FaustusAmount amount, uint32 every, FaustusRhythmUnit unit, FaustusView view) {
  FaustusRhythm rhythm;
  FaustusAmount shown = 0;

  rhythm.start = f_day("2026-01-01");
  rhythm.every = every;
  rhythm.unit  = unit;
  F_CHECK(faustus_period_view_amount(amount, &rhythm, view, &shown) == FF_NONE);

  return shown;
}

static void f_view_test(void) {
  FaustusRhythm rhythm;
  FaustusAmount shown = 7;

  F_CHECK(f_view(8000, 1u, FRU_WEEKS, FV_MONTH) == 34667);
  F_CHECK(f_view(8000, 1u, FRU_WEEKS, FV_YEAR) == 416000);
  F_CHECK(f_view(60000, 1u, FRU_YEARS, FV_MONTH) == 5000);
  F_CHECK(f_view(5200, 1u, FRU_MONTHS, FV_WEEK) == 1200);
  F_CHECK(f_view(5000, 1u, FRU_MONTHS, FV_QUARTER) == 15000);
  F_CHECK(f_view(1000, 4u, FRU_WEEKS, FV_YEAR) == 13000);
  F_CHECK(f_view(700, 7u, FRU_DAYS, FV_WEEK) == 700);
  F_CHECK(f_view(3000, 3u, FRU_MONTH_END, FV_MONTH) == 1000);
  /* Half a cent goes away from zero. */
  F_CHECK(f_view(6, 1u, FRU_YEARS, FV_MONTH) == 1);
  F_CHECK(f_view(-6, 1u, FRU_YEARS, FV_MONTH) == -1);

  rhythm.start = f_day("2026-01-01");
  rhythm.every = 1u;
  rhythm.unit  = FRU_WEEKS;
  F_CHECK(faustus_period_view_amount(INT64_MAX_VAL, &rhythm, FV_YEAR, &shown) == FF_OVERFLOW);
  rhythm.every = 0u;
  F_CHECK(faustus_period_view_amount(100, &rhythm, FV_YEAR, &shown) == FF_RHYTHM_INVALID);
  F_CHECK(shown == 7);
}

static void f_year_test(void) {
  FaustusPeriodRule rule = f_rule("2026-01-01", 1u, FRU_MONTHS, "2026-01-01");
  FaustusPeriod     periods[64];
  uint32            count = 0u;

  F_CHECK(faustus_period_year(&rule, 1u, f_day("2026-12-01"), periods, 64u, &count) == FF_NONE);
  F_CHECK(count == 12u);
  F_CHECK(periods[0].first == f_day("2026-12-01"));
  F_CHECK(periods[11].first == f_day("2027-11-01"));
  F_CHECK(periods[11].last == f_day("2027-11-30"));

  /* One that began before the day does not start within the year. */
  F_CHECK(faustus_period_year(&rule, 1u, f_day("2026-12-26"), periods, 64u, &count) == FF_NONE);
  F_CHECK(count == 12u);
  F_CHECK(periods[0].first == f_day("2027-01-01"));

  /* A year of weeks holds 53 of them when one starts on its first and its last day. */
  rule = f_rule("2026-12-28", 1u, FRU_WEEKS, "2026-12-28");
  F_CHECK(faustus_period_year(&rule, 1u, f_day("2026-12-28"), periods, 64u, &count) == FF_NONE);
  F_CHECK(count == 53u);
  F_CHECK(periods[52].first == f_day("2027-12-27"));

  count = 0u;
  F_CHECK(faustus_period_year(&rule, 1u, f_day("2026-12-28"), periods, 4u, &count) == FF_CAPACITY);
  F_CHECK(count == 53u);
}

int main(void) {
  f_month_end_test();
  f_week_test();
  f_change_test();
  f_refusal_test();
  f_starts_test();
  f_view_test();
  f_year_test();

  return 0;
}
