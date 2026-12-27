/*
Targets, cover the bills, own periods and what happens to unspent money, with
the worked figures of each.
*/
#include <nexus.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

/* Small numbers as IDs: the order of the number is the order of the ID. */
static NexusUUID f_id(uint64 number) {
  NexusUUID id = nexus_identity_uuid_nil();

  id.lo = number;

  return id;
}

static FaustusDay f_day(const char *text) {
  NexusDateTime date;

  F_CHECK(nexus_time_date_parse(text, &date));

  return nexus_time_date_to_days(date);
}

static FaustusCurrency f_euro(void) {
  FaustusCurrency euro;

  F_CHECK(faustus_money_currency_parse("EUR", &euro));

  return euro;
}

static FaustusPeriod f_period(const char *first, const char *last) {
  FaustusPeriod period;

  period.first = f_day(first);
  period.last  = f_day(last);

  return period;
}

/* Monthly periods from the first of a month. */
static FaustusPeriodRule f_monthly(void) {
  FaustusPeriodRule rule;

  nexus_memory_object_clear(rule);
  rule.rhythm.start = f_day("2026-01-01");
  rule.rhythm.every = 1u;
  rule.rhythm.unit  = FRU_MONTHS;

  return rule;
}

static FaustusRhythm f_rhythm(const char *start, uint32 every, FaustusRhythmUnit unit) {
  FaustusRhythm rhythm;

  rhythm.start = f_day(start);
  rhythm.every = every;
  rhythm.unit  = unit;

  return rhythm;
}

/* A bucket of one layer, feeding the virtual account 100 above its number. */
static FaustusBucket f_bucket(uint64 number, FaustusBucketKind kind, FaustusAmount amount, uint32 priority) {
  FaustusBucket bucket;

  nexus_memory_object_clear(bucket);
  bucket.id              = f_id(number);
  bucket.layer           = f_id(1u);
  bucket.virtual_account = f_id(number + 100u);
  bucket.kind            = kind;
  bucket.amount          = amount;
  bucket.priority        = priority;

  return bucket;
}

static FaustusRules f_rules(const FaustusPeriodRule *periods, const FaustusBucket *buckets, uint32 bucket_count) {
  static FaustusLayer layer;
  FaustusRules        rules;

  layer.id   = f_id(1u);
  layer.rank = 1u;

  nexus_memory_object_clear(rules);
  rules.layers       = &layer;
  rules.layer_count  = 1u;
  rules.buckets      = buckets;
  rules.bucket_count = bucket_count;
  rules.periods      = periods;
  rules.period_count = 1u;
  rules.currency     = f_euro();

  return rules;
}

static FaustusFigure f_held(uint64 virtual_account, FaustusAmount before_spending) {
  FaustusFigure figure;

  nexus_memory_object_clear(figure);
  figure.virtual_account = f_id(virtual_account);
  figure.before_spending = before_spending;

  return figure;
}

static void f_shares_check(const FaustusRules *rules, const FaustusPeriodFigures *figures, const FaustusAmount *asked, const FaustusAmount *given) {
  FaustusBucketShare shares[8];
  uint32             index;

  F_CHECK(faustus_waterfall_divide(rules, figures, shares) == FF_NONE);

  for (index = 0u; index < rules->bucket_count; index++) {
    if (shares[index].asked != asked[index] || shares[index].given != given[index]) {
      NEXUS_PROGRAM_CHECK(nexus_stdio_stderr_write_formatted("bucket %u asks %d and gets %d, not %d and %d\n", index, (int)shares[index].asked,
                                                             (int)shares[index].given, (int)asked[index], (int)given[index]));
    }

    F_CHECK(shares[index].asked == asked[index] && shares[index].given == given[index]);
  }
}

