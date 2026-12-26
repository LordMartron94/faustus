/*
Closing a period, rule changes from a period and the forecast of the coming ones.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

#define F_EURO_CODE "EUR"

/* Monthly periods from 1 January 2026. */
static FaustusPeriodRule f_monthly(void) {
  FaustusPeriodRule rule;

  rule.rhythm.start = 20454;
  rule.rhythm.every = 1u;
  rule.rhythm.unit  = FRU_MONTHS;
  rule.from         = 20454;

  return rule;
}

#define F_JANUARY_FIRST 20454
#define F_JANUARY_LAST  20484
#define F_FEBRUARY      20485
#define F_MARCH         20513
#define F_IN_MARCH      20520
#define F_APRIL         20544

static FaustusPeriod f_january(void) {
  FaustusPeriod period;

  period.first = F_JANUARY_FIRST;
  period.last  = F_JANUARY_LAST;

  return period;
}

static void f_close_check_test(void) {
  FaustusPeriod closed   = f_january();
  FaustusPeriod february = {F_FEBRUARY, F_MARCH - 1};

  F_CHECK(faustus_closing_check(NULL, 0u, f_january(), F_IN_MARCH) == FF_NONE);
  F_CHECK(faustus_closing_check(NULL, 0u, f_january(), F_JANUARY_LAST) == FF_PERIOD_RUNNING);
  F_CHECK(faustus_closing_check(&closed, 1u, f_january(), F_IN_MARCH) == FF_PERIOD_CLOSED);
  F_CHECK(faustus_closing_check(&closed, 1u, february, F_IN_MARCH) == FF_NONE);
  F_CHECK(faustus_closing_is_closed(&closed, 1u, F_JANUARY_LAST));
  F_CHECK(!faustus_closing_is_closed(&closed, 1u, F_FEBRUARY));
}

/* Money arriving on Unassigned to be divided. */
static FaustusTransaction f_income(FaustusLine *lines, FaustusDay day, FaustusAmount amount) {
  FaustusTransaction entry;
  FaustusCurrency    euro = FAUSTUS_CURRENCY_NONE;

  F_CHECK(faustus_money_currency_parse(F_EURO_CODE, &euro));
  lines[0] = faustus_ledger_line_money(f_id(1u), faustus_ledger_unassigned_id(), euro, amount, day);
  lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), euro, -amount);
  faustus_ledger_transaction_init(&entry, f_id(2u), day, lines, 2u);
  entry.flags = FAUSTUS_TRANSACTION_DIVIDE;

  return entry;
}

static void f_route_test(void) {
  FaustusPeriodRule  rule   = f_monthly();
  FaustusPeriod      closed = f_january();
  FaustusLine        lines[2];
  FaustusLine        old_lines[2];
  FaustusTransaction entry;
  FaustusTransaction before;

  /* Late income counts in the open period. */
  entry = f_income(lines, F_JANUARY_FIRST + 3, 100);
  F_CHECK(faustus_closing_route(&rule, 1u, &closed, 1u, NULL, &entry, F_IN_MARCH) == FF_NONE);
  F_CHECK(entry.period == F_MARCH);

  /* Income of an open period stays as it says. */
  entry = f_income(lines, F_FEBRUARY + 3, 100);
  F_CHECK(faustus_closing_route(&rule, 1u, &closed, 1u, NULL, &entry, F_IN_MARCH) == FF_NONE);
  F_CHECK(entry.period == FAUSTUS_DAY_NONE);

  /* A correction of income the closed period counted stays there. */
  before = f_income(old_lines, F_JANUARY_FIRST + 3, 100);
  before.flags |= FAUSTUS_TRANSACTION_VOID;
  entry = f_income(lines, F_FEBRUARY + 3, 110);
  F_CHECK(faustus_closing_route(&rule, 1u, &closed, 1u, &before, &entry, F_IN_MARCH) == FF_NONE);
  F_CHECK(entry.period == F_JANUARY_FIRST);

  /* One of income an open period counted does not move into the closed one. */
  before        = f_income(old_lines, F_JANUARY_FIRST + 3, 100);
  before.period = F_FEBRUARY;
  entry         = f_income(lines, F_JANUARY_FIRST + 4, 100);
  F_CHECK(faustus_closing_route(&rule, 1u, &closed, 1u, &before, &entry, F_IN_MARCH) == FF_NONE);
  F_CHECK(entry.period == F_FEBRUARY);

  /* Money that had not arrived was not counted: it arrives late. */
  before             = f_income(old_lines, F_JANUARY_FIRST + 3, 100);
  old_lines[0].moved = FAUSTUS_DAY_NONE;
  entry              = f_income(lines, F_JANUARY_FIRST + 3, 100);
  F_CHECK(faustus_closing_route(&rule, 1u, &closed, 1u, &before, &entry, F_IN_MARCH) == FF_NONE);
  F_CHECK(entry.period == F_MARCH);
}

