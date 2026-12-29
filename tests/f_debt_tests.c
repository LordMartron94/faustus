/*
Debts and claims: the proposed split, the projection, the payment that finishes
by a day, repayment orders and the lines of what happens to a debt, with worked
examples.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

#define F_DEBT 1u
#define F_BANK 2u
#define F_JAR  3u
#define F_CAT  4u
#define F_TWO  5u

/* 12% a year. */
#define F_RATE 120000u

static FaustusCurrency f_eur(void) {
  FaustusCurrency euro = FAUSTUS_CURRENCY_NONE;

  F_CHECK(faustus_money_currency_parse("EUR", &euro));

  return euro;
}

static FaustusDay f_day(int32 year, uint8 month, uint8 day) {
  NexusDateTime date = {0};

  date.year  = year;
  date.month = month;
  date.day   = day;

  return nexus_time_date_to_days(date);
}

static FaustusDebtTerms f_terms(uint8 debt, FaustusDay from, FaustusAmount payment, uint32 rate) {
  FaustusDebtTerms terms = {0};

  terms.debt            = f_id(debt);
  terms.rhythm.start    = from;
  terms.rhythm.every    = 1u;
  terms.rhythm.unit     = FRU_MONTHS;
  terms.payment         = payment;
  terms.from            = from;
  terms.rate_millionths = rate;

  return terms;
}

/* The interest of a proposed split is what the days since the last payment cost, never more than what is paid. */
static void f_debt_test_split(void) {
  FaustusDebtTerms terms    = f_terms(F_DEBT, f_day(2026, 1, 1), 10000, F_RATE);
  FaustusAmount    interest = 0;
  FaustusAmount    repaid   = 0;

  /* 1000.00 x 12% x 31/365 = 10.19 */
  F_CHECK(faustus_debt_split(&terms, 1u, 100000, f_day(2026, 1, 1), f_day(2026, 2, 1), 10000, &interest, &repaid) == FF_NONE);
  F_CHECK(interest == 1019 && repaid == 8981);

  F_CHECK(faustus_debt_split(&terms, 1u, 100000, f_day(2026, 1, 1), f_day(2026, 2, 1), 500, &interest, &repaid) == FF_NONE);
  F_CHECK(interest == 500 && repaid == 0);
}

/* A rate runs from the day of its terms: 31 days at 12% and 28 at 6% are 10.19 and 4.60, rounded once. */
static void f_debt_test_rate_change(void) {
  FaustusDebtTerms   terms[2];
  FaustusDebtOutlook outlook;
  FaustusAmount      interest = 0;
  FaustusAmount      repaid   = 0;

  terms[0]       = f_terms(F_DEBT, f_day(2026, 1, 1), 10000, F_RATE);
  terms[1]       = f_terms(F_DEBT, f_day(2026, 2, 1), 0, F_RATE / 2u);
  terms[1].pause = TRUE;
  F_CHECK(faustus_debt_split(terms, 2u, 100000, f_day(2026, 1, 1), f_day(2026, 3, 1), 10000, &interest, &repaid) == FF_NONE);
  F_CHECK(interest == 1479 && repaid == 8521);

  /* The same across a pause: interest runs through it, at its own rate. */
  terms[0]       = f_terms(F_DEBT, f_day(2026, 3, 1), 200000, F_RATE / 2u);
  terms[1]       = f_terms(F_DEBT, f_day(2026, 1, 1), 0, F_RATE);
  terms[1].pause = TRUE;
  F_CHECK(faustus_debt_project(terms, 2u, 100000, f_day(2026, 1, 1), NULL, 0u, &outlook) == FF_NONE);
  F_CHECK(outlook.free_on == f_day(2026, 3, 1) && outlook.interest == 1940);
}

