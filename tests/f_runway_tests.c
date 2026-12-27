/*
The runway: how long money lasts under a scenario, with worked examples, and the
spending it starts from.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

#define F_SPEND 1u
#define F_BILL  2u
#define F_BANK  3u
#define F_DEBT  4u
#define F_PAY   5u
#define F_JAR   6u

static FaustusCurrency f_currency(const char *code) {
  FaustusCurrency currency = FAUSTUS_CURRENCY_NONE;

  F_CHECK(faustus_money_currency_parse(code, &currency));

  return currency;
}

static FaustusDay f_day(int32 year, uint8 month, uint8 day) {
  NexusDateTime date = {0};

  date.year  = year;
  date.month = month;
  date.day   = day;

  return nexus_time_date_to_days(date);
}

static FaustusRhythm f_rhythm(FaustusDay start, uint32 every, FaustusRhythmUnit unit) {
  FaustusRhythm rhythm = {0};

  rhythm.start = start;
  rhythm.every = every;
  rhythm.unit  = unit;

  return rhythm;
}

/* Calendar months. */
static const FaustusPeriodRule *f_months(void) {
  static FaustusPeriodRule rule;

  rule.rhythm = f_rhythm(f_day(2026, 1, 1), 1u, FRU_MONTHS);
  rule.from   = f_day(2026, 1, 1);

  return &rule;
}

static FaustusScenario f_scenario(FaustusAmount money, const FaustusSpending *spending, uint32 spending_count) {
  FaustusScenario scenario = {0};

  scenario.money          = money;
  scenario.spending       = spending;
  scenario.spending_count = spending_count;
  scenario.rules          = f_months();
  scenario.rule_count     = 1u;
  scenario.start          = f_day(2026, 1, 1);
  scenario.paused_until   = FAUSTUS_DAY_NONE;
  scenario.currency       = f_currency("EUR");

  return scenario;
}

static FaustusSpending f_spending(FaustusAmount amount) {
  FaustusSpending spending;

  spending.virtual_account = f_id(F_SPEND);
  spending.amount          = amount;

  return spending;
}

static FaustusSchedule f_schedule(FaustusDay start, uint32 every, FaustusRhythmUnit unit, FaustusAmount amount) {
  FaustusSchedule schedule = {0};

  schedule.id       = f_id(F_BILL);
  schedule.account  = f_id(F_BANK);
  schedule.rhythm   = f_rhythm(start, every, unit);
  schedule.amount   = amount;
  schedule.currency = f_currency("EUR");
  schedule.end      = FAUSTUS_DAY_NONE;

  return schedule;
}

static FaustusCommitment f_commitment(const FaustusSchedule *schedule) {
  FaustusCommitment commitment = {0};

  commitment.schedule = schedule;
  commitment.since    = schedule->rhythm.start;

  return commitment;
}

typedef struct FResult {
  FaustusRunway     runway;
  FaustusRunwayStep steps[24];
  uint32            count;
} FResult;

static FResult f_project(const FaustusScenario *scenario) {
  NexusDataArena arena;
  FResult        result = {0};

  nexus_data_arena_initialize(&arena);
  F_CHECK(faustus_runway_project(&arena, scenario, &result.runway, result.steps, 24u, &result.count) == FF_NONE);
  nexus_data_arena_release(&arena);

  return result;
}

/* EUR 6,000.00 at 1,000.00 a month is the first half of the year. */
static void f_runway_test_spending(void) {
  FaustusSpending spending = f_spending(100000);
  FaustusScenario scenario = f_scenario(600000, &spending, 1u);
  FResult         result   = f_project(&scenario);

  F_CHECK(result.runway.end == f_day(2026, 7, 1));
  F_CHECK(result.runway.months == 6u);
  F_CHECK(result.runway.gap == 0);
  F_CHECK(result.count == 7u);
  F_CHECK(result.steps[0].period.first == f_day(2026, 1, 1) && result.steps[0].period.last == f_day(2026, 1, 31));
  F_CHECK(result.steps[0].left == 500000 && result.steps[5].left == 0 && result.steps[6].left == -100000);

  /* A year wants 6,000.00 more. */
  scenario.target_months = 12u;
  F_CHECK(f_project(&scenario).runway.gap == 600000);
  scenario.target_months = 6u;
  F_CHECK(f_project(&scenario).runway.gap == 0);

  /* The days of January from the 16th on are 16 of 31. */
  spending       = f_spending(310000);
  scenario       = f_scenario(600000, &spending, 1u);
  scenario.start = f_day(2026, 1, 16);
  result         = f_project(&scenario);
  F_CHECK(result.steps[0].period.first == f_day(2026, 1, 16) && result.steps[0].left == 440000);
}

