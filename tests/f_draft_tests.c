/*
Drafts: laying a draft's edits over the rules as they are, and looking ahead under
its assumptions.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

#define F_LAYER  20u
#define F_RENT   10u
#define F_FUN    11u
#define F_SAVE   12u
#define F_DEBTS  13u
#define F_DEBT   30u
#define F_BANK   31u
#define F_PAY    40u
#define F_REPAY  41u
#define F_BUCKET 50u

#define F_APRIL 20544 /* 2026-04-01 */
#define F_MAY   20574
#define F_MARCH 20513
#define F_JUNE  20605

static FaustusPeriodRule f_monthly(void) {
  FaustusPeriodRule rule;

  nexus_memory_object_clear(rule);
  rule.rhythm.every = 1u;
  rule.rhythm.unit  = FRU_MONTHS;

  return rule;
}

static FaustusRuleState f_bucket(uint8 number, uint8 account, FaustusBucketKind kind, FaustusAmount amount) {
  FaustusRuleState state;

  nexus_memory_object_clear(state);
  state.id                     = f_id(number);
  state.bucket.id              = f_id(number);
  state.bucket.layer           = f_id(F_LAYER);
  state.bucket.virtual_account = f_id(account);
  state.bucket.kind            = kind;
  state.is_there               = TRUE;

  if (kind == FBK_PERCENT) {
    state.bucket.points = (uint32)amount;
  } else {
    state.bucket.amount = amount;
  }

  return state;
}

static FaustusRuleState f_nothing(uint8 number) {
  FaustusRuleState state;

  nexus_memory_object_clear(state);
  state.id = f_id(number);

  return state;
}

static FaustusDraftEdit f_edit(FaustusRuleState before, FaustusRuleState after) {
  FaustusDraftEdit edit;

  nexus_memory_object_clear(edit);
  edit.kind   = FRK_BUCKET;
  edit.before = before;
  edit.after  = after;

  return edit;
}

static const FaustusBucket *f_laid_bucket(const FaustusRules *rules, uint8 number) {
  uint32 index;

  for (index = 0u; index < rules->bucket_count; index++) {
    if (nexus_uint128_compare(rules->buckets[index].id, f_id(number))) {
      return &rules->buckets[index];
    }
  }

  return NULL;
}