/* Terms typed again for a day replace those of before it, for the days before the first too. */
static void f_debt_test_typed_again(void) {
  FaustusDebtTerms terms[2];
  FaustusAmount    interest = 0;
  FaustusAmount    repaid   = 0;

  terms[0] = f_terms(F_DEBT, f_day(2026, 2, 1), 10000, 0u);
  terms[1] = f_terms(F_DEBT, f_day(2026, 2, 1), 10000, F_RATE);
  F_CHECK(faustus_debt_split(terms, 2u, 100000, f_day(2026, 1, 1), f_day(2026, 2, 1), 10000, &interest, &repaid) == FF_NONE);
  F_CHECK(interest == 1019 && repaid == 8981);
}

static void f_debt_test_project(void) {
  FaustusDebtTerms   terms[3];
  FaustusExtra       extra = {0};
  FaustusDebtOutlook outlook;
  FaustusDay         today = f_day(2026, 1, 1);

  /* 1000.00 at 300.00 a month: three payments and a last one of 100.00. */
  terms[0] = f_terms(F_DEBT, f_day(2026, 1, 15), 30000, 0u);
  F_CHECK(faustus_debt_project(terms, 1u, 100000, today, NULL, 0u, &outlook) == FF_NONE);
  F_CHECK(outlook.free_on == f_day(2026, 4, 15) && outlook.interest == 0);

  /* 10.19 + 4.70 + 0.15 of interest. */
  terms[0] = f_terms(F_DEBT, f_day(2026, 2, 1), 50000, F_RATE);
  F_CHECK(faustus_debt_project(terms, 1u, 100000, today, NULL, 0u, &outlook) == FF_NONE);
  F_CHECK(outlook.free_on == f_day(2026, 4, 1) && outlook.interest == 1504);

  /* Extra money shortens. */
  terms[0]           = f_terms(F_DEBT, f_day(2026, 1, 15), 30000, 0u);
  extra.debt         = f_id(F_DEBT);
  extra.rhythm       = terms[0].rhythm;
  extra.rhythm.start = f_day(2026, 1, 20);
  extra.rhythm.every = 0u;
  extra.amount       = 70000;
  F_CHECK(faustus_debt_project(terms, 1u, 100000, today, &extra, 1u, &outlook) == FF_NONE);
  F_CHECK(outlook.free_on == f_day(2026, 1, 20));

  /* Or lowers the payment: 550.00 left after the extra, over the 11 payments to December. */
  terms[0]                      = f_terms(F_DEBT, f_day(2026, 1, 15), 10000, 0u);
  terms[0].extra_lowers_payment = TRUE;
  extra.amount                  = 55000;
  F_CHECK(faustus_debt_project(terms, 1u, 120000, today, &extra, 1u, &outlook) == FF_NONE);
  F_CHECK(outlook.free_on == f_day(2026, 12, 15));

  /* A pause from February asks nothing until the payments start again in April. */
  terms[0]       = f_terms(F_DEBT, f_day(2026, 1, 15), 50000, 0u);
  terms[1]       = f_terms(F_DEBT, f_day(2026, 2, 1), 0, 0u);
  terms[1].pause = TRUE;
  terms[2]       = f_terms(F_DEBT, f_day(2026, 4, 15), 50000, 0u);
  F_CHECK(faustus_debt_project(terms, 3u, 100000, today, NULL, 0u, &outlook) == FF_NONE);
  F_CHECK(outlook.free_on == f_day(2026, 4, 15));

  /* A payment below the interest never finishes. */
  terms[0] = f_terms(F_DEBT, f_day(2026, 2, 1), 500, F_RATE);
  F_CHECK(faustus_debt_project(terms, 1u, 100000, today, NULL, 0u, &outlook) == FF_NONE);
  F_CHECK(outlook.free_on == FAUSTUS_DAY_NONE);
}