/* A buffer filled to EUR 2,400 that holds 2,180 asks 220; full, it asks nothing, not even its minimum. */
static void f_fill_test(void) {
  FaustusPeriodRule    monthly = f_monthly();
  FaustusBucket        buckets[2];
  FaustusFigure        held = f_held(101u, 218000);
  FaustusTarget        target;
  FaustusRules         rules;
  FaustusPeriodFigures figures;
  FaustusAmount        alone[2]  = {22000, 10000};
  FaustusAmount        topped[2] = {12000, 10000};
  FaustusAmount        full[2]   = {0, 10000};

  buckets[0] = f_bucket(1u, FBK_FILL, 0, 1u);
  buckets[1] = f_bucket(2u, FBK_FIXED, 10000, 2u);

  nexus_memory_object_clear(target);
  target.virtual_account = f_id(101u);
  target.amount          = 240000;

  buckets[0].minimum = 5000;
  rules              = f_rules(&monthly, buckets, 2u);
  rules.targets      = &target;
  rules.target_count = 1u;

  nexus_memory_object_clear(figures);
  figures.period        = f_period("2026-12-01", "2026-12-31");
  figures.income        = 500000;
  figures.accounts      = &held;
  figures.account_count = 1u;
  f_shares_check(&rules, &figures, alone, alone);

  /* A bucket filled before it on the same account: it asks only for the rest. */
  buckets[1].virtual_account = f_id(101u);
  f_shares_check(&rules, &figures, topped, topped);

  /* What the waterfall already moved there this period, and the owner's own moves, are not counted. */
  buckets[1].virtual_account = f_id(102u);
  held.before_spending       = 218000 + 22000 + 3000;
  held.divided               = 22000;
  held.moved                 = 3000;
  f_shares_check(&rules, &figures, alone, alone);

  held = f_held(101u, 250000);
  f_shares_check(&rules, &figures, full, full);
}

/* EUR 2,800 by a date, 640 there: the periods from December through the one holding it share the 2,160 left. */
static void f_date_test(void) {
  FaustusPeriodRule    monthly = f_monthly();
  FaustusBucket        bucket  = f_bucket(1u, FBK_BY_DATE, 0, 1u);
  FaustusFigure        held    = f_held(101u, 64000);
  FaustusTarget        target;
  FaustusRules         rules;
  FaustusPeriodFigures figures;
  FaustusBucketShare   share;

  FaustusAmount ten   = 21600;
  FaustusAmount nine  = 24000;
  FaustusAmount up    = 30858;
  FaustusAmount whole = 216000;
  FaustusAmount less  = 100000;

  nexus_memory_object_clear(target);
  target.virtual_account = f_id(101u);
  target.amount          = 280000;
  target.by              = f_day("2027-09-01");

  rules              = f_rules(&monthly, &bucket, 1u);
  rules.targets      = &target;
  rules.target_count = 1u;

  nexus_memory_object_clear(figures);
  figures.period        = f_period("2026-12-01", "2026-12-31");
  figures.income        = 500000;
  figures.accounts      = &held;
  figures.account_count = 1u;
  f_shares_check(&rules, &figures, &ten, &ten);

  target.by = f_day("2027-08-31");
  f_shares_check(&rules, &figures, &nine, &nine);

  /* 2,160 over seven periods is 308.571..., rounded up so that the date is met. */
  target.by = f_day("2027-06-30");
  f_shares_check(&rules, &figures, &up, &up);

  /* In the last period it asks for all that is missing, and says when it does not get it. */
  target.by = f_day("2026-12-15");
  f_shares_check(&rules, &figures, &whole, &whole);
  F_CHECK(faustus_waterfall_divide(&rules, &figures, &share) == FF_NONE && share.flags == 0u);

  figures.income = 100000;
  f_shares_check(&rules, &figures, &whole, &less);
  F_CHECK(faustus_waterfall_divide(&rules, &figures, &share) == FF_NONE && share.flags == FAUSTUS_SHARE_DATE_UNMET);
}

/* The account holds EUR 61: the earliest bill takes it, and each asks for what is then missing over its periods. */
static void f_bills_figures_test(void) {
  FaustusPeriodRule    monthly = f_monthly();
  FaustusBucket        bucket  = f_bucket(1u, FBK_BILLS, 0, 1u);
  FaustusFigure        held    = f_held(101u, 6100);
  FaustusRules         rules   = f_rules(&monthly, &bucket, 1u);
  FaustusPeriodFigures figures;
  FaustusBill          bills[2];
  FaustusAmount        asked = 9740 + 15000;

  nexus_memory_object_clear(bills);
  bills[0].virtual_account = f_id(101u);
  bills[0].amount          = 60000;
  bills[0].due             = f_day("2027-03-01");
  bills[0].periods         = 4u;
  bills[1].virtual_account = f_id(101u);
  bills[1].amount          = 15840;
  bills[1].due             = f_day("2026-12-28");
  bills[1].periods         = 1u;

  nexus_memory_object_clear(figures);
  figures.period        = f_period("2026-12-01", "2026-12-31");
  figures.income        = 500000;
  figures.accounts      = &held;
  figures.account_count = 1u;
  figures.bills         = bills;
  figures.bill_count    = 2u;
  f_shares_check(&rules, &figures, &asked, &asked);

  /* A shortfall of the account is not a bill: it carries over. */
  held.before_spending = -5000;
  asked                = 15840 + 15000;
  f_shares_check(&rules, &figures, &asked, &asked);
}