/* Only what a draft changed is laid over the rules, and what no longer fits is marked. */
static void f_draft_test_lay(void) {
  FaustusPeriodRule     period = f_monthly();
  FaustusVirtualAccount virtuals[2];
  FaustusLayer          layer;
  FaustusBucket         buckets[2];
  FaustusDraftEdit      edits[4];
  FaustusRuleChange     laid[4];
  uint32                made_of[4];
  FaustusFault          faults[4];

  FaustusRules   rules;
  FaustusRules   then;
  FaustusChart   chart;
  NexusDataArena arena;
  uint32         count = 0u;

  nexus_data_arena_initialize(&arena);
  nexus_memory_object_clear(chart);
  nexus_memory_object_clear(rules);
  virtuals[0].id              = f_id(F_RENT);
  virtuals[0].closed          = FALSE;
  virtuals[1].id              = f_id(F_FUN);
  virtuals[1].closed          = FALSE;
  chart.virtual_accounts      = virtuals;
  chart.virtual_account_count = 2u;

  layer.id           = f_id(F_LAYER);
  layer.rank         = 1u;
  buckets[0]         = f_bucket(F_BUCKET, F_RENT, FBK_FIXED, 900).bucket;
  buckets[0].minimum = 100; /* set after the draft was made */
  rules.layers       = &layer;
  rules.layer_count  = 1u;
  rules.buckets      = buckets;
  rules.bucket_count = 1u;
  rules.periods      = &period;
  rules.period_count = 1u;

  /* The amount the draft changed is laid; the minimum it did not touch stays. A removed rule cannot be changed. */
  edits[0] = f_edit(f_bucket(F_BUCKET, F_RENT, FBK_FIXED, 900), f_bucket(F_BUCKET, F_RENT, FBK_FIXED, 600));
  edits[1] = f_edit(f_bucket(F_BUCKET + 1u, F_FUN, FBK_FIXED, 50), f_bucket(F_BUCKET + 1u, F_FUN, FBK_FIXED, 80));
  edits[2] = f_edit(f_nothing(F_BUCKET), f_bucket(F_BUCKET, F_FUN, FBK_FIXED, 10));
  faustus_draft_lay(&arena, &rules, NULL, 0u, &chart, F_APRIL, edits, 3u, laid, made_of, &count, faults);
  F_CHECK(count == 1u && made_of[0] == 0u && faults[0] == FF_NONE && faults[1] == FF_DRAFT_GONE && faults[2] == FF_DRAFT_THERE);
  faustus_rules_at(&arena, &rules, laid, count, F_APRIL, &then);
  F_CHECK(f_laid_bucket(&then, F_BUCKET)->amount == 600 && f_laid_bucket(&then, F_BUCKET)->minimum == 100);
  faustus_rules_at(&arena, &rules, laid, count, F_MARCH, &then);
  F_CHECK(f_laid_bucket(&then, F_BUCKET)->amount == 900);

  /* A changed kind brings its amount and percentage, whatever the rule's were set to since. */
  buckets[0] = f_bucket(F_BUCKET, F_RENT, FBK_FIXED, 150).bucket;
  edits[0]   = f_edit(f_bucket(F_BUCKET, F_RENT, FBK_FIXED, 100), f_bucket(F_BUCKET, F_RENT, FBK_BILLS, 100));
  faustus_draft_lay(&arena, &rules, NULL, 0u, &chart, F_APRIL, edits, 1u, laid, made_of, &count, faults);
  F_CHECK(count == 1u && faults[0] == FF_NONE);
  faustus_rules_at(&arena, &rules, laid, count, F_APRIL, &then);
  F_CHECK(f_laid_bucket(&then, F_BUCKET)->kind == FBK_BILLS && f_laid_bucket(&then, F_BUCKET)->amount == 100);

  buckets[0]                   = f_bucket(F_BUCKET, F_RENT, FBK_PERCENT, 1500).bucket;
  edits[0]                     = f_edit(f_bucket(F_BUCKET, F_RENT, FBK_PERCENT, 1000), f_bucket(F_BUCKET, F_RENT, FBK_BILLS, 0));
  edits[0].after.bucket.points = 1000u;
  faustus_draft_lay(&arena, &rules, NULL, 0u, &chart, F_APRIL, edits, 1u, laid, made_of, &count, faults);
  F_CHECK(count == 1u && faults[0] == FF_NONE);
  faustus_rules_at(&arena, &rules, laid, count, F_APRIL, &then);
  F_CHECK(f_laid_bucket(&then, F_BUCKET)->points == 1000u);

  /* A percentage raised and another lowered only fit in that order. */
  buckets[0]         = f_bucket(F_BUCKET, F_RENT, FBK_PERCENT, 6000).bucket;
  buckets[1]         = f_bucket(F_BUCKET + 1u, F_FUN, FBK_PERCENT, 4000).bucket;
  rules.bucket_count = 2u;
  edits[0]           = f_edit(f_bucket(F_BUCKET + 1u, F_FUN, FBK_PERCENT, 4000), f_bucket(F_BUCKET + 1u, F_FUN, FBK_PERCENT, 7000));
  edits[1]           = f_edit(f_bucket(F_BUCKET, F_RENT, FBK_PERCENT, 6000), f_bucket(F_BUCKET, F_RENT, FBK_PERCENT, 3000));
  faustus_draft_lay(&arena, &rules, NULL, 0u, &chart, F_APRIL, edits, 2u, laid, made_of, &count, faults);
  F_CHECK(count == 2u && made_of[0] == 1u && made_of[1] == 0u && faults[0] == FF_NONE && faults[1] == FF_NONE);

  /* Without the one that makes room, the other does not fit. */
  faustus_draft_lay(&arena, &rules, NULL, 0u, &chart, F_APRIL, edits, 1u, laid, made_of, &count, faults);
  F_CHECK(count == 0u && faults[0] == FF_PERCENTAGE_OVER);

  nexus_data_arena_release(&arena);
}

static FaustusCurrency f_eur(void) {
  FaustusCurrency euro = FAUSTUS_CURRENCY_NONE;

  F_CHECK(faustus_money_currency_parse("EUR", &euro));

  return euro;
}

static FaustusSchedule f_schedule(uint8 id, FaustusDay start, FaustusAmount amount) {
  FaustusSchedule schedule;

  nexus_memory_object_clear(schedule);
  schedule.id           = f_id(id);
  schedule.account      = f_id(F_BANK);
  schedule.currency     = f_eur();
  schedule.rhythm.start = start;
  schedule.rhythm.every = 1u;
  schedule.rhythm.unit  = FRU_MONTHS;
  schedule.amount       = amount;
  schedule.end          = FAUSTUS_DAY_NONE;

  return schedule;
}

static const FaustusForecast *f_row(const FaustusDraftView *view, uint32 period, uint8 account) {
  uint32 index;

  for (index = 0u; index < view->row_count; index++) {
    if (view->rows[index].period == period && nexus_uint128_compare(view->rows[index].virtual_account, f_id(account))) {
      return &view->rows[index];
    }
  }

  return NULL;
}