/* An income that keeps up with spending does not run out. */
static void f_runway_test_income(void) {
  FaustusSpending   spending = f_spending(100000);
  FaustusSchedule   pay      = f_schedule(f_day(2026, 1, 1), 1u, FRU_MONTHS, 100000);
  FaustusCommitment commitment;
  FaustusScenario   scenario = f_scenario(10000, &spending, 1u);
  FResult           result;

  pay.id                    = f_id(F_PAY);
  pay.income                = TRUE;
  commitment                = f_commitment(&pay);
  scenario.commitments      = &commitment;
  scenario.commitment_count = 1u;
  scenario.target_months    = 12u;
  result                    = f_project(&scenario);

  F_CHECK(result.runway.end == FAUSTUS_DAY_NONE && result.runway.months == 0u && result.runway.gap == 0);
  F_CHECK(result.count == 24u && result.steps[23].left == 10000);
}

/* A yearly bill falls on its day; a choice lowers or drops it, or the spending. */
static void f_runway_test_bills_and_choices(void) {
  FaustusSchedule     bill       = f_schedule(f_day(2026, 3, 15), 1u, FRU_YEARS, 120000);
  FaustusCommitment   commitment = f_commitment(&bill);
  FaustusScenario     scenario   = f_scenario(100000, NULL, 0u);
  FaustusSpending     spending   = f_spending(100000);
  FaustusRunwayChoice choice;

  scenario.commitments      = &commitment;
  scenario.commitment_count = 1u;
  F_CHECK(f_project(&scenario).runway.end == f_day(2026, 3, 15));
  F_CHECK(f_project(&scenario).runway.months == 2u);

  choice.subject        = f_id(F_BILL);
  choice.amount         = 0;
  scenario.choices      = &choice;
  scenario.choice_count = 1u;
  F_CHECK(f_project(&scenario).runway.end == FAUSTUS_DAY_NONE);

  choice.amount = 50000;
  F_CHECK(f_project(&scenario).runway.end == f_day(2028, 3, 15));

  scenario              = f_scenario(600000, &spending, 1u);
  choice.subject        = f_id(F_SPEND);
  choice.amount         = 50000;
  scenario.choices      = &choice;
  scenario.choice_count = 1u;
  F_CHECK(f_project(&scenario).runway.months == 12u);

  F_CHECK(faustus_runway_would(&choice, 1u, f_id(F_SPEND), 70000) == 50000);
  F_CHECK(faustus_runway_would(&choice, 1u, f_id(F_SPEND), 30000) == 30000);
  F_CHECK(faustus_runway_would(&choice, 1u, f_id(F_JAR), 70000) == 70000);
}

/* What is open from before the start is paid at once, and what is paid early is not paid again. */
static void f_runway_test_open(void) {
  FaustusSchedule   bill       = f_schedule(f_day(2025, 12, 15), 1u, FRU_MONTHS, 10000);
  FaustusCommitment commitment = f_commitment(&bill);
  FaustusExpected   kept       = {0};
  FaustusScenario   scenario   = f_scenario(100000, NULL, 0u);
  FResult           result;

  kept.schedule   = bill.id;
  kept.due        = f_day(2026, 1, 15);
  kept.day        = f_day(2026, 1, 15);
  kept.amount     = 10000;
  kept.settled    = 10000;
  commitment.kept = &kept;

  commitment.kept_count     = 1u;
  scenario.commitments      = &commitment;
  scenario.commitment_count = 1u;
  result                    = f_project(&scenario);

  /* December's, still open, and no January. */
  F_CHECK(result.steps[0].left == 90000 && result.steps[1].left == 80000);
}

/* A required payment follows its terms until the debt is repaid; a pause moves it. */
static void f_runway_test_debts(void) {
  FaustusDebtTerms  terms    = {0};
  FaustusRunwayDebt debt     = {0};
  FaustusScenario   scenario = f_scenario(100000, NULL, 0u);
  FaustusSchedule   repays   = f_schedule(f_day(2026, 1, 15), 1u, FRU_MONTHS, 20000);
  FaustusCommitment commitment;
  FResult           result;

  terms.debt      = f_id(F_DEBT);
  terms.rhythm    = f_rhythm(f_day(2026, 1, 15), 1u, FRU_MONTHS);
  terms.payment   = 20000;
  terms.from      = f_day(2026, 1, 15);
  debt.terms      = &terms;
  debt.term_count = 1u;
  debt.owed       = 50000;
  debt.currency   = f_currency("EUR");

  /* Its schedule would go on for ever, and is passed over. */
  repays.to_account         = f_id(F_DEBT);
  repays.repays             = TRUE;
  commitment                = f_commitment(&repays);
  scenario.commitments      = &commitment;
  scenario.commitment_count = 1u;
  scenario.debts            = &debt;
  scenario.debt_count       = 1u;
  result                    = f_project(&scenario);
  F_CHECK(result.runway.end == FAUSTUS_DAY_NONE);
  F_CHECK(result.steps[0].left == 80000 && result.steps[2].left == 50000 && result.steps[3].left == 50000);

  scenario.paused_until = f_day(2026, 3, 31);
  result                = f_project(&scenario);
  F_CHECK(result.steps[2].left == 100000 && result.steps[3].left == 80000);

  /* Owed to the owner: it comes in. */
  scenario.paused_until = FAUSTUS_DAY_NONE;
  debt.is_claim         = TRUE;
  result                = f_project(&scenario);
  F_CHECK(result.steps[0].left == 120000 && result.steps[5].left == 150000);
}