static FaustusSchedule f_schedule(uint64 number, const char *start, uint32 every, FaustusRhythmUnit unit, FaustusAmount amount) {
  FaustusSchedule schedule;

  nexus_memory_object_clear(schedule);
  schedule.id              = f_id(number);
  schedule.account         = f_id(900u);
  schedule.virtual_account = f_id(101u);
  schedule.rhythm          = f_rhythm(start, every, unit);
  schedule.amount          = amount;
  schedule.currency        = f_euro();
  schedule.end             = FAUSTUS_DAY_NONE;

  return schedule;
}

/* The bills of a period, checked as amount and periods, the earliest day first as listed per schedule. */
static void f_bills_check(const FaustusCommitment *commitments, uint32 commitment_count, const FaustusPayment *payments, uint32 payment_count,
                          const char *first, const char *last, const FaustusAmount *amounts, const uint32 *periods, uint32 count) {
  FaustusPeriodRule monthly = f_monthly();
  FaustusBill       bills[8];
  uint32            found = 0u;
  uint32            index;

  F_CHECK(faustus_schedule_bills(commitments, commitment_count, payments, payment_count, &monthly, 1u, f_period(first, last), bills, 8u, &found) ==
          FF_NONE);
  F_CHECK(found == count);

  for (index = 0u; index < count; index++) {
    F_CHECK(bills[index].amount == amounts[index] && bills[index].periods == periods[index]);
  }
}

static void f_bills_test(void) {
  FaustusSchedule   rent      = f_schedule(1u, "2026-12-01", 1u, FRU_MONTHS, 115000);
  FaustusSchedule   insurance = f_schedule(2u, "2027-03-01", 1u, FRU_YEARS, 60000);
  FaustusCommitment commitments[2];
  FaustusExpected   kept;
  FaustusPayment    payment;
  FaustusAmount     december[2] = {115000, 60000};
  uint32            waiting[2]  = {1u, 4u};
  uint32            yearly[2]   = {1u, 12u};

  nexus_memory_object_clear(commitments);
  commitments[0].schedule = &rent;
  commitments[0].since    = f_day("2026-11-01");
  commitments[1].schedule = &insurance;
  commitments[1].since    = f_day("2026-11-01");

  /* A monthly bill in full; a yearly one over the periods until its own. */
  f_bills_check(commitments, 2u, NULL, 0u, "2026-12-01", "2026-12-31", december, waiting, 2u);

  /* Paid this period, a bill is still this period's, so the division does not change. */
  nexus_memory_object_clear(kept);
  kept.schedule = rent.id;
  kept.due      = f_day("2026-12-01");
  kept.settled  = 115000;
  kept.closed   = TRUE;

  payment.schedule = rent.id;
  payment.due      = kept.due;
  payment.day      = kept.due;
  payment.amount   = 115000;

  commitments[0].kept       = &kept;
  commitments[0].kept_count = 1u;
  f_bills_check(commitments, 2u, &payment, 1u, "2026-12-01", "2026-12-31", december, waiting, 2u);

  /* Paid ahead in November, it is none of December's. */
  payment.day = f_day("2026-11-28");
  f_bills_check(commitments, 1u, &payment, 1u, "2026-12-01", "2026-12-31", december, waiting, 0u);

  /* The yearly one in the period after it was due: the next year's, over its twelve periods. */
  commitments[0]            = commitments[1];
  kept.schedule             = insurance.id;
  kept.due                  = f_day("2027-03-01");
  kept.settled              = 60000;
  payment.schedule          = insurance.id;
  payment.due               = kept.due;
  payment.day               = kept.due;
  payment.amount            = 60000;
  commitments[0].kept       = &kept;
  commitments[0].kept_count = 1u;
  f_bills_check(commitments, 1u, &payment, 1u, "2027-03-01", "2027-03-31", december + 1, yearly, 1u);
  f_bills_check(commitments, 1u, &payment, 1u, "2027-04-01", "2027-04-30", december + 1, yearly + 1, 1u);

  /* Income and schedules of no virtual account are no bills. */
  rent.income               = TRUE;
  insurance.virtual_account = nexus_identity_uuid_nil();
  commitments[1]            = commitments[0];
  commitments[0].schedule   = &rent;
  commitments[0].kept_count = 0u;
  f_bills_check(commitments, 2u, NULL, 0u, "2026-12-01", "2026-12-31", december, waiting, 0u);
}