/* What is assumed: the expected income, a debt's payments until it is repaid, extra ones and other schedule amounts. */
static void f_draft_test_forecast(void) {
  FaustusPeriodRule    period = f_monthly();
  FaustusLayer         layer;
  FaustusBucket        buckets[2];
  FaustusTarget        target;
  FaustusSchedule      schedules[2];
  FaustusCommitment    commitments[2];
  FaustusDebtTerms     terms;
  FaustusDraftDebt     debt;
  FaustusDraftSchedule assumed;

  FaustusPeriodFigures now;
  FaustusRules         rules;
  FaustusDraftBooks    books;
  FaustusDraftCase     tried;
  FaustusDraftView     view;
  NexusDataArena       arena;

  nexus_data_arena_initialize(&arena);
  nexus_memory_object_clear(rules);
  layer.id               = f_id(F_LAYER);
  layer.rank             = 1u;
  buckets[0]             = f_bucket(F_BUCKET, F_DEBTS, FBK_BILLS, 0).bucket;
  buckets[1]             = f_bucket(F_BUCKET + 1u, F_SAVE, FBK_REMAINDER, 0).bucket;
  buckets[1].priority    = 0u;
  buckets[0].priority    = 1u;
  target.virtual_account = f_id(F_SAVE);
  target.amount          = 1500;
  target.by              = FAUSTUS_DAY_NONE;
  rules.layers           = &layer;
  rules.layer_count      = 1u;
  rules.buckets          = buckets;
  rules.bucket_count     = 2u;
  rules.targets          = &target;
  rules.target_count     = 1u;
  rules.periods          = &period;
  rules.period_count     = 1u;
  rules.currency         = f_eur();

  /* Pay of 1000 on the 25th; 100 a month on a debt of 250, from 5 April. */
  schedules[0]                 = f_schedule(F_PAY, F_MARCH + 24, 1000);
  schedules[0].income          = TRUE;
  schedules[1]                 = f_schedule(F_REPAY, F_APRIL + 4, 100);
  schedules[1].to_account      = f_id(F_DEBT);
  schedules[1].virtual_account = f_id(F_DEBTS);
  schedules[1].repays          = TRUE;
  nexus_memory_object_clear(commitments[0]);
  nexus_memory_object_clear(commitments[1]);
  commitments[0].schedule = &schedules[0];
  commitments[0].since    = F_MARCH;
  commitments[1].schedule = &schedules[1];
  commitments[1].since    = F_MARCH;

  nexus_memory_object_clear(terms);
  terms.debt    = f_id(F_DEBT);
  terms.rhythm  = schedules[1].rhythm;
  terms.payment = 100;
  terms.from    = F_APRIL + 4;
  nexus_memory_object_clear(debt);
  debt.terms      = &terms;
  debt.term_count = 1u;
  debt.debt       = f_id(F_DEBT);
  debt.owed       = 250;
  debt.currency   = f_eur();

  nexus_memory_object_clear(now);
  now.period.first = F_MARCH;
  now.period.last  = F_APRIL - 1;

  nexus_memory_object_clear(books);
  books.rules            = &rules;
  books.now              = &now;
  books.commitments      = commitments;
  books.commitment_count = 2u;
  books.today            = F_MARCH + 9;
  nexus_memory_object_clear(tried);
  tried.debts      = &debt;
  tried.debt_count = 1u;

  /* The pay still to come counts this period; the debt's payments are reserved and paid until it is repaid. */
  F_CHECK(faustus_draft_forecast(&arena, &books, &tried, 4u, &view) == FF_NONE);
  F_CHECK(view.income_expected && view.incomes[0] == 1000 && view.incomes[1] == 1000 && view.incomes[4] == 1000);
  F_CHECK(view.debts[0].free_on == F_JUNE + 4);
  F_CHECK(f_row(&view, 1u, F_DEBTS)->given == 100 && f_row(&view, 1u, F_DEBTS)->balance == 0);
  F_CHECK(f_row(&view, 3u, F_DEBTS)->given == 100);
  F_CHECK(f_row(&view, 4u, F_DEBTS)->given == 0 && f_row(&view, 4u, F_DEBTS)->balance == 0);
  F_CHECK(f_row(&view, 1u, F_SAVE)->balance == 1900);
  F_CHECK(view.target_count == 1u && view.targets[0].reached == 1u);

  /* A typed income; a changed pay; extra payments that end the debt sooner and take their money. */
  tried.income       = 500;
  tried.income_typed = TRUE;
  F_CHECK(faustus_draft_forecast(&arena, &books, &tried, 2u, &view) == FF_NONE);
  F_CHECK(!view.income_expected && view.incomes[0] == 500 && view.incomes[2] == 500);

  tried.income_typed   = FALSE;
  assumed.schedule     = f_id(F_PAY);
  assumed.amount       = 2000;
  tried.schedules      = &assumed;
  tried.schedule_count = 1u;
  debt.each            = 100;
  debt.extra_account   = f_id(F_SAVE);
  F_CHECK(faustus_draft_forecast(&arena, &books, &tried, 2u, &view) == FF_NONE);
  F_CHECK(view.incomes[1] == 2000);
  F_CHECK(view.debts[0].free_on == F_MAY + 4);
  /* The extra payments leave Savings beside what the Debts bucket pays. */
  F_CHECK(f_row(&view, 1u, F_SAVE)->balance == 3800 && f_row(&view, 2u, F_SAVE)->balance == 5600);
  F_CHECK(f_row(&view, 1u, F_DEBTS)->balance == 0);

  /* A schedule assumed away pays nothing. */
  assumed.amount = 0;
  F_CHECK(faustus_draft_forecast(&arena, &books, &tried, 2u, &view) == FF_NONE);
  F_CHECK(view.incomes[1] == 0);

  nexus_data_arena_release(&arena);
}

