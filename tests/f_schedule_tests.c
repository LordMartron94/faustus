/* Schedules: the days something repeats on, its price over time, and what settles it. */
#include <nexus.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

#define F_EXPECTED_CAPACITY 64u

static FaustusDay f_day(const char *text) {
  NexusDateTime date;

  F_CHECK(nexus_time_date_parse(text, &date));

  return nexus_time_date_to_days(date);
}

static NexusUUID f_id(uint32 number) {
  return nexus_uint128_make((uint64)number, (uint64)0x4000u);
}

/* EUR 900 of rent from the current account. */
static FaustusSchedule f_schedule(const char *start, uint32 every, FaustusRhythmUnit unit) {
  FaustusSchedule schedule;
  NexusUUID       none = nexus_identity_uuid_nil();

  schedule.id              = f_id(1u);
  schedule.party           = none;
  schedule.account         = f_id(2u);
  schedule.to_account      = none;
  schedule.virtual_account = none;
  schedule.category        = none;

  schedule.rhythm.start = f_day(start);
  schedule.rhythm.every = every;
  schedule.rhythm.unit  = unit;
  schedule.amount       = 90000;

  F_CHECK(faustus_money_currency_parse("EUR", &schedule.currency));

  schedule.end       = FAUSTUS_DAY_NONE;
  schedule.count     = 0u;
  schedule.shift     = FWS_NONE;
  schedule.estimated = FALSE;
  schedule.income    = FALSE;

  return schedule;
}

static FaustusCommitment f_commitment(const FaustusSchedule *schedule) {
  FaustusCommitment commitment;

  commitment.schedule    = schedule;
  commitment.prices      = NULL;
  commitment.kept        = NULL;
  commitment.price_count = 0u;
  commitment.kept_count  = 0u;

  return commitment;
}

/* The expected days within a stretch are exactly these, a space between two. */
static void f_days_check(const FaustusSchedule *schedule, const char *from, const char *through, const char *days) {
  FaustusCommitment commitment = f_commitment(schedule);
  FaustusExpected   expected[F_EXPECTED_CAPACITY];
  uint32            count = 0u;
  uint32            index;

  F_CHECK(faustus_schedule_expected(&commitment, f_day(from), f_day(through), expected, F_EXPECTED_CAPACITY, &count) == FF_NONE);
  F_CHECK(count == (uint32)((nexus_strings_string_length_get(days) + 1u) / NEXUS_TIME_DATE_TEXT_CAPACITY));

  for (index = 0u; index < count; index++) {
    char text[NEXUS_TIME_DATE_TEXT_CAPACITY] = {0};

    nexus_memory_bytes_copy(days + ((uint_large)index * NEXUS_TIME_DATE_TEXT_CAPACITY), text, NEXUS_TIME_DATE_TEXT_CAPACITY - 1u);
    F_CHECK(expected[index].day == f_day(text));
  }
}

static void f_rhythm_test(void) {
  FaustusSchedule days      = f_schedule("2026-12-20", 10u, FRU_DAYS);
  FaustusSchedule weeks     = f_schedule("2026-12-28", 2u, FRU_WEEKS);
  FaustusSchedule months    = f_schedule("2027-01-31", 1u, FRU_MONTHS);
  FaustusSchedule quarters  = f_schedule("2026-11-30", 3u, FRU_MONTHS);
  FaustusSchedule years     = f_schedule("2028-02-29", 1u, FRU_YEARS);
  FaustusSchedule month_end = f_schedule("2027-01-15", 1u, FRU_MONTH_END);

  f_days_check(&days, "2026-12-01", "2027-01-19", "2026-12-20 2026-12-30 2027-01-09 2027-01-19");
  f_days_check(&weeks, "2027-01-01", "2027-02-07", "2027-01-11 2027-01-25");
  /* A shorter month takes its last day, and the 31st comes back after it. */
  f_days_check(&months, "2027-01-01", "2027-04-30", "2027-01-31 2027-02-28 2027-03-31 2027-04-30");
  f_days_check(&quarters, "2026-11-30", "2027-05-31", "2026-11-30 2027-02-28 2027-05-30");
  f_days_check(&years, "2028-01-01", "2032-12-31", "2028-02-29 2029-02-28 2030-02-28 2031-02-28 2032-02-29");
  f_days_check(&month_end, "2027-01-01", "2027-04-30", "2027-01-31 2027-02-28 2027-03-31 2027-04-30");
}