/* EUR 80 a week is 320 in a month of four Mondays and 400 in one of five; EUR 600 a year is 50 a month. */
static void f_own_period_test(void) {
  FaustusPeriodRule    monthly = f_monthly();
  FaustusBucket        buckets[2];
  FaustusRules         rules;
  FaustusPeriodFigures figures;
  FaustusAmount        four[2] = {32000, 5000};
  FaustusAmount        five[2] = {40000, 5000};
  FaustusAmount        up[2]   = {40000, 3334};

  buckets[0]            = f_bucket(1u, FBK_FIXED, 8000, 1u);
  buckets[1]            = f_bucket(2u, FBK_FIXED, 60000, 1u);
  buckets[0].own_period = f_rhythm("2026-12-07", 1u, FRU_WEEKS);
  buckets[1].own_period = f_rhythm("2026-01-01", 1u, FRU_YEARS);
  rules                 = f_rules(&monthly, buckets, 2u);

  nexus_memory_object_clear(figures);
  figures.period = f_period("2026-12-01", "2026-12-31");
  figures.income = 500000;
  f_shares_check(&rules, &figures, four, four);

  figures.period = f_period("2027-03-01", "2027-03-31");
  f_shares_check(&rules, &figures, five, five);

  /* EUR 100 a quarter is 33.34 a month: never less than the cycle needs. */
  buckets[1].amount     = 10000;
  buckets[1].own_period = f_rhythm("2026-01-01", 3u, FRU_MONTHS);
  f_shares_check(&rules, &figures, up, up);
}

static FaustusLine f_money(uint64 virtual_account, FaustusAmount amount) {
  NexusUUID held = virtual_account == 1u ? faustus_ledger_unassigned_id() : f_id(virtual_account);

  return faustus_ledger_line_money(f_id(900u), held, f_euro(), amount, f_day("2026-01-01"));
}

static void f_add(FaustusFigures *figures, const char *day, const char *period, uint32 flags, FaustusLine first, FaustusLine second) {
  FaustusTransaction transaction;
  FaustusLine        lines[2];

  lines[0] = first;
  lines[1] = second;
  faustus_ledger_transaction_init(&transaction, f_id(999u), f_day(day), lines, 2u);
  transaction.flags  = flags;
  transaction.period = period == NULL ? FAUSTUS_DAY_NONE : f_day(period);
  F_CHECK(faustus_figures_add(figures, &transaction) == FF_NONE);
}

/* The waterfall moves money from Unassigned to a virtual account for a period. */
static void f_divided(FaustusFigures *figures, const char *day, const char *period, uint64 into, FaustusAmount amount) {
  f_add(figures, day, period, FAUSTUS_TRANSACTION_DIVISION, f_money(1u, -amount), f_money(into, amount));
}

static void f_spent(FaustusFigures *figures, const char *day, uint64 from, FaustusAmount amount) {
  f_add(figures, day, NULL, 0u, f_money(from, -amount),
        faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), f_euro(), amount));
}

static const FaustusFigure *f_figure(const FaustusPeriodFigures *figures, uint64 virtual_account) {
  static FaustusFigure none;
  uint32               index;

  for (index = 0u; index < figures->account_count; index++) {
    if (nexus_uint128_compare(figures->accounts[index].virtual_account, f_id(virtual_account))) {
      return &figures->accounts[index];
    }
  }

  nexus_memory_object_clear(none);

  return &none;
}

