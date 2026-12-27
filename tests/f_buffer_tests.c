/*
The Buffer: its suggested size, what the suggestion is worked out from, how long
filling it takes and what left it without being marked unexpected.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

#define F_2025_MARCH     20148 /* 1 March 2025 */
#define F_2025_OCTOBER   20362
#define F_2026_JANUARY   20454
#define F_2026_FEB_END   20512
#define F_2026_MARCH     20513
#define F_SEPTEMBER      20697
#define F_OCTOBER        20727
#define F_NOVEMBER       20758
#define F_DECEMBER       20788
#define F_TODAY          20813 /* 26 December 2026 */
#define F_2027_MARCH_END 20908

#define F_BANK   1u
#define F_BUFFER 2u
#define F_OTHER  3u
#define F_SALARY 4u

static FaustusCurrency f_currency(const char *code) {
  FaustusCurrency currency = FAUSTUS_CURRENCY_NONE;

  F_CHECK(faustus_money_currency_parse(code, &currency));

  return currency;
}

/* Monthly periods from the 1st. */
static FaustusPeriodRule f_monthly(void) {
  FaustusPeriodRule rule;

  rule.rhythm.start = F_2026_JANUARY;
  rule.rhythm.every = 1u;
  rule.rhythm.unit  = FRU_MONTHS;
  rule.from         = F_2026_JANUARY;

  return rule;
}

static FaustusHistory *f_history(NexusDataArena *arena) {
  static FaustusCategory   salary;
  static FaustusChart      chart;
  static FaustusPeriodRule rule;

  salary.id            = f_id(F_SALARY);
  salary.income        = TRUE;
  chart.categories     = &salary;
  chart.category_count = 1u;
  rule                 = f_monthly();

  return faustus_history_create(arena, &chart, &rule, 1u, f_currency("EUR"), F_TODAY);
}

/* A purchase from a virtual account; an amount below zero is money in under the salary. */
static FaustusTransaction f_entry(FaustusLine *lines, uint8 id, FaustusDay day, FaustusAmount spent) {
  FaustusTransaction entry;
  NexusUUID          category = spent < 0 ? f_id(F_SALARY) : nexus_identity_uuid_nil();

  lines[0] = faustus_ledger_line_money(f_id(F_BANK), f_id(F_BUFFER), f_currency("EUR"), -spent, day);
  lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), category, f_currency("EUR"), spent);
  faustus_ledger_transaction_init(&entry, f_id(id), day, lines, 2u);

  return entry;
}

static void f_add(FaustusHistory *history, uint8 id, FaustusDay day, FaustusAmount spent, uint32 flags) {
  FaustusLine        lines[2];
  FaustusTransaction entry = f_entry(lines, id, day, spent);

  entry.flags = flags;
  F_CHECK(faustus_history_add(history, &entry) == FF_NONE);
}

static FaustusAmount f_income(const FaustusHistory *history) {
  FaustusAmount amount = -1;

  F_CHECK(faustus_history_income_monthly(history, &amount) == FF_NONE);

  return amount;
}

static void f_size_test(void) {
  F_CHECK(faustus_suggestion_buffer_size(0, 500) == 0);
  F_CHECK(faustus_suggestion_buffer_size(2000, 0) == 2000);
  F_CHECK(faustus_suggestion_buffer_size(2000, 2000) == 2000);
  F_CHECK(faustus_suggestion_buffer_size(2000, 2600) == 2600);
}

/* The average of the complete periods since the first income, over at most a year. */
static void f_income_test(NexusDataArena *arena) {
  FaustusHistory *history = f_history(arena);

  F_CHECK(f_income(history) == 0);

  /* Only the running period has income: that is all there is to go by. */
  f_add(history, 10u, F_DECEMBER + 3, -180000, 0u);
  F_CHECK(f_income(history) == 180000);

  /* September has 3000, October and November nothing: the running period does not count. */
  f_add(history, 11u, F_SEPTEMBER + 24, -300000, 0u);
  F_CHECK(f_income(history) == 100000);

  f_add(history, 12u, F_NOVEMBER + 24, -150000, 0u);
  F_CHECK(f_income(history) == 150000);

  /* Spending and a void salary are no income. */
  f_add(history, 13u, F_NOVEMBER + 2, 5000, 0u);
  f_add(history, 14u, F_NOVEMBER + 2, -99000, FAUSTUS_TRANSACTION_VOID);
  F_CHECK(f_income(history) == 150000);

  /* Income older than a year is not averaged. */
  history = f_history(arena);
  f_add(history, 15u, F_2025_OCTOBER, -300000, 0u);
  F_CHECK(f_income(history) == 0);
}