/* A debt that outgrows what can be counted is never repaid, and a payment that finishes it is still found. */
static void f_debt_test_runaway(void) {
  FaustusDebtTerms   terms = f_terms(F_DEBT, f_day(2026, 2, 1), 500, 1000000u);
  FaustusDebtOutlook outlook;
  FaustusAmount      payment = 0;

  F_CHECK(faustus_debt_project(&terms, 1u, 100000000, f_day(2026, 1, 1), NULL, 0u, &outlook) == FF_NONE);
  F_CHECK(outlook.free_on == FAUSTUS_DAY_NONE);
  F_CHECK(faustus_debt_payment_by(&terms, 1u, 100000000, f_day(2026, 1, 1), f_day(2126, 1, 1), &payment) == FF_NONE);
  F_CHECK(payment > 8000000 && payment < 9000000);
}

/* Extra paid with each required payment follows the terms: it moves with their days and stops in a pause. */
static void f_debt_test_with_payments(void) {
  FaustusDebtTerms   terms[3];
  FaustusExtra       extra = {0};
  FaustusDebtOutlook outlook;

  extra.debt          = f_id(F_DEBT);
  extra.amount        = 20000;
  extra.with_payments = TRUE;

  /* 1000.00 at 300.00 and 200.00 extra: two payments. */
  terms[0] = f_terms(F_DEBT, f_day(2026, 1, 15), 30000, 0u);
  F_CHECK(faustus_debt_project(terms, 1u, 100000, f_day(2026, 1, 1), &extra, 1u, &outlook) == FF_NONE);
  F_CHECK(outlook.free_on == f_day(2026, 2, 15));

  terms[1]       = f_terms(F_DEBT, f_day(2026, 2, 1), 0, 0u);
  terms[1].pause = TRUE;
  terms[2]       = f_terms(F_DEBT, f_day(2026, 4, 20), 30000, 0u);
  F_CHECK(faustus_debt_project(terms, 3u, 100000, f_day(2026, 1, 1), &extra, 1u, &outlook) == FF_NONE);
  F_CHECK(outlook.free_on == f_day(2026, 4, 20));
}

static void f_debt_test_payment_by(void) {
  FaustusDebtTerms terms   = f_terms(F_DEBT, f_day(2026, 1, 15), 100, 0u);
  FaustusAmount    payment = 0;

  F_CHECK(faustus_debt_payment_by(&terms, 1u, 100000, f_day(2026, 1, 1), f_day(2026, 4, 30), &payment) == FF_NONE);
  F_CHECK(payment == 25000);

  F_CHECK(faustus_debt_payment_by(&terms, 1u, 100000, f_day(2026, 1, 1), f_day(2026, 1, 10), &payment) == FF_DEBT_UNPAYABLE);
}

static void f_debt_test_order(void) {
  FaustusDebtTerms   first  = f_terms(F_DEBT, f_day(2026, 1, 15), 10000, 0u);
  FaustusDebtTerms   second = f_terms(F_TWO, f_day(2026, 1, 15), 10000, 0u);
  FaustusDebtOwed    debts[2];
  FaustusDebtOutlook outlooks[2];
  FaustusPeriodRule  rule = {0};

  rule.rhythm.start = f_day(2026, 1, 1);
  rule.rhythm.every = 1u;
  rule.rhythm.unit  = FRU_MONTHS;
  rule.from         = rule.rhythm.start;

  nexus_memory_object_clear(debts);
  debts[0].terms      = &first;
  debts[0].term_count = 1u;
  debts[0].debt       = f_id(F_DEBT);
  debts[0].owed       = 60000;
  debts[1].terms      = &second;
  debts[1].term_count = 1u;
  debts[1].debt       = f_id(F_TWO);
  debts[1].owed       = 90000;

  /* 200.00 extra each month goes to the first until it is repaid, then to the second. */
  F_CHECK(faustus_debt_order(debts, 2u, FDO_OWN, 20000, &rule, 1u, f_day(2026, 1, 1), outlooks) == FF_NONE);
  F_CHECK(outlooks[0].free_on == f_day(2026, 3, 1));
  F_CHECK(outlooks[1].free_on == f_day(2026, 5, 15));

  /* Smallest first is the same here; the dearer one first changes it. */
  F_CHECK(faustus_debt_order(debts, 2u, FDO_SMALLEST_FIRST, 20000, &rule, 1u, f_day(2026, 1, 1), outlooks) == FF_NONE);
  F_CHECK(outlooks[0].free_on == f_day(2026, 3, 1));

  second.rate_millionths = F_RATE;
  F_CHECK(faustus_debt_order(debts, 2u, FDO_HIGHEST_INTEREST, 20000, &rule, 1u, f_day(2026, 1, 1), outlooks) == FF_NONE);
  F_CHECK(outlooks[1].free_on < outlooks[0].free_on);
}