static void f_end_test(void) {
  FaustusSchedule schedule = f_schedule("2027-01-01", 1u, FRU_MONTHS);

  schedule.count = 3u;
  f_days_check(&schedule, "2027-02-01", "2027-12-31", "2027-02-01 2027-03-01");

  schedule.count = 0u;
  schedule.end   = f_day("2027-03-01");
  f_days_check(&schedule, "2026-01-01", "2027-12-31", "2027-01-01 2027-02-01 2027-03-01");

  schedule.end = f_day("2027-02-28");
  f_days_check(&schedule, "2026-01-01", "2027-12-31", "2027-01-01 2027-02-01");
}

/* 1 May 2027 is a Saturday, 1 August 2027 a Sunday. */
static void f_weekend_test(void) {
  FaustusSchedule   schedule   = f_schedule("2027-05-01", 3u, FRU_MONTHS);
  FaustusCommitment commitment = f_commitment(&schedule);
  FaustusExpected   expected[F_EXPECTED_CAPACITY];
  uint32            count = 0u;

  schedule.shift = FWS_BEFORE;
  f_days_check(&schedule, "2027-05-01", "2027-08-01", "2027-04-30 2027-07-30");

  schedule.shift = FWS_AFTER;
  f_days_check(&schedule, "2027-05-01", "2027-08-01", "2027-05-03 2027-08-02");

  /* The rhythm's day names the occurrence and says what is within. */
  F_CHECK(faustus_schedule_expected(&commitment, f_day("2027-05-01"), f_day("2027-05-01"), expected, F_EXPECTED_CAPACITY, &count) == FF_NONE);
  F_CHECK(count == 1u && expected[0].due == f_day("2027-05-01") && expected[0].day == f_day("2027-05-03"));
}

/* A price ahead reaches what is due from its day; what is kept replaces its occurrence. */
static void f_price_and_kept_test(void) {
  FaustusSchedule   schedule   = f_schedule("2027-01-01", 1u, FRU_MONTHS);
  FaustusCommitment commitment = f_commitment(&schedule);
  FaustusExpected   expected[F_EXPECTED_CAPACITY];
  FaustusPrice      prices[2];
  FaustusExpected   kept[3] = {{0}};
  FaustusExpected  *listed  = NULL;
  NexusDataArena    arena;
  uint32            count = 0u;

  prices[0].from   = f_day("2027-04-01");
  prices[0].amount = 99000;
  prices[1].from   = f_day("2027-02-15");
  prices[1].amount = 95000;

  /* February paid, March alone moved and another amount, a payment the rhythm no longer names. */
  kept[0].due     = f_day("2027-02-01");
  kept[0].day     = FAUSTUS_DAY_NONE;
  kept[0].settled = 90000;
  kept[1].due     = f_day("2027-03-01");
  kept[1].day     = f_day("2027-03-09");
  kept[1].amount  = 12345;
  kept[2].due     = f_day("2027-01-15");
  kept[2].day     = f_day("2027-01-15");
  kept[2].amount  = 500;
  kept[2].skipped = TRUE;

  commitment.prices      = prices;
  commitment.price_count = 2u;
  commitment.kept        = kept;
  commitment.kept_count  = 3u;

  F_CHECK(faustus_schedule_expected(&commitment, f_day("2027-01-01"), f_day("2027-05-01"), expected, F_EXPECTED_CAPACITY, &count) == FF_NONE);
  F_CHECK(count == 6u);
  F_CHECK(expected[0].amount == 90000 && faustus_schedule_lacking(&expected[0]) == 90000);
  F_CHECK(expected[1].due == f_day("2027-01-15") && faustus_schedule_lacking(&expected[1]) == 0);
  F_CHECK(expected[2].amount == 90000 && faustus_schedule_lacking(&expected[2]) == 0);
  F_CHECK(expected[3].day == f_day("2027-03-09") && expected[3].amount == 12345);
  F_CHECK(expected[4].amount == 99000 && expected[5].amount == 99000);

  F_CHECK(faustus_schedule_expected(&commitment, f_day("2027-01-01"), f_day("2027-05-01"), expected, 2u, &count) == FF_CAPACITY);
  F_CHECK(count == 6u);

  /* The same list without a capacity to guess, and with what was kept from before the days changed when asked. */
  nexus_data_arena_initialize(&arena);
  commitment.since = f_day("2027-02-01");
  F_CHECK(faustus_schedule_expected_list(&arena, &commitment, commitment.since, f_day("2027-05-01"), FALSE, &listed, &count) == FF_NONE);
  F_CHECK(count == 4u && listed[0].due == f_day("2027-02-01"));
  F_CHECK(faustus_schedule_expected_list(&arena, &commitment, commitment.since, f_day("2027-05-01"), TRUE, &listed, &count) == FF_NONE);
  F_CHECK(count == 5u && listed[0].due == f_day("2027-01-15"));
  nexus_data_arena_release(&arena);
}

