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

int main(void) {
  f_close_check_test();
  f_route_test();
  f_adjustments_test();

  return 0;
}