/* A chart with a counted bank, a virtual account, a spending category and one debt. */
static FaustusChart f_chart(FaustusAccount accounts[2], FaustusVirtualAccount virtual_accounts[2], FaustusCategory *category) {
  FaustusChart chart = {0};

  nexus_memory_object_clear(accounts[0]);
  nexus_memory_object_clear(accounts[1]);

  accounts[0].id             = f_id(F_BANK);
  accounts[0].kind           = FAK_MONEY;
  accounts[0].counted        = TRUE;
  accounts[1].id             = f_id(F_DEBT);
  accounts[1].kind           = FAK_DEBT;
  virtual_accounts[0].id     = faustus_ledger_unassigned_id();
  virtual_accounts[0].closed = FALSE;
  virtual_accounts[1].id     = f_id(F_JAR);
  virtual_accounts[1].closed = FALSE;
  category->id               = f_id(F_CAT);
  category->parent           = nexus_identity_uuid_nil();
  category->income           = FALSE;

  chart.accounts              = accounts;
  chart.account_count         = 2u;
  chart.virtual_accounts      = virtual_accounts;
  chart.virtual_account_count = 2u;
  chart.categories            = category;
  chart.category_count        = 1u;

  return chart;
}

/* What the lines of one event do to the debt, the money and the world. */
static FaustusTransactionKind f_event(const FaustusChart *chart, FaustusDebtEventKind kind, boolean is_claim, FaustusAmount amount,
                                      FaustusAmount interest, FaustusAmount *out_debt, FaustusAmount *out_money, FaustusAmount *out_outside) {
  FaustusDebtEvent   event = {0};
  FaustusLine        lines[FAUSTUS_DEBT_LINES];
  FaustusTransaction made;
  uint32             count = 0u;
  uint32             index;

  event.kind     = kind;
  event.is_claim = is_claim;
  event.debt     = f_id(F_DEBT);
  event.category = f_id(F_CAT);
  event.currency = f_eur();
  event.amount   = amount;
  event.interest = interest;
  event.day      = f_day(2026, 2, 1);

  if (kind == FDV_ADVANCE || kind == FDV_PAYMENT) {
    event.account = f_id(F_BANK);
  }

  F_CHECK(faustus_debt_lines(&event, chart, lines, &count) == FF_NONE);
  faustus_ledger_transaction_init(&made, f_id(9u), event.day, lines, count);
  F_CHECK(faustus_ledger_transaction_check(chart, &made, NULL) == FF_NONE);

  *out_debt    = 0;
  *out_money   = 0;
  *out_outside = 0;

  for (index = 0u; index < count; index++) {
    *out_debt += lines[index].account_kind == FAK_DEBT ? lines[index].amount : 0;
    *out_money += lines[index].account_kind == FAK_MONEY ? lines[index].amount : 0;
    *out_outside += lines[index].account_kind == FAK_OUTSIDE ? lines[index].amount : 0;
  }

  return faustus_ledger_transaction_kind(chart, &made);
}