static void f_refused_test(void) {
  FaustusSchedule schedule = f_schedule("2027-01-01", 0u, FRU_MONTHS);

  F_CHECK(faustus_schedule_check(&schedule) == FF_RHYTHM_INVALID);

  schedule     = f_schedule("2027-01-01", 1u, FRU_MONTHS);
  schedule.end = f_day("2026-12-31");
  F_CHECK(faustus_schedule_check(&schedule) == FF_RHYTHM_INVALID);

  schedule        = f_schedule("2027-01-01", 1u, FRU_MONTHS);
  schedule.amount = 0;
  F_CHECK(faustus_schedule_check(&schedule) == FF_AMOUNT_ZERO);

  schedule            = f_schedule("2027-01-01", 1u, FRU_MONTHS);
  schedule.to_account = schedule.account;
  F_CHECK(faustus_schedule_check(&schedule) == FF_SAME_PLACE);

  schedule.to_account = f_id(3u);
  F_CHECK(faustus_schedule_check(&schedule) == FF_NONE);
}

/* The one action: the lines of a payment pass the ledger's own checks and settle the occurrence. */
static void f_settle_test(void) {
  static const FaustusAmount amounts[] = {90000, 30000};
  FaustusSchedule            schedule  = f_schedule("2027-01-01", 1u, FRU_MONTHS);
  FaustusCommitment          commitment;
  FaustusExpected            expected;

  FaustusAccount        account = {{0}};
  FaustusVirtualAccount unassigned;
  FaustusChart          chart = {0};

  FaustusLine        lines[FAUSTUS_SCHEDULE_LINES];
  FaustusTransaction payment;
  uint32             count = 0u;
  uint32             index;

  account.id             = schedule.account;
  account.kind           = FAK_MONEY;
  account.counted        = TRUE;
  account.currencies     = &schedule.currency;
  account.currency_count = 1u;
  unassigned.id          = faustus_ledger_unassigned_id();
  unassigned.closed      = FALSE;

  chart.accounts              = &account;
  chart.account_count         = 1u;
  chart.virtual_accounts      = &unassigned;
  chart.virtual_account_count = 1u;

  commitment = f_commitment(&schedule);
  F_CHECK(faustus_schedule_expected(&commitment, schedule.rhythm.start, schedule.rhythm.start, &expected, 1u, &count) == FF_NONE);

  /* Whole, and in part. */
  for (index = 0u; index < 2u; index++) {
    F_CHECK(faustus_schedule_lines(&schedule, &chart, amounts[index], f_day("2027-01-02"), lines) == FF_NONE);
    faustus_ledger_transaction_init(&payment, f_id(9u), f_day("2027-01-02"), lines, FAUSTUS_SCHEDULE_LINES);
    F_CHECK(faustus_ledger_transaction_check(&chart, &payment, NULL) == FF_NONE);
    F_CHECK(lines[0].amount == -amounts[index] && lines[0].moved == payment.day);
    F_CHECK(faustus_schedule_paid(&schedule, &payment) == amounts[index]);
    F_CHECK(faustus_schedule_settle_check(&schedule, &expected, &payment, 0, amounts[index]) == FF_NONE);
  }

  /* It holds 30000, of which 20000 settle something else. */
  F_CHECK(faustus_schedule_settle_check(&schedule, &expected, &payment, 20000, 10001) == FF_SETTLE_OVER);
  F_CHECK(faustus_schedule_settle_check(&schedule, &expected, &payment, 20000, 10000) == FF_NONE);

  expected.settled = 90000;
  F_CHECK(faustus_schedule_settle_check(&schedule, &expected, &payment, 0, 1) == FF_NOT_OPEN);

  expected.settled = 0;
  schedule.account = f_id(3u);
  F_CHECK(faustus_schedule_settle_check(&schedule, &expected, &payment, 0, 1) == FF_SETTLE_UNFIT);

  schedule.account = account.id;
  payment.flags    = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(faustus_schedule_paid(&schedule, &payment) == 0);

  payment.flags   = 0u;
  schedule.income = TRUE;
  F_CHECK(faustus_schedule_paid(&schedule, &payment) == 0);
  F_CHECK(faustus_schedule_lines(&schedule, &chart, 500, f_day("2027-01-02"), lines) == FF_NONE);
  F_CHECK(faustus_schedule_paid(&schedule, &payment) == 500);
}