static void f_adjustments_test(void) {
  FaustusPeriodFigures kept;
  FaustusPeriodFigures now;
  FaustusFigure        kept_accounts[2];
  FaustusFigure        now_accounts[2];
  FaustusAdjustment    out[4];
  uint32               count = 0u;

  nexus_memory_object_clear(kept);
  nexus_memory_object_clear(now);
  nexus_memory_object_clear(kept_accounts[0]);
  nexus_memory_object_clear(kept_accounts[1]);
  kept_accounts[0].virtual_account = f_id(10u);
  kept_accounts[0].spent           = 3000;
  kept_accounts[1].virtual_account = f_id(11u);
  kept_accounts[1].spent           = 500;
  kept.accounts                    = kept_accounts;
  kept.account_count               = 2u;
  kept.income                      = 10000;

  now_accounts[0]       = kept_accounts[0];
  now_accounts[1]       = kept_accounts[1];
  now_accounts[0].spent = 3500;
  now.accounts          = now_accounts;
  now.account_count     = 2u;
  now.income            = 10100;

  F_CHECK(faustus_closing_adjustments(&kept, &now, out, 4u, &count) == FF_NONE);
  F_CHECK(count == 2u);
  F_CHECK(nexus_uint128_compare(out[0].virtual_account, f_id(10u)) && out[0].amount == -500);
  F_CHECK(nexus_uint128_compare(out[1].virtual_account, faustus_ledger_unassigned_id()) && out[1].amount == 100);
  F_CHECK(faustus_closing_adjustments(&kept, &now, out, 1u, &count) == FF_CAPACITY && count == 2u);
}

static FaustusRuleState f_bucket_state(FaustusAmount amount) {
  FaustusRuleState state;

  nexus_memory_object_clear(state);
  state.id                     = f_id(30u);
  state.bucket.id              = f_id(30u);
  state.bucket.layer           = f_id(20u);
  state.bucket.virtual_account = f_id(10u);
  state.bucket.kind            = FBK_FIXED;
  state.bucket.amount          = amount;
  state.is_there               = amount != 0;

  return state;
}

/* A bucket of 500 that was 300 until March, and becomes 700 in April. */
static void f_rules_at_test(void) {
  FaustusPeriodRule rule = f_monthly();
  FaustusRuleChange changes[2];
  FaustusLayer      layer;
  FaustusBucket     bucket = f_bucket_state(500).bucket;
  FaustusRules      now;
  FaustusRules      then;
  NexusDataArena    arena;
  FaustusDay        from = 0;

  F_CHECK(faustus_rules_from(&rule, 1u, FAUSTUS_DAY_NONE, F_IN_MARCH, &from) == FF_NONE && from == F_MARCH);
  F_CHECK(faustus_rules_from(&rule, 1u, F_MARCH + 45, F_IN_MARCH, &from) == FF_NONE && from == F_APRIL);
  F_CHECK(faustus_rules_from(&rule, 1u, F_FEBRUARY, F_IN_MARCH, &from) == FF_RULE_PAST);

  layer.id   = f_id(20u);
  layer.rank = 1u;
  nexus_memory_object_clear(now);
  now.layers       = &layer;
  now.layer_count  = 1u;
  now.buckets      = &bucket;
  now.bucket_count = 1u;
  now.periods      = &rule;
  now.period_count = 1u;

  nexus_memory_object_clear(changes[0]);
  changes[0].kind    = FRK_BUCKET;
  changes[0].before  = f_bucket_state(300);
  changes[0].after   = f_bucket_state(500);
  changes[0].from    = F_MARCH;
  changes[0].applied = TRUE;
  changes[1]         = changes[0];
  changes[1].before  = f_bucket_state(500);
  changes[1].after   = f_bucket_state(700);
  changes[1].from    = F_APRIL;
  changes[1].applied = FALSE;

  nexus_data_arena_initialize(&arena);
  faustus_rules_at(&arena, &now, changes, 2u, F_FEBRUARY, &then);
  F_CHECK(then.bucket_count == 1u && then.buckets[0].amount == 300);
  faustus_rules_at(&arena, &now, changes, 2u, F_MARCH, &then);
  F_CHECK(then.bucket_count == 1u && then.buckets[0].amount == 500);
  faustus_rules_at(&arena, &now, changes, 2u, F_APRIL, &then);
  F_CHECK(then.bucket_count == 1u && then.buckets[0].amount == 700);

  /* A bucket that was added is not there before. */
  changes[0].before = f_bucket_state(0);
  faustus_rules_at(&arena, &now, changes, 1u, F_FEBRUARY, &then);
  F_CHECK(then.bucket_count == 0u && then.layer_count == 1u);

  /* A goal is its account's target and leftover rule. */
  nexus_memory_object_clear(changes[0]);
  changes[0].kind                           = FRK_GOAL;
  changes[0].from                           = F_APRIL;
  changes[0].before.id                      = f_id(10u);
  changes[0].after.id                       = f_id(10u);
  changes[0].after.is_there                 = TRUE;
  changes[0].after.target.virtual_account   = f_id(10u);
  changes[0].after.target.amount            = 900;
  changes[0].after.leftover.virtual_account = f_id(10u);
  faustus_rules_at(&arena, &now, changes, 1u, F_APRIL, &then);
  F_CHECK(then.target_count == 1u && then.targets[0].amount == 900 && then.leftover_count == 0u);
  nexus_data_arena_release(&arena);
}