/* Only interest and fees are expenses; borrowed money is never income; lending is neither. */
static void f_debt_test_lines(void) {
  FaustusAccount        accounts[2];
  FaustusVirtualAccount virtual_accounts[2];
  FaustusCategory       category;
  FaustusChart          chart = f_chart(accounts, virtual_accounts, &category);
  FaustusAmount         debt  = 0;
  FaustusAmount         money = 0;
  FaustusAmount         out   = 0;

  F_CHECK(f_event(&chart, FDV_OPENING, FALSE, 100000, 0, &debt, &money, &out) == FTK_OPENING);
  F_CHECK(debt == -100000 && money == 0 && out == 0);

  F_CHECK(f_event(&chart, FDV_ADVANCE, FALSE, 100000, 0, &debt, &money, &out) == FTK_OTHER);
  F_CHECK(debt == -100000 && money == 100000 && out == 0);

  F_CHECK(f_event(&chart, FDV_ADVANCE, TRUE, 5000, 0, &debt, &money, &out) == FTK_OTHER);
  F_CHECK(debt == 5000 && money == -5000 && out == 0);

  F_CHECK(f_event(&chart, FDV_PAYMENT, FALSE, 10000, 1019, &debt, &money, &out) == FTK_OTHER);
  F_CHECK(debt == 8981 && money == -10000 && out == 1019);

  F_CHECK(f_event(&chart, FDV_PAYMENT, TRUE, 5000, 0, &debt, &money, &out) == FTK_OTHER);
  F_CHECK(debt == -5000 && money == 5000 && out == 0);

  F_CHECK(f_event(&chart, FDV_CHARGE, FALSE, 1500, 0, &debt, &money, &out) == FTK_EXPENSE);
  F_CHECK(debt == -1500 && money == 0 && out == 1500);

  F_CHECK(f_event(&chart, FDV_WRITE_OFF, TRUE, 5000, 0, &debt, &money, &out) == FTK_OTHER);
  F_CHECK(debt == -5000 && money == 0 && out == 0);

  F_CHECK(faustus_debt_check(0) == FF_NONE);
  F_CHECK(faustus_debt_check(-1) == FF_DEBT_OVERPAID);
}

/* A required payment is a schedule towards the debt: it settles with its interest and is a bill. */
static void f_debt_test_required(void) {
  FaustusAccount        accounts[2];
  FaustusVirtualAccount virtual_accounts[2];
  FaustusCategory       category;
  FaustusChart          chart      = f_chart(accounts, virtual_accounts, &category);
  FaustusSchedule       schedule   = {0};
  FaustusCommitment     commitment = {0};
  FaustusPeriodRule     rule       = {0};
  FaustusPeriod         period;
  FaustusLine           lines[FAUSTUS_DEBT_LINES];
  FaustusTransaction    made;
  FaustusBill           bills[2];
  uint32                count = 0u;

  schedule.id              = f_id(8u);
  schedule.account         = f_id(F_BANK);
  schedule.to_account      = f_id(F_DEBT);
  schedule.virtual_account = f_id(F_JAR);
  schedule.currency        = f_eur();
  schedule.amount          = 10000;
  schedule.rhythm.start    = f_day(2026, 2, 15);
  schedule.rhythm.every    = 1u;
  schedule.rhythm.unit     = FRU_MONTHS;
  schedule.end             = FAUSTUS_DAY_NONE;
  schedule.repays          = TRUE;

  F_CHECK(faustus_schedule_check(&schedule) == FF_NONE);
  F_CHECK(faustus_schedule_lines(&schedule, &chart, 10000, f_day(2026, 2, 15), lines) == FF_NONE);
  F_CHECK(lines[1].account_kind == FAK_DEBT && lines[1].amount == 10000);

  F_CHECK(faustus_debt_interest_lines(&schedule.to_account, FALSE, f_id(F_CAT), f_eur(), 1019, &lines[FAUSTUS_SCHEDULE_LINES]) == FF_NONE);
  faustus_ledger_transaction_init(&made, f_id(9u), f_day(2026, 2, 15), lines, FAUSTUS_DEBT_LINES);
  F_CHECK(faustus_ledger_transaction_check(&chart, &made, NULL) == FF_NONE);
  F_CHECK(faustus_schedule_paid(&schedule, &made) == 10000);

  commitment.schedule = &schedule;
  commitment.since    = schedule.rhythm.start;
  rule.rhythm.start   = f_day(2026, 1, 1);
  rule.rhythm.every   = 1u;
  rule.rhythm.unit    = FRU_MONTHS;
  rule.from           = rule.rhythm.start;
  F_CHECK(faustus_period_containing(&rule, 1u, f_day(2026, 2, 1), &period) == FF_NONE);
  F_CHECK(faustus_schedule_bills(&commitment, 1u, NULL, 0u, &rule, 1u, period, bills, 2u, &count) == FF_NONE);
  F_CHECK(count == 1u && bills[0].amount == 10000);
}

