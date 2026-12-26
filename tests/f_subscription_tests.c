/* Subscriptions: the last day to cancel, what they cost, and what a cancellation leaves. */
#include <nexus.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

static FaustusDay f_day(const char *text) {
  NexusDateTime date;

  F_CHECK(nexus_time_date_parse(text, &date));

  return nexus_time_date_to_days(date);
}

static FaustusRhythm f_every(uint32 every, FaustusRhythmUnit unit) {
  FaustusRhythm rhythm;

  rhythm.start = 0;
  rhythm.every = every;
  rhythm.unit  = unit;

  return rhythm;
}

/* What is renewing on term_end with a notice period has this last day to cancel, asked on today. */
static void f_cancel_by_check(const char *term_end, FaustusRhythm notice, FaustusRhythm renewal, const char *today, const char *renews,
                              const char *cancel_by) {
  FaustusSubscription subscription;
  FaustusDay          found_renews    = 0;
  FaustusDay          found_cancel_by = 0;

  subscription.notice   = notice;
  subscription.renewal  = renewal;
  subscription.term_end = f_day(term_end);

  F_CHECK(faustus_subscription_cancel_by(&subscription, f_day(today), &found_renews, &found_cancel_by) == FF_NONE);
  F_CHECK(found_renews == (renews == NULL ? FAUSTUS_DAY_NONE : f_day(renews)));
  F_CHECK(found_cancel_by == (cancel_by == NULL ? FAUSTUS_DAY_NONE : f_day(cancel_by)));
}

static void f_notice_periods_test(void) {
  FaustusRhythm never = f_every(0u, FRU_DAYS);

  /* No notice: the day before it renews. */
  f_cancel_by_check("2027-03-12", never, never, "2027-01-01", "2027-03-12", "2027-03-11");
  /* Days, weeks, months and years of notice. */
  f_cancel_by_check("2027-03-12", f_every(10u, FRU_DAYS), never, "2027-01-01", "2027-03-12", "2027-03-01");
  f_cancel_by_check("2027-03-12", f_every(2u, FRU_WEEKS), never, "2027-01-01", "2027-03-12", "2027-02-25");
  f_cancel_by_check("2027-03-01", f_every(1u, FRU_MONTHS), never, "2027-01-01", "2027-03-01", "2027-01-31");
  f_cancel_by_check("2028-03-01", f_every(1u, FRU_YEARS), never, "2027-01-01", "2028-03-01", "2027-02-28");
  /* A shorter month makes it early, never late. */
  f_cancel_by_check("2027-03-31", f_every(1u, FRU_MONTHS), never, "2027-01-01", "2027-03-31", "2027-02-27");

  /* The last day itself still counts; the day after, a single term binds no more. */
  f_cancel_by_check("2027-03-01", f_every(1u, FRU_MONTHS), never, "2027-01-31", "2027-03-01", "2027-01-31");
  f_cancel_by_check("2027-03-01", f_every(1u, FRU_MONTHS), never, "2027-02-01", NULL, NULL);
}

static void f_renewals_test(void) {
  FaustusRhythm month = f_every(1u, FRU_MONTHS);
  FaustusRhythm year  = f_every(1u, FRU_YEARS);

  f_cancel_by_check("2027-03-12", f_every(0u, FRU_DAYS), year, "2027-03-12", "2028-03-12", "2028-03-11");
  /* Missed for this renewal: the next one. */
  f_cancel_by_check("2027-03-01", month, month, "2027-02-01", "2027-04-01", "2027-02-28");
  /* Month ends are counted from the first renewal and do not drift. */
  f_cancel_by_check("2027-01-31", f_every(0u, FRU_DAYS), month, "2027-03-01", "2027-03-31", "2027-03-30");
  /* A notice longer than the renewal skips to the first that can still be stopped. */
  f_cancel_by_check("2027-02-01", f_every(3u, FRU_MONTHS), month, "2027-01-01", "2027-05-01", "2027-01-31");
}