/* One bucket of 500, spent or kept, over this period and two more; then raised to 700 from April. */
static void f_forecast_test(void) {
  FaustusPeriodRule    rule = f_monthly();
  FaustusRuleChange    change;
  FaustusLayer         layer;
  FaustusBucket        bucket = f_bucket_state(500).bucket;
  FaustusLeftoverRule  keep;
  FaustusRules         rules;
  FaustusPeriodFigures now;
  FaustusFigure        account;
  FaustusForecast      out[8];
  FaustusSchedule      schedule;
  FaustusCommitment    commitment;
  uint32               count = 0u;

  layer.id   = f_id(20u);
  layer.rank = 1u;
  nexus_memory_object_clear(rules);
  rules.layers       = &layer;
  rules.layer_count  = 1u;
  rules.buckets      = &bucket;
  rules.bucket_count = 1u;
  rules.periods      = &rule;
  rules.period_count = 1u;

  nexus_memory_object_clear(account);
  account.virtual_account = f_id(10u);
  account.before_spending = 800; /* 300 kept from before and 500 moved this period */
  account.divided         = 500;
  account.spent           = 200;
  nexus_memory_object_clear(now);
  now.period.first  = F_MARCH;
  now.period.last   = F_APRIL - 1;
  now.income        = 1000;
  now.accounts      = &account;
  now.account_count = 1u;

  /* By default the unspent returns: the account starts each coming period empty. */
  F_CHECK(faustus_waterfall_forecast(&rules, NULL, 0u, &now, NULL, 0u, NULL, 0u, NULL, 0u, 1000, 2u, out, 8u, &count) == FF_NONE);
  F_CHECK(count == 3u);
  F_CHECK(out[0].period == 0u && out[0].given == 500 && out[0].balance == 600);
  F_CHECK(out[1].period == 1u && out[1].given == 500 && out[1].balance == 0);
  F_CHECK(out[2].period == 2u && out[2].given == 500 && out[2].balance == 0);

  /* Kept money builds up, and a change holds from its period on. */
  keep.virtual_account = f_id(10u);
  keep.to              = nexus_identity_uuid_nil();
  keep.rule            = FL_KEEP;
  rules.leftovers      = &keep;
  rules.leftover_count = 1u;
  nexus_memory_object_clear(change);
  change.kind   = FRK_BUCKET;
  change.before = f_bucket_state(500);
  change.after  = f_bucket_state(700);
  change.from   = F_APRIL;

  F_CHECK(faustus_waterfall_forecast(&rules, &change, 1u, &now, NULL, 0u, NULL, 0u, NULL, 0u, 1000, 2u, out, 8u, &count) == FF_NONE);
  F_CHECK(out[0].given == 500 && out[0].balance == 600);
  F_CHECK(out[1].given == 700 && out[1].balance == 1300);
  F_CHECK(out[2].given == 700 && out[2].balance == 2000);
  F_CHECK(faustus_waterfall_forecast(&rules, &change, 1u, &now, NULL, 0u, NULL, 0u, NULL, 0u, 1000, 2u, out, 1u, &count) == FF_CAPACITY);
  F_CHECK(count == 3u);

  /* A bill of 800 on the 10th of each month, from this account: this month's is still open. */
  nexus_memory_object_clear(schedule);
  schedule.id              = f_id(40u);
  schedule.virtual_account = f_id(10u);
  schedule.rhythm.start    = F_MARCH + 9;
  schedule.rhythm.every    = 1u;
  schedule.rhythm.unit     = FRU_MONTHS;
  schedule.amount          = 800;
  schedule.end             = FAUSTUS_DAY_NONE;
  nexus_memory_object_clear(commitment);
  commitment.schedule = &schedule;
  commitment.since    = F_MARCH;

  F_CHECK(faustus_waterfall_forecast(&rules, NULL, 0u, &now, &commitment, 1u, NULL, 0u, NULL, 0u, 1000, 2u, out, 8u, &count) == FF_NONE);
  F_CHECK(out[0].balance == 600 && out[0].missing == 0);
  F_CHECK(out[1].balance == -500 && out[1].missing == 500);
  F_CHECK(out[2].balance == -800);
}

int main(void) {
  f_close_check_test();
  f_route_test();
  f_adjustments_test();
  f_rules_at_test();
  f_forecast_test();

  return 0;
}