static void f_match_test(void) {
  FaustusSchedule    schedule = f_schedule("2027-01-01", 1u, FRU_MONTHS);
  FaustusExpected    expected = {{0}};
  FaustusLine        lines[2];
  FaustusTransaction payment;

  expected.day    = f_day("2027-01-01");
  expected.amount = schedule.amount;

  lines[0] = faustus_ledger_line_money(schedule.account, nexus_identity_uuid_nil(), schedule.currency, -90000, f_day("2027-01-01"));
  lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), schedule.currency, 90000);
  faustus_ledger_transaction_init(&payment, f_id(9u), f_day("2027-01-06"), lines, 2u);

  F_CHECK(faustus_schedule_match(&schedule, &expected, &payment));

  payment.day = f_day("2027-01-07");
  F_CHECK(!faustus_schedule_match(&schedule, &expected, &payment));

  /* Another amount only for an estimate, or from the same party. */
  payment.day     = f_day("2026-12-27");
  lines[0].amount = -95000;
  F_CHECK(!faustus_schedule_match(&schedule, &expected, &payment));

  schedule.estimated = TRUE;
  F_CHECK(faustus_schedule_match(&schedule, &expected, &payment));
  lines[0].amount = -20000;
  F_CHECK(!faustus_schedule_match(&schedule, &expected, &payment));

  schedule.estimated = FALSE;
  lines[0].amount    = -95000;
  schedule.party     = f_id(4u);
  payment.party      = f_id(4u);
  F_CHECK(faustus_schedule_match(&schedule, &expected, &payment));

  lines[0].amount = -90000;
  payment.party   = f_id(5u);
  F_CHECK(!faustus_schedule_match(&schedule, &expected, &payment));

  payment.party    = nexus_identity_uuid_nil();
  expected.skipped = TRUE;
  F_CHECK(!faustus_schedule_match(&schedule, &expected, &payment));

  /* A bill in the schedule's currency, paid from an account of another one, is paid with what it said. */
  expected.skipped         = FALSE;
  lines[0].billed_amount   = lines[0].amount;
  lines[0].billed_currency = schedule.currency;
  lines[0].currency        = schedule.currency + 1u;
  lines[0].amount          = -83000;
  F_CHECK(faustus_schedule_paid(&schedule, &payment) == 90000);
  F_CHECK(faustus_schedule_match(&schedule, &expected, &payment));
  lines[0].billed_currency = FAUSTUS_CURRENCY_NONE;
  lines[0].billed_amount   = 0;
  F_CHECK(faustus_schedule_paid(&schedule, &payment) == 0);
}

int main(void) {
  f_rhythm_test();
  f_end_test();
  f_weekend_test();
  f_price_and_kept_test();
  f_refused_test();
  f_settle_test();
  f_match_test();

  return 0;
}