/*
Without an income schedule a period receives the history's average, and nothing is
called short without one. Scheduled income due earlier in the running period is
expected until it is received or skipped.
*/
static void f_draft_test_income(void) {
  FaustusPeriodRule period = f_monthly();
  FaustusLayer      layer;
  FaustusBucket     bucket;
  FaustusSchedule   pay;
  FaustusCommitment commitment;
  FaustusExpected   kept;

  FaustusPeriodFigures now;
  FaustusRules         rules;
  FaustusDraftBooks    books;
  FaustusDraftCase     tried;
  FaustusDraftView     view;
  NexusDataArena       arena;

  nexus_data_arena_initialize(&arena);
  nexus_memory_object_clear(rules);
  layer.id           = f_id(F_LAYER);
  layer.rank         = 1u;
  bucket             = f_bucket(F_BUCKET, F_RENT, FBK_FIXED, 900).bucket;
  rules.layers       = &layer;
  rules.layer_count  = 1u;
  rules.buckets      = &bucket;
  rules.bucket_count = 1u;
  rules.periods      = &period;
  rules.period_count = 1u;
  rules.currency     = f_eur();

  nexus_memory_object_clear(now);
  now.period.first = F_MARCH;
  now.period.last  = F_APRIL - 1;
  now.income       = 300;

  nexus_memory_object_clear(books);
  books.rules          = &rules;
  books.now            = &now;
  books.today          = F_MARCH + 27;
  books.income_monthly = 1000;
  nexus_memory_object_clear(tried);

  F_CHECK(faustus_draft_forecast(&arena, &books, &tried, 2u, &view) == FF_NONE);
  F_CHECK(!view.income_expected && !view.income_unknown);
  F_CHECK(view.incomes[0] == 1000 && view.incomes[1] == 1000 && view.incomes[2] == 1000);

  /* A one-off this period is not repeated. */
  now.income = 10000;
  F_CHECK(faustus_draft_forecast(&arena, &books, &tried, 2u, &view) == FF_NONE);
  F_CHECK(view.incomes[0] == 10000 && view.incomes[1] == 1000);

  now.income           = 0;
  books.income_monthly = 0;
  F_CHECK(faustus_draft_forecast(&arena, &books, &tried, 2u, &view) == FF_NONE);
  F_CHECK(view.income_unknown && view.incomes[1] == 0);
  F_CHECK(f_row(&view, 1u, F_RENT)->missing == 0 && f_row(&view, 2u, F_RENT)->missing == 0);

  /* Pay of 1000 on the 25th, not entered three days later. */
  pay        = f_schedule(F_PAY, F_MARCH + 24, 1000);
  pay.income = TRUE;
  nexus_memory_object_clear(commitment);
  commitment.schedule    = &pay;
  commitment.since       = F_MARCH;
  books.commitments      = &commitment;
  books.commitment_count = 1u;
  F_CHECK(faustus_draft_forecast(&arena, &books, &tried, 1u, &view) == FF_NONE);
  F_CHECK(view.income_expected && view.incomes[0] == 1000 && view.incomes[1] == 1000);

  nexus_memory_object_clear(kept);
  kept.schedule         = pay.id;
  kept.due              = F_MARCH + 24;
  kept.day              = F_MARCH + 24;
  kept.amount           = 1000;
  kept.skipped          = TRUE;
  commitment.kept       = &kept;
  commitment.kept_count = 1u;
  F_CHECK(faustus_draft_forecast(&arena, &books, &tried, 1u, &view) == FF_NONE);
  F_CHECK(view.incomes[0] == 0 && view.incomes[1] == 1000);

  nexus_data_arena_release(&arena);
}

int main(void) {
  f_draft_test_lay();
  f_draft_test_forecast();
  f_draft_test_income();

  return 0;
}