static void f_refused_test(void) {
  FaustusSubscription subscription;
  FaustusDay          renews    = 7;
  FaustusDay          cancel_by = 7;

  subscription.notice   = f_every(1u, FRU_MONTH_END);
  subscription.renewal  = f_every(0u, FRU_DAYS);
  subscription.term_end = f_day("2027-03-01");

  F_CHECK(faustus_subscription_cancel_by(&subscription, f_day("2027-01-01"), &renews, &cancel_by) == FF_RHYTHM_INVALID);
  F_CHECK(renews == 7 && cancel_by == 7);

  subscription.notice   = f_every(1u, FRU_MONTHS);
  subscription.term_end = FAUSTUS_DAY_NONE;
  F_CHECK(faustus_subscription_cancel_by(&subscription, f_day("2027-01-01"), &renews, &cancel_by) == FF_NONE);
  F_CHECK(renews == FAUSTUS_DAY_NONE && cancel_by == FAUSTUS_DAY_NONE);
}

static NexusUUID f_id(uint32 number) {
  return nexus_uint128_make((uint64)number, (uint64)0x4000u);
}

/* EUR 120.00 from the current account out of the virtual account of bills. */
static FaustusSchedule f_schedule(uint32 number, const char *start, uint32 every, FaustusRhythmUnit unit) {
  FaustusSchedule schedule;
  NexusUUID       none = nexus_identity_uuid_nil();

  schedule.id              = f_id(number);
  schedule.party           = none;
  schedule.account         = f_id(100u);
  schedule.to_account      = none;
  schedule.virtual_account = f_id(200u);
  schedule.category        = none;

  schedule.rhythm       = f_every(every, unit);
  schedule.rhythm.start = f_day(start);
  schedule.amount       = 12000;

  F_CHECK(faustus_money_currency_parse("EUR", &schedule.currency));

  schedule.end       = FAUSTUS_DAY_NONE;
  schedule.count     = 0u;
  schedule.shift     = FWS_NONE;
  schedule.estimated = FALSE;
  schedule.income    = FALSE;

  return schedule;
}

static FaustusCommitment f_commitment(const FaustusSchedule *schedule) {
  FaustusCommitment commitment = {0};

  commitment.schedule = schedule;

  return commitment;
}

static void f_cost_check(const FaustusSchedule *schedule, const char *today, const char *next, FaustusAmount per_month, FaustusAmount per_year) {
  FaustusCommitment commitment = f_commitment(schedule);
  FaustusCost       cost;

  F_CHECK(faustus_subscription_cost(&commitment, f_day(today), &cost) == FF_NONE);
  F_CHECK(cost.next == (next == NULL ? FAUSTUS_DAY_NONE : f_day(next)));
  F_CHECK(cost.per_month == per_month && cost.per_year == per_year);
}

static void f_cost_test(void) {
  FaustusSchedule   schedule   = f_schedule(1u, "2027-01-15", 1u, FRU_YEARS);
  FaustusCommitment commitment = f_commitment(&schedule);
  FaustusPrice      price;
  FaustusCost       cost;

  f_cost_check(&schedule, "2027-01-15", "2027-01-15", 1000, 12000);
  /* Far ahead of today, as a yearly one mostly is. */
  f_cost_check(&schedule, "2027-01-16", "2028-01-15", 1000, 12000);

  schedule = f_schedule(1u, "2027-01-04", 4u, FRU_WEEKS);
  f_cost_check(&schedule, "2027-01-05", "2027-02-01", 13000, 156000);

  /* The amount is that of the next payment. */
  price.from             = f_day("2027-02-01");
  price.amount           = 24000;
  commitment             = f_commitment(&schedule);
  commitment.prices      = &price;
  commitment.price_count = 1u;
  F_CHECK(faustus_subscription_cost(&commitment, f_day("2027-01-05"), &cost) == FF_NONE);
  F_CHECK(cost.amount == 24000 && cost.per_year == 312000);

  schedule.end = f_day("2027-03-01");
  f_cost_check(&schedule, "2027-03-02", NULL, 0, 0);

  /* Cancelled before its first payment: it can be followed, and expects nothing. */
  schedule     = f_schedule(1u, "2027-01-15", 1u, FRU_MONTHS);
  schedule.end = FAUSTUS_DAY_NEVER;
  F_CHECK(faustus_schedule_check(&schedule) == FF_NONE);
  f_cost_check(&schedule, "2027-01-01", NULL, 0, 0);

  schedule        = f_schedule(1u, "2027-01-15", 1u, FRU_MONTHS);
  schedule.income = TRUE;
  f_cost_check(&schedule, "2027-01-01", NULL, 0, 0);

  schedule            = f_schedule(1u, "2027-01-15", 1u, FRU_MONTHS);
  schedule.to_account = f_id(101u);
  f_cost_check(&schedule, "2027-01-01", NULL, 0, 0);
}