static void f_worst_test(NexusDataArena *arena) {
  FaustusHistory    *history = f_history(arena);
  FaustusLine        lines[2];
  FaustusTransaction refund;

  F_CHECK(faustus_history_worst_unexpected(history) == 0);

  f_add(history, 20u, F_2025_MARCH, 100, FAUSTUS_TRANSACTION_UNEXPECTED);
  f_add(history, 21u, F_2026_FEB_END, 200, FAUSTUS_TRANSACTION_UNEXPECTED);
  f_add(history, 22u, F_2026_FEB_END, 1000, 0u);
  F_CHECK(faustus_history_worst_unexpected(history) == 300);

  /* A year after the first, so the two are never both in twelve months with it. */
  f_add(history, 23u, F_2026_MARCH, 250, FAUSTUS_TRANSACTION_UNEXPECTED);
  F_CHECK(faustus_history_worst_unexpected(history) == 450);

  /* What a marked purchase gave back was not paid. */
  refund         = f_entry(lines, 24u, F_SEPTEMBER, 150);
  lines[0]       = faustus_ledger_line_money(f_id(F_BANK), f_id(F_BUFFER), f_currency("EUR"), 150, F_SEPTEMBER);
  lines[1]       = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), f_currency("EUR"), -150);
  refund.refunds = f_id(23u);
  F_CHECK(faustus_history_add(history, &refund) == FF_NONE);
  F_CHECK(faustus_history_worst_unexpected(history) == 300);
}

static void f_unmarked_test(void) {
  FaustusCurrency    euro = f_currency("EUR");
  FaustusLine        lines[2];
  FaustusTransaction entry = f_entry(lines, 30u, F_DECEMBER, 4000);

  F_CHECK(faustus_history_unmarked(&entry, f_id(F_BUFFER), euro) == 4000);
  F_CHECK(faustus_history_unmarked(&entry, f_id(F_OTHER), euro) == 0);
  F_CHECK(faustus_history_unmarked(&entry, f_id(F_BUFFER), f_currency("USD")) == 0);

  entry.flags = FAUSTUS_TRANSACTION_UNEXPECTED;
  F_CHECK(faustus_history_unmarked(&entry, f_id(F_BUFFER), euro) == 0);

  entry.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(faustus_history_unmarked(&entry, f_id(F_BUFFER), euro) == 0);

  /* A move out of it leaves it; a transfer that keeps the money in it does not. */
  entry.flags = 0u;
  lines[1]    = faustus_ledger_line_money(f_id(F_BANK), f_id(F_OTHER), euro, 4000, F_DECEMBER);
  F_CHECK(faustus_history_unmarked(&entry, f_id(F_BUFFER), euro) == 4000);
  F_CHECK(faustus_history_unmarked(&entry, f_id(F_OTHER), euro) == 0);

  lines[1] = faustus_ledger_line_money(f_id(F_OTHER), f_id(F_BUFFER), euro, 4000, F_DECEMBER);
  F_CHECK(faustus_history_unmarked(&entry, f_id(F_BUFFER), euro) == 0);
}

static void f_mark_test(void) {
  FaustusCategory    salary = {0};
  FaustusChart       chart  = {0};
  FaustusLine        lines[2];
  FaustusTransaction entry = f_entry(lines, 40u, F_DECEMBER, 4000);

  salary.id            = f_id(F_SALARY);
  salary.income        = TRUE;
  chart.categories     = &salary;
  chart.category_count = 1u;
  F_CHECK(faustus_history_mark_check(&chart, &entry) == FF_NONE);

  entry.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(faustus_history_mark_check(&chart, &entry) == FF_VOID_FINAL);

  entry = f_entry(lines, 41u, F_DECEMBER, -4000);
  F_CHECK(faustus_history_mark_check(&chart, &entry) == FF_NOT_PURCHASE);
}

static void f_fill_test(void) {
  FaustusPeriodRule rule    = f_monthly();
  FaustusDay        by      = 0;
  uint32            periods = 9u;

  F_CHECK(faustus_suggestion_buffer_fill(&rule, 1u, F_TODAY, 100000, 30000, &periods, &by) == FF_NONE);
  F_CHECK(periods == 4u);
  F_CHECK(by == F_2027_MARCH_END);

  F_CHECK(faustus_suggestion_buffer_fill(&rule, 1u, F_TODAY, -500, 30000, &periods, &by) == FF_NONE);
  F_CHECK(periods == 0u);
  F_CHECK(by == FAUSTUS_DAY_NONE);

  /* A refusal leaves what was there. */
  F_CHECK(faustus_suggestion_buffer_fill(&rule, 1u, F_TODAY, 100000, 1, &periods, &by) == FF_OVERFLOW);
  F_CHECK(periods == 0u);
}

int main(void) {
  NexusDataArena arena;

  nexus_data_arena_initialize(&arena);
  f_size_test();
  f_income_test(&arena);
  f_worst_test(&arena);
  f_unmarked_test();
  f_mark_test();
  f_fill_test();
  nexus_data_arena_release(&arena);

  return 0;
}