static boolean f_move_is(const FaustusMove *move, uint64 from, uint64 into, FaustusAmount amount) {
  return nexus_uint128_compare(move->from, from == 1u ? faustus_ledger_unassigned_id() : f_id(from)) &&
         nexus_uint128_compare(move->to, into == 1u ? faustus_ledger_unassigned_id() : f_id(into)) && move->amount == amount;
}

/*
November gave fun 250 and groceries 350; 212.60 and 370 were spent. In December
fun's 37.40 returns, or moves to the buffer; the groceries' shortfall carries over.
*/
static void f_leftovers_test(void) {
  FaustusPeriodRule   monthly = f_monthly();
  FaustusBucket       buckets[2];
  FaustusRules        rules;
  FaustusLeftoverRule choice;
  FaustusFigures     *figures;
  FaustusMove         moves[4];
  FaustusBucketShare  shares[2];

  NexusDataArena arena;
  uint32         count = 0u;
  uint32         round;

  nexus_data_arena_initialize(&arena);
  buckets[0] = f_bucket(1u, FBK_FIXED, 25000, 2u);
  buckets[1] = f_bucket(2u, FBK_FIXED, 35000, 1u);
  rules      = f_rules(&monthly, buckets, 2u);

  F_CHECK(faustus_waterfall_leftover(&rules, f_id(101u), NULL) == FL_RETURN);
  F_CHECK(faustus_waterfall_leftover(&rules, f_id(200u), NULL) == FL_KEEP);

  for (round = 0u; round < 2u; round++) {
    figures = faustus_figures_create(&arena, &rules, f_period("2026-12-01", "2026-12-31"), f_day("2026-12-03"));
    f_divided(figures, "2026-11-01", "2026-11-01", 101u, 25000);
    f_divided(figures, "2026-11-01", "2026-11-01", 102u, 35000);
    f_spent(figures, "2026-11-20", 101u, 21260);
    f_spent(figures, "2026-11-21", 102u, 37000);

    F_CHECK(f_figure(faustus_figures_get(figures), 101u)->unspent == 3740);
    F_CHECK(f_figure(faustus_figures_get(figures), 102u)->unspent == 0);

    F_CHECK(faustus_waterfall_leftovers(&rules, faustus_figures_get(figures), moves, 4u, &count) == FF_NONE);
    F_CHECK(count == 1u && f_move_is(&moves[0], 101u, round == 0u ? 1u : 300u, 3740));

    /* Before it is recorded, what returns is already there to divide. */
    F_CHECK(faustus_waterfall_divide(&rules, faustus_figures_get(figures), shares) == FF_NONE);
    F_CHECK(shares[0].given == (round == 0u ? 3740 : 0) && shares[1].given == 0);

    /* Recorded, nothing is left to move, and it counts as returned. */
    f_add(figures, "2026-12-03", "2026-12-01", FAUSTUS_TRANSACTION_RETURN, f_money(101u, -3740), f_money(round == 0u ? 1u : 300u, 3740));
    F_CHECK(faustus_waterfall_leftovers(&rules, faustus_figures_get(figures), moves, 4u, &count) == FF_NONE && count == 0u);
    F_CHECK(faustus_figures_get(figures)->returned == (round == 0u ? 3740 : 0));

    /* A late expense of November: what was returned too much comes back. */
    f_spent(figures, "2026-11-25", 101u, 1000);
    F_CHECK(faustus_waterfall_leftovers(&rules, faustus_figures_get(figures), moves, 4u, &count) == FF_NONE);
    F_CHECK(count == 1u && f_move_is(&moves[0], round == 0u ? 1u : 300u, 101u, 1000));

    choice.virtual_account = f_id(101u);
    choice.to              = f_id(300u);
    choice.rule            = FL_MOVE;
    rules.leftovers        = &choice;
    rules.leftover_count   = 1u;
  }

  /* Not the current period: nothing is taken out of it. */
  figures = faustus_figures_create(&arena, &rules, f_period("2026-12-01", "2026-12-31"), f_day("2027-01-02"));
  f_divided(figures, "2026-11-01", "2026-11-01", 101u, 25000);
  F_CHECK(faustus_waterfall_leftovers(&rules, faustus_figures_get(figures), moves, 4u, &count) == FF_NONE && count == 0u);

  /* By default, money the waterfall never fed is left where the owner put it. */
  rules.leftover_count = 0u;
  figures              = faustus_figures_create(&arena, &rules, f_period("2026-12-01", "2026-12-31"), f_day("2026-12-03"));
  f_add(figures, "2026-11-02", NULL, 0u, f_money(1u, -500), f_money(101u, 500));
  F_CHECK(faustus_waterfall_leftovers(&rules, faustus_figures_get(figures), moves, 4u, &count) == FF_NONE && count == 0u);

  nexus_data_arena_release(&arena);
}