static void f_later_charge_test(void) {
  FaustusSchedule    schedule    = f_schedule(1u, "2027-01-10", 1u, FRU_MONTHS);
  FaustusTransaction transaction = {0};
  FaustusLine        line        = {0};
  FaustusDay         last        = f_day("2027-02-10");
  FaustusDay         cancelled   = f_day("2027-01-20");

  schedule.party         = f_id(300u);
  line.account           = schedule.account;
  line.account_kind      = FAK_MONEY;
  line.currency          = schedule.currency;
  line.amount            = -12000;
  transaction.lines      = &line;
  transaction.line_count = 1u;
  transaction.party      = schedule.party;

  transaction.day = f_day("2027-02-15");
  F_CHECK(!faustus_subscription_later_charge(&schedule, last, cancelled, 12000, &transaction));
  transaction.day = f_day("2027-02-16");
  F_CHECK(faustus_subscription_later_charge(&schedule, last, cancelled, 12000, &transaction));

  /* The same party asking something else is another purchase. */
  line.amount = -30000;
  F_CHECK(!faustus_subscription_later_charge(&schedule, last, cancelled, 12000, &transaction));
  line.amount = -13000;
  F_CHECK(faustus_subscription_later_charge(&schedule, last, cancelled, 12000, &transaction));

  transaction.party = f_id(301u);
  F_CHECK(!faustus_subscription_later_charge(&schedule, last, cancelled, 12000, &transaction));

  /* Without a party only the amount itself says it. */
  schedule.party = nexus_identity_uuid_nil();
  F_CHECK(!faustus_subscription_later_charge(&schedule, last, cancelled, 12000, &transaction));
  line.amount = -12000;
  F_CHECK(faustus_subscription_later_charge(&schedule, last, cancelled, 12000, &transaction));

  /* Cancelled before any payment, as a trial is. */
  transaction.day = f_day("2027-01-19");
  F_CHECK(!faustus_subscription_later_charge(&schedule, FAUSTUS_DAY_NONE, cancelled, 12000, &transaction));
  transaction.day = cancelled;
  F_CHECK(faustus_subscription_later_charge(&schedule, FAUSTUS_DAY_NONE, cancelled, 12000, &transaction));
}

static void f_freed_check(const FaustusSchedule *cancelled, const FaustusSchedule *other, const char *last, const char *today, FaustusAmount held,
                          FaustusAmount freed) {
  FaustusCommitment commitments[2];
  FaustusAmount     amount = -1;

  commitments[0] = f_commitment(other);
  commitments[1] = f_commitment(cancelled);
  F_CHECK(faustus_subscription_freed(commitments, 2u, 1u, last == NULL ? FAUSTUS_DAY_NONE : f_day(last), f_day(today), held, &amount) == FF_NONE);
  F_CHECK(amount == freed);
}

static void f_freed_test(void) {
  FaustusSchedule yearly = f_schedule(1u, "2027-06-01", 1u, FRU_YEARS);
  FaustusSchedule rent   = f_schedule(2u, "2027-06-01", 1u, FRU_MONTHS);

  rent.amount = 90000;

  /* The next payment will not come: what is held beyond the rent up to it, and no more than it. */
  f_freed_check(&yearly, &rent, NULL, "2027-05-20", 95000, 5000);
  f_freed_check(&yearly, &rent, NULL, "2027-05-20", 500000, 12000);
  f_freed_check(&yearly, &rent, NULL, "2027-05-20", 40000, 0);

  /* After its last payment the one a year on is the first that will not come; the rent of the coming weeks still needs its money. */
  f_freed_check(&yearly, &rent, "2027-06-01", "2027-06-02", 183000, 3000);

  /* Other virtual accounts' payments are not paid from this money. */
  rent.virtual_account = f_id(201u);
  f_freed_check(&yearly, &rent, NULL, "2027-05-20", 5000, 5000);

  yearly.virtual_account = nexus_identity_uuid_nil();
  f_freed_check(&yearly, &rent, NULL, "2027-05-20", 5000, 0);
}

int main(void) {
  f_notice_periods_test();
  f_renewals_test();
  f_refused_test();
  f_cost_test();
  f_later_charge_test();
  f_freed_test();

  return 0;
}