/* Single amounts fall on their days, and another currency is taken at its rate. */
static void f_runway_test_amounts_and_rates(void) {
  FaustusSchedule   bill       = f_schedule(f_day(2026, 1, 10), 1u, FRU_YEARS, 10000);
  FaustusCommitment commitment = f_commitment(&bill);
  FaustusScenario   scenario   = f_scenario(100000, NULL, 0u);
  FaustusSingle     amounts[2];
  FaustusRate       rate = {0};
  NexusDataArena    arena;
  FaustusRunway     runway;
  uint32            count = 0u;
  FResult           result;

  amounts[0].day    = f_day(2026, 2, 1);
  amounts[0].amount = 500000;
  amounts[1].day    = f_day(2026, 3, 1);
  amounts[1].amount = -30000;

  bill.currency             = f_currency("USD");
  scenario.commitments      = &commitment;
  scenario.commitment_count = 1u;
  scenario.amounts          = amounts;
  scenario.amount_count     = 2u;

  nexus_data_arena_initialize(&arena);
  F_CHECK(faustus_runway_project(&arena, &scenario, &runway, NULL, 0u, &count) == FF_CURRENCY_UNKNOWN);
  nexus_data_arena_release(&arena);

  rate.from           = bill.currency;
  rate.to             = scenario.currency;
  rate.value          = 50000000 /* one for half */;
  scenario.rates      = &rate;
  scenario.rate_count = 1u;
  result              = f_project(&scenario);
  F_CHECK(result.steps[0].left == 95000 && result.steps[1].left == 595000 && result.steps[2].left == 565000);
}

static void f_runway_test_history(void) {
  FaustusPeriod periods[13];
  uint32        count = 0u;
  FaustusDay    today = f_day(2026, 3, 10);

  F_CHECK(faustus_runway_history(f_months(), 1u, f_day(2025, 10, 15), today, periods, 13u, &count) == FF_NONE);
  F_CHECK(count == 4u && periods[0].first == f_day(2025, 11, 1) && periods[3].last == f_day(2026, 2, 28));

  F_CHECK(faustus_runway_history(f_months(), 1u, f_day(2020, 1, 1), today, periods, 13u, &count) == FF_NONE);
  F_CHECK(count == 12u && periods[0].first == f_day(2025, 3, 1) && periods[11].first == f_day(2026, 2, 1));

  F_CHECK(faustus_runway_history(f_months(), 1u, FAUSTUS_DAY_NONE, today, periods, 13u, &count) == FF_NONE);
  F_CHECK(count == 0u);

  F_CHECK(faustus_runway_average(1000, 3u) == 333 && faustus_runway_average(1001, 2u) == 501 && faustus_runway_average(-5, 2u) == 0);
}

/* Fixed buckets are what gets spent: a weekly 80.00 is 52 of them in 12 months. */
static void f_runway_test_budgeted(void) {
  FaustusBucket   buckets[3] = {0};
  FaustusRules    rules      = {0};
  FaustusSpending spending[3];
  uint32          count = 0u;

  buckets[0].virtual_account = f_id(F_SPEND);
  buckets[0].kind            = FBK_FIXED;
  buckets[0].amount          = 40000;
  buckets[1].virtual_account = f_id(F_SPEND);
  buckets[1].kind            = FBK_FIXED;
  buckets[1].amount          = 8000;
  buckets[1].own_period      = f_rhythm(f_day(2026, 1, 5), 1u, FRU_WEEKS);
  buckets[2].virtual_account = f_id(F_JAR);
  buckets[2].kind            = FBK_PERCENT;
  buckets[2].points          = 1000u;

  rules.buckets      = buckets;
  rules.bucket_count = 3u;
  rules.periods      = f_months();
  rules.period_count = 1u;

  F_CHECK(faustus_runway_budgeted(&rules, spending, 3u, &count) == FF_NONE);
  F_CHECK(count == 1u && spending[0].amount == 40000 + 34667);
}

int main(void) {
  f_runway_test_spending();
  f_runway_test_income();
  f_runway_test_bills_and_choices();
  f_runway_test_open();
  f_runway_test_debts();
  f_runway_test_amounts_and_rates();
  f_runway_test_history();
  f_runway_test_budgeted();

  return 0;
}