/* A weekly EUR 80: at each Monday what the week before did not spend returns, keeping 80 for each week still to start. */
static void f_own_leftovers_test(void) {
  FaustusPeriodRule monthly = f_monthly();
  FaustusBucket     bucket  = f_bucket(1u, FBK_FIXED, 8000, 1u);
  FaustusRules      rules;
  FaustusFigures   *figures;
  FaustusMove       moves[2];
  NexusDataArena    arena;
  uint32            count = 0u;

  bucket.own_period = f_rhythm("2026-12-07", 1u, FRU_WEEKS);
  rules             = f_rules(&monthly, &bucket, 1u);

  nexus_data_arena_initialize(&arena);
  figures = faustus_figures_create(&arena, &rules, f_period("2026-12-01", "2026-12-31"), f_day("2026-12-16"));
  f_divided(figures, "2026-12-01", "2026-12-01", 101u, 32000);
  f_spent(figures, "2026-12-09", 101u, 6500);
  f_spent(figures, "2026-12-15", 101u, 4000);

  F_CHECK(f_figure(faustus_figures_get(figures), 101u)->since == f_day("2026-12-14"));
  F_CHECK(faustus_waterfall_leftovers(&rules, faustus_figures_get(figures), moves, 2u, &count) == FF_NONE);
  F_CHECK(count == 1u && f_move_is(&moves[0], 101u, 1u, 1500));

  nexus_data_arena_release(&arena);
}

static void f_rules_test(void) {
  FaustusPeriodRule     monthly = f_monthly();
  FaustusBucket         bucket  = f_bucket(1u, FBK_FIXED, 8000, 1u);
  FaustusRules          rules   = f_rules(&monthly, &bucket, 1u);
  FaustusVirtualAccount virtual_accounts[3];
  FaustusChart          chart;
  FaustusLeftoverRule   choice;
  FaustusTarget         target;

  nexus_memory_object_clear(virtual_accounts);
  nexus_memory_object_clear(chart);
  virtual_accounts[0].id      = f_id(101u);
  virtual_accounts[1].id      = f_id(102u);
  virtual_accounts[2].id      = f_id(103u);
  chart.virtual_accounts      = virtual_accounts;
  chart.virtual_account_count = 3u;

  choice.virtual_account = f_id(101u);
  choice.to              = f_id(102u);
  choice.rule            = FL_MOVE;
  rules.leftovers        = &choice;
  rules.leftover_count   = 1u;
  F_CHECK(faustus_waterfall_rules_check(&rules, &chart, NULL) == FF_NONE);

  choice.to = f_id(101u);
  F_CHECK(faustus_waterfall_rules_check(&rules, &chart, NULL) == FF_SAME_PLACE);
  choice.to = f_id(555u);
  F_CHECK(faustus_waterfall_rules_check(&rules, &chart, NULL) == FF_VIRTUAL_ACCOUNT_UNKNOWN);

  /* Money moved on to an account that would return it at once. */
  bucket.virtual_account = f_id(102u);
  choice.to              = f_id(102u);
  F_CHECK(faustus_waterfall_rules_check(&rules, &chart, NULL) == FF_LEFTOVER_CHAIN);

  bucket.virtual_account = f_id(101u);
  choice.to              = f_id(103u);
  target.virtual_account = f_id(103u);
  target.amount          = 0;
  target.by              = FAUSTUS_DAY_NONE;
  rules.targets          = &target;
  rules.target_count     = 1u;
  F_CHECK(faustus_waterfall_rules_check(&rules, &chart, NULL) == FF_RULE_AMOUNT);

  rules.target_count = 0u;
  bucket.kind        = FBK_BILLS;
  bucket.own_period  = f_rhythm("2026-12-07", 1u, FRU_WEEKS);
  F_CHECK(faustus_waterfall_rules_check(&rules, &chart, NULL) == FF_RHYTHM_INVALID);
}