/* A claim's required payment comes into the account and brings the claim down; it is no bill. */
static void f_debt_test_expected_claim(void) {
  FaustusAccount        accounts[2];
  FaustusVirtualAccount virtual_accounts[2];
  FaustusCategory       category;
  FaustusChart          chart      = f_chart(accounts, virtual_accounts, &category);
  FaustusSchedule       schedule   = {0};
  FaustusCommitment     commitment = {0};
  FaustusPeriodRule     rule       = {0};
  FaustusPeriod         period;
  FaustusLine           lines[FAUSTUS_DEBT_LINES];
  FaustusTransaction    made;
  FaustusBill           bills[2];
  uint32                count = 0u;

  schedule.id              = f_id(8u);
  schedule.account         = f_id(F_BANK);
  schedule.to_account      = f_id(F_DEBT);
  schedule.virtual_account = f_id(F_JAR);
  schedule.currency        = f_eur();
  schedule.amount          = 10000;
  schedule.rhythm.start    = f_day(2026, 2, 15);
  schedule.rhythm.every    = 1u;
  schedule.rhythm.unit     = FRU_MONTHS;
  schedule.end             = FAUSTUS_DAY_NONE;
  schedule.income          = TRUE;

  F_CHECK(faustus_schedule_check(&schedule) == FF_SAME_PLACE);

  schedule.repays = TRUE;

  F_CHECK(faustus_schedule_check(&schedule) == FF_NONE);
  F_CHECK(faustus_schedule_lines(&schedule, &chart, 10000, f_day(2026, 2, 15), lines) == FF_NONE);
  F_CHECK(lines[0].account_kind == FAK_MONEY && lines[0].amount == 10000);
  F_CHECK(lines[1].account_kind == FAK_DEBT && lines[1].amount == -10000);

  F_CHECK(faustus_debt_interest_lines(&schedule.to_account, TRUE, f_id(F_CAT), f_eur(), 1019, &lines[FAUSTUS_SCHEDULE_LINES]) == FF_NONE);
  faustus_ledger_transaction_init(&made, f_id(9u), f_day(2026, 2, 15), lines, FAUSTUS_DEBT_LINES);
  F_CHECK(faustus_ledger_transaction_check(&chart, &made, NULL) == FF_NONE);
  F_CHECK(faustus_schedule_paid(&schedule, &made) == 10000);

  commitment.schedule = &schedule;
  commitment.since    = schedule.rhythm.start;
  rule.rhythm.start   = f_day(2026, 1, 1);
  rule.rhythm.every   = 1u;
  rule.rhythm.unit    = FRU_MONTHS;
  rule.from           = rule.rhythm.start;
  F_CHECK(faustus_period_containing(&rule, 1u, f_day(2026, 2, 1), &period) == FF_NONE);
  F_CHECK(faustus_schedule_bills(&commitment, 1u, NULL, 0u, &rule, 1u, period, bills, 2u, &count) == FF_NONE);
  F_CHECK(count == 0u);
}

int main(void) {
  f_debt_test_split();
  f_debt_test_rate_change();
  f_debt_test_typed_again();
  f_debt_test_project();
  f_debt_test_runaway();
  f_debt_test_with_payments();
  f_debt_test_payment_by();
  f_debt_test_order();
  f_debt_test_lines();
  f_debt_test_required();
  f_debt_test_expected_claim();

  return 0;
}