/* What is overdue from before the schedule's days changed is still asked for. */
static void f_overdue_bills_test(void) {
  FaustusSchedule   rent = f_schedule(1u, "2026-12-05", 1u, FRU_MONTHS, 115000);
  FaustusCommitment commitment;
  FaustusExpected   kept;
  FaustusAmount     amounts[2] = {115000, 115000};
  uint32            periods[2] = {1u, 1u};

  nexus_memory_object_clear(commitment);
  nexus_memory_object_clear(kept);
  kept.schedule         = rent.id;
  kept.due              = f_day("2026-11-01");
  commitment.schedule   = &rent;
  commitment.since      = f_day("2026-12-01");
  commitment.kept       = &kept;
  commitment.kept_count = 1u;
  f_bills_check(&commitment, 1u, NULL, 0u, "2026-12-01", "2026-12-31", amounts, periods, 2u);
}

/* With budget periods shorter than a month, a monthly bill is still asked in full, in the period it is due. */
static void f_weekly_periods_test(void) {
  FaustusPeriodRule weekly = f_monthly();
  FaustusSchedule   rent   = f_schedule(1u, "2027-01-01", 1u, FRU_MONTHS, 115000);
  FaustusCommitment commitment;
  FaustusBill       bills[4];
  uint32            count = 0u;

  weekly.rhythm = f_rhythm("2026-11-30", 1u, FRU_WEEKS);
  nexus_memory_object_clear(commitment);
  commitment.schedule = &rent;
  commitment.since    = f_day("2026-12-01");

  F_CHECK(faustus_schedule_bills(&commitment, 1u, NULL, 0u, &weekly, 1u, f_period("2026-12-07", "2026-12-13"), bills, 4u, &count) == FF_NONE);
  F_CHECK(count == 0u);
  F_CHECK(faustus_schedule_bills(&commitment, 1u, NULL, 0u, &weekly, 1u, f_period("2026-12-28", "2027-01-03"), bills, 4u, &count) == FF_NONE);
  F_CHECK(count == 1u && bills[0].amount == 115000 && bills[0].periods == 1u);
}

/* A yearly own period from the 15th of March: what is left returns when it ends, not from the 1st. */
static void f_longer_own_leftovers_test(void) {
  FaustusPeriodRule monthly = f_monthly();
  FaustusBucket     bucket  = f_bucket(1u, FBK_FIXED, 60000, 1u);
  FaustusRules      rules;
  FaustusFigures   *figures;
  NexusDataArena    arena;

  bucket.own_period = f_rhythm("2026-03-15", 1u, FRU_YEARS);
  rules             = f_rules(&monthly, &bucket, 1u);

  nexus_data_arena_initialize(&arena);
  figures = faustus_figures_create(&arena, &rules, f_period("2027-03-01", "2027-03-31"), f_day("2027-03-14"));
  f_divided(figures, "2027-02-01", "2027-02-01", 101u, 60000);
  F_CHECK(f_figure(faustus_figures_get(figures), 101u)->unspent == 0);

  figures = faustus_figures_create(&arena, &rules, f_period("2027-03-01", "2027-03-31"), f_day("2027-03-16"));
  f_divided(figures, "2027-02-01", "2027-02-01", 101u, 60000);
  f_spent(figures, "2027-03-10", 101u, 45000);
  F_CHECK(f_figure(faustus_figures_get(figures), 101u)->since == f_day("2027-03-15"));
  F_CHECK(f_figure(faustus_figures_get(figures), 101u)->unspent == 15000);
  nexus_data_arena_release(&arena);
}

int main(void) {
  f_weekly_periods_test();
  f_longer_own_leftovers_test();
  f_fill_test();
  f_date_test();
  f_bills_figures_test();
  f_bills_test();
  f_own_period_test();
  f_leftovers_test();
  f_own_leftovers_test();
  f_rules_test();
  f_overdue_bills_test();

  return 0;
}
