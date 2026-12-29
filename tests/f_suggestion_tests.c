/*
What is suggested to the owner: the moves, the shortfalls, the debt to pay, the
schedules spotted in the past and the estimates that drifted.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

#define F_2026_JANUARY  20454
#define F_DECEMBER      20788
#define F_DECEMBER_END  20818
#define F_TODAY         20813 /* 26 December 2026 */
#define F_2027_JUNE     20970
#define F_CAPACITY_USED 32u

#define F_BANK      1u
#define F_HOLIDAY   10u /* keeps its money and has a target without a date */
#define F_FUN       11u /* returns its money */
#define F_RENT      12u /* covers the bills */
#define F_CAR       13u /* has a dated target */
#define F_SPARE     14u /* keeps its money and has no target */
#define F_BUFFER    15u
#define F_GROCERIES 16u
#define F_VIRTUALS  8u /* Unassigned first, as in the module's chart */

static FaustusCurrency f_currency(void) {
  FaustusCurrency currency = FAUSTUS_CURRENCY_NONE;

  F_CHECK(faustus_money_currency_parse("EUR", &currency));

  return currency;
}

/* The budget of these tests: what each virtual account holds is the caller's. */
typedef struct FBudget {
  FaustusVirtualAccount virtuals[F_VIRTUALS];
  FaustusBucket         buckets[3];
  FaustusTarget         targets[3];

  FaustusSchedule      schedule;
  FaustusCommitment    commitment;
  FaustusChart         chart;
  FaustusRules         rules;
  FaustusPeriodFigures figures;
  FaustusBalances     *balances;

  FaustusSuggestionBooks books;
} FBudget;

/* Money of a day into a virtual account, below zero out of it, as an opening line. */
static void f_holds(FBudget *budget, uint8 id, uint8 virtual_account, FaustusAmount amount) {
  FaustusLine        lines[2];
  FaustusTransaction entry;
  NexusUUID          into = virtual_account == 0u ? faustus_ledger_unassigned_id() : f_id(virtual_account);

  lines[0] = faustus_ledger_line_money(f_id(F_BANK), into, f_currency(), amount, F_DECEMBER);
  lines[1] = faustus_ledger_line_other(FAK_OPENING, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), f_currency(), -amount);
  faustus_ledger_transaction_init(&entry, f_id(id), F_DECEMBER, lines, 2u);
  F_CHECK(faustus_balances_add(budget->balances, &entry) == FF_NONE);
}

static FaustusBucket f_bucket(uint8 virtual_account, FaustusBucketKind kind) {
  FaustusBucket bucket;

  nexus_memory_object_clear(bucket);
  bucket.id              = f_id((uint8)(100u + virtual_account));
  bucket.virtual_account = f_id(virtual_account);
  bucket.kind            = kind;

  return bucket;
}

static FaustusTarget f_target(uint8 virtual_account, FaustusAmount amount, FaustusDay by) {
  FaustusTarget target;

  target.virtual_account = f_id(virtual_account);
  target.amount          = amount;
  target.by              = by;

  return target;
}

static void f_budget(NexusDataArena *arena, FBudget *budget) {
  uint32 index;

  nexus_memory_object_clear(*budget);

  budget->virtuals[0].id = faustus_ledger_unassigned_id();

  for (index = 1u; index < F_VIRTUALS; index++) {
    budget->virtuals[index].id = f_id((uint8)(F_HOLIDAY + index - 1u));
  }

  budget->buckets[0] = f_bucket(F_FUN, FBK_FIXED);
  budget->buckets[1] = f_bucket(F_RENT, FBK_BILLS);
  budget->buckets[2] = f_bucket(F_GROCERIES, FBK_FIXED);
  budget->targets[0] = f_target(F_HOLIDAY, 100000, FAUSTUS_DAY_NONE);
  budget->targets[1] = f_target(F_CAR, 40000, F_2027_JUNE);
  budget->targets[2] = f_target(F_BUFFER, 50000, FAUSTUS_DAY_NONE);

  budget->chart.virtual_accounts      = budget->virtuals;
  budget->chart.virtual_account_count = F_VIRTUALS;
  budget->rules.buckets               = budget->buckets;
  budget->rules.bucket_count          = 3u;
  budget->rules.targets               = budget->targets;
  budget->rules.target_count          = 3u;
  budget->rules.currency              = f_currency();
  budget->figures.period.first        = F_DECEMBER;
  budget->figures.period.last         = F_DECEMBER_END;
  budget->balances                    = faustus_balances_create(arena, F_TODAY);

  budget->books.chart    = &budget->chart;
  budget->books.rules    = &budget->rules;
  budget->books.balances = budget->balances;
  budget->books.figures  = &budget->figures;
  budget->books.buffer   = f_id(F_BUFFER);
  budget->books.today    = F_TODAY;
}

static boolean f_says(const FaustusSuggestion *suggestion, FaustusSuggestionKind kind, uint8 subject, uint8 other, FaustusAmount amount) {
  NexusUUID nil = nexus_identity_uuid_nil();

  return suggestion->kind == kind && nexus_uint128_compare(suggestion->subject, subject == 0u ? nil : f_id(subject)) &&
         nexus_uint128_compare(suggestion->other, other == 0u ? nil : f_id(other)) && suggestion->amount == amount;
}

static uint32 f_moves(const FBudget *budget, FaustusSuggestion *out_suggestions) {
  uint32 count = 0u;

  F_CHECK(faustus_suggestion_moves(&budget->books, out_suggestions, F_CAPACITY_USED, &count) == FF_NONE);

  return count;
}

static void f_test_overspent(void) {
  FaustusSuggestion out[F_CAPACITY_USED];
  FaustusSpending   unexpected;
  NexusDataArena    arena;
  FBudget           budget;
  uint64            state;

  nexus_data_arena_initialize(&arena);
  f_budget(&arena, &budget);
  f_holds(&budget, 1u, F_GROCERIES, -10000);
  f_holds(&budget, 2u, F_HOLIDAY, 90000);
  f_holds(&budget, 3u, F_FUN, 3000);
  f_holds(&budget, 4u, F_RENT, 90000);
  f_holds(&budget, 5u, F_CAR, 90000);
  f_holds(&budget, 6u, F_SPARE, 90000);
  f_holds(&budget, 7u, F_BUFFER, 90000);
  f_holds(&budget, 8u, 0u, 2000);

  /* Unassigned, then the returning account, then one without a target: never the bills, the dated target or the Buffer. */
  F_CHECK(f_moves(&budget, out) == 3u);
  F_CHECK(nexus_uint128_compare(out[0].other, faustus_ledger_unassigned_id()) && out[0].amount == 2000);
  F_CHECK(f_says(&out[1], FSK_OVERSPENT, F_GROCERIES, F_FUN, 3000));
  F_CHECK(f_says(&out[2], FSK_OVERSPENT, F_GROCERIES, F_SPARE, 5000));
  state = out[1].state;

  /* The Buffer gives only what unexpected purchases took, ahead of the others. */
  unexpected.virtual_account    = f_id(F_GROCERIES);
  unexpected.amount             = 6000;
  budget.books.unexpected       = &unexpected;
  budget.books.unexpected_count = 1u;
  F_CHECK(f_moves(&budget, out) == 3u);
  F_CHECK(f_says(&out[1], FSK_OVERSPENT, F_GROCERIES, F_BUFFER, 6000));
  F_CHECK(f_says(&out[2], FSK_OVERSPENT, F_GROCERIES, F_FUN, 2000));
  F_CHECK(out[1].state == state);

  /* A deeper shortfall is something new. */
  f_holds(&budget, 9u, F_GROCERIES, -1);
  F_CHECK(f_moves(&budget, out) > 0u && out[0].state != state);
  nexus_data_arena_release(&arena);
}

/* Unassigned is offered once, and what waits for the division not at all. */
static void f_test_overspent_unassigned(void) {
  FaustusSuggestion out[F_CAPACITY_USED];
  NexusDataArena    arena;
  FBudget           budget;

  nexus_data_arena_initialize(&arena);
  f_budget(&arena, &budget);
  f_holds(&budget, 1u, F_GROCERIES, -5000);
  f_holds(&budget, 8u, 0u, 2000);

  F_CHECK(f_moves(&budget, out) == 1u);
  F_CHECK(nexus_uint128_compare(out[0].other, faustus_ledger_unassigned_id()) && out[0].amount == 2000);

  budget.books.waiting = 1500;
  F_CHECK(f_moves(&budget, out) == 1u);
  F_CHECK(nexus_uint128_compare(out[0].other, faustus_ledger_unassigned_id()) && out[0].amount == 500);
  nexus_data_arena_release(&arena);
}

static void f_test_idle(void) {
  FaustusSuggestion out[F_CAPACITY_USED];
  NexusDataArena    arena;
  FBudget           budget;

  nexus_data_arena_initialize(&arena);
  f_budget(&arena, &budget);
  f_holds(&budget, 8u, 0u, 200000);
  f_holds(&budget, 1u, F_GROCERIES, -1000);

  /* A rent of 700.00 that was due on 1 December and is not paid. */
  budget.schedule.id              = f_id(50u);
  budget.schedule.account         = f_id(F_BANK);
  budget.schedule.virtual_account = f_id(F_RENT);
  budget.schedule.rhythm.start    = F_DECEMBER;
  budget.schedule.rhythm.every    = 1u;
  budget.schedule.rhythm.unit     = FRU_MONTHS;
  budget.schedule.amount          = 70000;
  budget.schedule.currency        = f_currency();
  budget.schedule.end             = FAUSTUS_DAY_NONE;
  budget.commitment.schedule      = &budget.schedule;
  budget.commitment.since         = F_DECEMBER;
  budget.books.commitments        = &budget.commitment;
  budget.books.commitment_count   = 1u;

  F_CHECK(f_moves(&budget, out) == 4u);
  F_CHECK(out[0].kind == FSK_OVERSPENT && out[0].amount == 1000);
  F_CHECK(out[1].kind == FSK_IDLE_MONEY && nexus_uint128_compare(out[1].subject, f_id(F_RENT)) && out[1].amount == 70000);
  F_CHECK(nexus_uint128_compare(out[1].other, faustus_ledger_unassigned_id()));
  F_CHECK(nexus_uint128_compare(out[2].subject, f_id(F_CAR)) && out[2].amount == 40000);
  F_CHECK(nexus_uint128_compare(out[3].subject, f_id(F_BUFFER)) && out[3].amount == 50000);
  nexus_data_arena_release(&arena);

  /* What the period's division still has to take from Unassigned is not idle. */
  nexus_data_arena_initialize(&arena);
  f_budget(&arena, &budget);
  budget.rules.target_count = 0u;
  f_holds(&budget, 8u, 0u, 1234);
  budget.books.waiting = 1000;
  F_CHECK(f_moves(&budget, out) == 1u && f_says(&out[0], FSK_IDLE_MONEY, 0u, 0u, 234));
  budget.books.waiting = 2000;
  F_CHECK(f_moves(&budget, out) == 0u);
  nexus_data_arena_release(&arena);

  /* With nowhere for it to go, only the amount is said. */
  nexus_data_arena_initialize(&arena);
  f_budget(&arena, &budget);
  budget.rules.target_count = 0u;
  f_holds(&budget, 8u, 0u, 1234);
  F_CHECK(f_moves(&budget, out) == 1u);
  F_CHECK(f_says(&out[0], FSK_IDLE_MONEY, 0u, 0u, 1234));
  nexus_data_arena_release(&arena);
}

#define F_SEPTEMBER 20697
#define F_OCTOBER   20727
#define F_NOVEMBER  20758
#define F_PARTY     40u
#define F_CATEGORY  41u

static FaustusHistory *f_history(NexusDataArena *arena) {
  static FaustusCategory   category;
  static FaustusChart      chart;
  static FaustusPeriodRule rule;

  category.id          = f_id(F_CATEGORY);
  chart.categories     = &category;
  chart.category_count = 1u;
  rule.rhythm.start    = F_2026_JANUARY;
  rule.rhythm.every    = 1u;
  rule.rhythm.unit     = FRU_MONTHS;
  rule.from            = F_2026_JANUARY;

  return faustus_history_create(arena, &chart, &rule, 1u, f_currency(), F_TODAY);
}

static void f_moved(FaustusHistory *history, uint8 id, FaustusDay day, uint8 from, uint8 into, FaustusAmount amount, uint32 flags) {
  FaustusLine        lines[2];
  FaustusTransaction entry;

  lines[0] = faustus_ledger_line_money(f_id(F_BANK), f_id(from), f_currency(), -amount, day);
  lines[1] = faustus_ledger_line_money(f_id(F_BANK), f_id(into), f_currency(), amount, day);
  faustus_ledger_transaction_init(&entry, f_id(id), day, lines, 2u);
  entry.flags = flags;
  F_CHECK(faustus_history_add(history, &entry) == FF_NONE);
}

static uint32 f_repeated(const FaustusHistory *history, FaustusSuggestion *out_suggestions) {
  uint32 count = 0u;

  F_CHECK(faustus_suggestion_repeated_moves(history, out_suggestions, F_CAPACITY_USED, &count) == FF_NONE);

  return count;
}

static void f_test_repeated(void) {
  FaustusSuggestion out[F_CAPACITY_USED];
  NexusDataArena    arena;
  FaustusHistory   *history;
  uint64            state;

  nexus_data_arena_initialize(&arena);
  history = f_history(&arena);
  f_moved(history, 1u, F_SEPTEMBER, F_FUN, F_GROCERIES, 3000, 0u);
  f_moved(history, 2u, F_OCTOBER, F_FUN, F_GROCERIES, 5000, 0u);
  F_CHECK(f_repeated(history, out) == 0u);

  /* The waterfall's moves and a void one are not the owner's. */
  f_moved(history, 3u, F_NOVEMBER, F_FUN, F_GROCERIES, 100, FAUSTUS_TRANSACTION_DIVISION);
  f_moved(history, 4u, F_NOVEMBER, F_FUN, F_GROCERIES, 100, FAUSTUS_TRANSACTION_VOID);
  F_CHECK(f_repeated(history, out) == 0u);

  /* Three of the last four periods: the middle amount. */
  f_moved(history, 5u, F_DECEMBER, F_FUN, F_GROCERIES, 9000, 0u);
  F_CHECK(f_repeated(history, out) == 1u);
  F_CHECK(f_says(&out[0], FSK_REPEATED_MOVE, F_GROCERIES, F_FUN, 5000));
  state = out[0].state;

  /* Another one is something new. */
  f_moved(history, 6u, F_DECEMBER + 1, F_FUN, F_GROCERIES, 1, 0u);
  F_CHECK(f_repeated(history, out) == 1u && out[0].state != state);
  nexus_data_arena_release(&arena);
}

/* Setting aside for an order and moving back to Unassigned are no moves to budget for. */
static void f_test_repeated_left_out(void) {
  static const FaustusDay days[3] = {F_OCTOBER, F_NOVEMBER, F_DECEMBER};

  FaustusSuggestion out[F_CAPACITY_USED];
  FaustusLine       lines[2];
  NexusDataArena    arena;
  FaustusHistory   *history;
  uint32            index;

  nexus_data_arena_initialize(&arena);
  history = f_history(&arena);

  for (index = 0u; index < 3u; index++) {
    FaustusTransaction entry;

    lines[0] = faustus_ledger_line_money(f_id(F_BANK), f_id(F_FUN), f_currency(), -5000, days[index]);
    lines[1] = faustus_ledger_line_money(f_id(F_BANK), faustus_ledger_due_later_id(), f_currency(), 5000, days[index]);
    faustus_ledger_transaction_init(&entry, f_id((uint8)(index + 1u)), days[index], lines, 2u);
    F_CHECK(faustus_history_add(history, &entry) == FF_NONE);

    lines[0] = faustus_ledger_line_money(f_id(F_BANK), f_id(F_GROCERIES), f_currency(), -700, days[index]);
    lines[1] = faustus_ledger_line_money(f_id(F_BANK), faustus_ledger_unassigned_id(), f_currency(), 700, days[index]);
    faustus_ledger_transaction_init(&entry, f_id((uint8)(index + 4u)), days[index], lines, 2u);
    F_CHECK(faustus_history_add(history, &entry) == FF_NONE);
  }

  F_CHECK(f_repeated(history, out) == 0u);
  nexus_data_arena_release(&arena);
}

static void f_test_shortfalls(void) {
  FaustusSuggestion out[F_CAPACITY_USED];
  FaustusForecast   forecast[4];
  NexusDataArena    arena;
  FBudget           budget;
  uint32            count = 0u;

  nexus_data_arena_initialize(&arena);
  f_budget(&arena, &budget);
  nexus_memory_object_clear(forecast);
  forecast[0].virtual_account = f_id(F_CAR);
  forecast[0].period          = 1u;
  forecast[0].missing         = 1000;
  forecast[1].virtual_account = f_id(F_CAR);
  forecast[1].period          = 3u;
  forecast[1].missing         = 4001;
  /* Neither bills nor a dated target: being short of it is not this suggestion's. */
  forecast[2].virtual_account = f_id(F_SPARE);
  forecast[2].missing         = 500;
  forecast[3].virtual_account = f_id(F_RENT);
  forecast[3].missing         = 0;

  /* 1000 by the second period is 500 a period, 4001 by the fourth 1001. */
  F_CHECK(faustus_suggestion_shortfalls(&budget.books, forecast, 4u, out, F_CAPACITY_USED, &count) == FF_NONE);
  F_CHECK(count == 1u);
  F_CHECK(f_says(&out[0], FSK_SHORTFALL, F_CAR, 0u, 1001));
  nexus_data_arena_release(&arena);
}

#define F_DEBT_LOW  60u
#define F_DEBT_HIGH 61u
#define F_DEBT_LATE 62u

static FaustusDebtTerms f_terms(uint8 debt, uint32 rate_millionths) {
  FaustusDebtTerms terms;

  nexus_memory_object_clear(terms);
  terms.debt            = f_id(debt);
  terms.rhythm.start    = F_DECEMBER;
  terms.rhythm.every    = 1u;
  terms.rhythm.unit     = FRU_MONTHS;
  terms.from            = F_DECEMBER;
  terms.payment         = 1000;
  terms.rate_millionths = rate_millionths;

  return terms;
}

static void f_test_debts(void) {
  FaustusSuggestion     out[F_CAPACITY_USED];
  FaustusSuggestionDebt debts[3];
  FaustusDebtTerms      terms[3];
  NexusDataArena        arena;
  FBudget               budget;
  uint32                count = 0u;
  uint32                index;

  nexus_data_arena_initialize(&arena);
  f_budget(&arena, &budget);
  nexus_memory_object_clear(debts);
  terms[0] = f_terms(F_DEBT_LOW, 20000u);
  terms[1] = f_terms(F_DEBT_HIGH, 120000u);
  terms[2] = f_terms(F_DEBT_LATE, 0u);

  for (index = 0u; index < 3u; index++) {
    debts[index].owed.terms      = &terms[index];
    debts[index].owed.term_count = 1u;
    debts[index].owed.debt       = terms[index].debt;
    debts[index].owed.owed       = 100000;
    debts[index].extra_account   = f_id(F_SPARE);
  }

  debts[2].owed.overdue = 2000;

  /* Nothing waits for extra repayment. */
  F_CHECK(faustus_suggestion_debts(debts, 3u, budget.balances, f_currency(), F_TODAY, out, F_CAPACITY_USED, &count) == FF_NONE);
  F_CHECK(count == 0u);

  /* The overdue payment, then the highest rate, with what paying it now saves. */
  f_holds(&budget, 1u, F_SPARE, 50000);
  F_CHECK(faustus_suggestion_debts(debts, 3u, budget.balances, f_currency(), F_TODAY, out, F_CAPACITY_USED, &count) == FF_NONE);
  F_CHECK(count == 2u);
  F_CHECK(f_says(&out[0], FSK_DEBT_ORDER, F_DEBT_LATE, F_SPARE, 2000));
  F_CHECK(f_says(&out[1], FSK_DEBT_ORDER, F_DEBT_HIGH, F_SPARE, 48000));
  F_CHECK(out[0].gain == 0 && out[1].gain > 0);

  /* The owner's own order goes before the rate. */
  debts[0].rank = 1u;
  F_CHECK(faustus_suggestion_debts(debts, 3u, budget.balances, f_currency(), F_TODAY, out, F_CAPACITY_USED, &count) == FF_NONE);
  F_CHECK(count == 2u && f_says(&out[1], FSK_DEBT_ORDER, F_DEBT_LOW, F_SPARE, 48000));
  nexus_data_arena_release(&arena);
}

static void f_bought(FaustusHistory *history, uint8 id, FaustusDay day, uint8 party, FaustusAmount amount) {
  FaustusLine        lines[2];
  FaustusTransaction entry;

  lines[0] = faustus_ledger_line_money(f_id(F_BANK), f_id(F_FUN), f_currency(), -amount, day);
  lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), f_id(F_CATEGORY), f_currency(), amount);
  faustus_ledger_transaction_init(&entry, f_id(id), day, lines, 2u);
  entry.party = f_id(party);
  F_CHECK(faustus_history_add(history, &entry) == FF_NONE);
}

static boolean f_spotted(const FaustusHistory *history, const FaustusSchedule *kept, uint32 kept_count, FaustusSchedule *out_schedule) {
  uint32     cursor    = 0u;
  FaustusDay last_paid = 0;

  return faustus_suggestion_schedule(history, kept, kept_count, &cursor, out_schedule, &last_paid);
}

/* A purchase paid from two virtual accounts, the first line on `account`, the second on `other`. */
static void f_split(FaustusHistory *history, uint8 id, FaustusDay day, uint8 account, uint8 other, FaustusAmount first, FaustusAmount second,
                    uint32 flags) {
  FaustusLine        lines[3];
  FaustusTransaction entry;

  lines[0] = faustus_ledger_line_money(f_id(account), f_id(F_FUN), f_currency(), -first, day);
  lines[1] = faustus_ledger_line_money(f_id(other), f_id(F_GROCERIES), f_currency(), -second, day);
  lines[2] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), f_id(F_CATEGORY), f_currency(), first + second);
  faustus_ledger_transaction_init(&entry, f_id(id), day, lines, 3u);
  entry.party = f_id(F_PARTY);
  entry.flags = flags;
  F_CHECK(faustus_history_add(history, &entry) == FF_NONE);
}

/* A purchase split over virtual accounts is one payment, and an unexpected one counts for each with its share. */
static void f_test_split(void) {
  FaustusSchedule    schedule;
  FaustusLine        line[2];
  FaustusTransaction refund;
  NexusDataArena     arena;
  FaustusHistory    *history;

  nexus_data_arena_initialize(&arena);
  history = f_history(&arena);
  f_split(history, 1u, F_OCTOBER + 2, F_BANK, F_BANK, 2000, 1000, 0u);
  f_split(history, 2u, F_NOVEMBER + 2, F_BANK, F_BANK, 2000, 1000, 0u);
  f_split(history, 3u, F_DECEMBER + 2, F_BANK, F_BANK, 2000, 1000, 0u);
  F_CHECK(f_spotted(history, NULL, 0u, &schedule));
  F_CHECK(schedule.amount == 3000 && nexus_uint128_compare(schedule.virtual_account, f_id(F_FUN)));
  nexus_data_arena_release(&arena);

  /* Out of two money accounts it is no schedule's payment. */
  nexus_data_arena_initialize(&arena);
  history = f_history(&arena);
  f_split(history, 1u, F_OCTOBER + 2, F_BANK, F_SPARE, 2000, 1000, 0u);
  f_split(history, 2u, F_NOVEMBER + 2, F_BANK, F_SPARE, 2000, 1000, 0u);
  f_split(history, 3u, F_DECEMBER + 2, F_BANK, F_SPARE, 2000, 1000, 0u);
  F_CHECK(!f_spotted(history, NULL, 0u, &schedule));
  nexus_data_arena_release(&arena);

  nexus_data_arena_initialize(&arena);
  history = f_history(&arena);
  f_split(history, 1u, F_DECEMBER + 2, F_BANK, F_BANK, 20000, 80000, FAUSTUS_TRANSACTION_UNEXPECTED);
  F_CHECK(faustus_history_unexpected_spent(history, f_id(F_FUN), F_DECEMBER) == 20000);
  F_CHECK(faustus_history_unexpected_spent(history, f_id(F_GROCERIES), F_DECEMBER) == 80000);
  F_CHECK(faustus_history_worst_unexpected(history) == 100000);

  /* A tenth of it refunded takes a tenth off each share. */
  line[0] = faustus_ledger_line_money(f_id(F_BANK), f_id(F_FUN), f_currency(), 10000, F_DECEMBER + 3);
  line[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), f_id(F_CATEGORY), f_currency(), -10000);
  faustus_ledger_transaction_init(&refund, f_id(2u), F_DECEMBER + 3, line, 2u);
  refund.refunds = f_id(1u);
  F_CHECK(faustus_history_add(history, &refund) == FF_NONE);
  F_CHECK(faustus_history_unexpected_spent(history, f_id(F_FUN), F_DECEMBER) == 18000);
  F_CHECK(faustus_history_unexpected_spent(history, f_id(F_GROCERIES), F_DECEMBER) == 72000);
  F_CHECK(faustus_history_worst_unexpected(history) == 90000);
  nexus_data_arena_release(&arena);
}

static void f_test_spotted(void) {
  FaustusSchedule schedule;
  FaustusSchedule kept;
  NexusDataArena  arena;
  FaustusHistory *history;

  nexus_data_arena_initialize(&arena);
  history = f_history(&arena);
  f_bought(history, 1u, F_OCTOBER + 2, F_PARTY, 1000);
  f_bought(history, 2u, F_NOVEMBER + 2, F_PARTY, 1100);
  F_CHECK(!f_spotted(history, NULL, 0u, &schedule));

  /* Three of a similar amount, a month apart: the middle amount, from the next month. */
  f_bought(history, 3u, F_DECEMBER + 2, F_PARTY, 1050);
  F_CHECK(f_spotted(history, NULL, 0u, &schedule));
  F_CHECK(nexus_uint128_compare(schedule.party, f_id(F_PARTY)) && nexus_uint128_compare(schedule.account, f_id(F_BANK)));
  F_CHECK(nexus_uint128_compare(schedule.virtual_account, f_id(F_FUN)) && nexus_uint128_compare(schedule.category, f_id(F_CATEGORY)));
  F_CHECK(schedule.amount == 1050 && schedule.estimated && !schedule.income);
  F_CHECK(schedule.rhythm.unit == FRU_MONTHS && schedule.rhythm.every == 1u && schedule.rhythm.start == F_DECEMBER + 33);

  /* A schedule that covers it already. */
  kept = schedule;
  F_CHECK(!f_spotted(history, &kept, 1u, &schedule));
  nexus_data_arena_release(&arena);

  /* No regular interval, and amounts that are not alike, make none. */
  nexus_data_arena_initialize(&arena);
  history = f_history(&arena);
  f_bought(history, 1u, F_OCTOBER, F_PARTY, 1000);
  f_bought(history, 2u, F_DECEMBER, F_PARTY, 1000);
  f_bought(history, 3u, F_DECEMBER + 9, F_PARTY, 1000);
  f_bought(history, 4u, F_OCTOBER + 2, 39u, 1000);
  f_bought(history, 5u, F_NOVEMBER + 2, 39u, 3000);
  f_bought(history, 6u, F_DECEMBER + 2, 39u, 1000);
  F_CHECK(!f_spotted(history, NULL, 0u, &schedule));
  nexus_data_arena_release(&arena);

  /* Every week, and stopped long ago: nothing. */
  nexus_data_arena_initialize(&arena);
  history = f_history(&arena);
  f_bought(history, 1u, F_SEPTEMBER, F_PARTY, 500);
  f_bought(history, 2u, F_SEPTEMBER + 7, F_PARTY, 500);
  f_bought(history, 3u, F_SEPTEMBER + 14, F_PARTY, 500);
  F_CHECK(!f_spotted(history, NULL, 0u, &schedule));
  f_bought(history, 4u, F_DECEMBER + 3, F_PARTY, 500);
  f_bought(history, 5u, F_DECEMBER + 10, F_PARTY, 500);
  f_bought(history, 6u, F_DECEMBER + 17, F_PARTY, 500);
  F_CHECK(f_spotted(history, NULL, 0u, &schedule));
  F_CHECK(schedule.rhythm.unit == FRU_WEEKS && schedule.rhythm.every == 1u && !schedule.estimated);
  F_CHECK(schedule.rhythm.start == F_DECEMBER + 24);
  nexus_data_arena_release(&arena);
}

static FaustusExpected f_settled(FaustusDay due, FaustusAmount expected, FaustusAmount paid) {
  FaustusExpected entry;

  nexus_memory_object_clear(entry);
  entry.due     = due;
  entry.day     = due;
  entry.amount  = expected;
  entry.settled = paid;
  entry.closed  = TRUE;

  return entry;
}

static void f_test_estimate(void) {
  FaustusSchedule schedule;
  FaustusExpected settled[4];
  FaustusAmount   amount = 0;

  nexus_memory_object_clear(schedule);
  schedule.amount    = 5000;
  schedule.estimated = TRUE;
  settled[0]         = f_settled(F_DECEMBER, 5000, 5600);
  settled[1]         = f_settled(F_OCTOBER, 5000, 5400);
  settled[2]         = f_settled(F_SEPTEMBER, 5000, 4000);
  settled[3]         = f_settled(F_NOVEMBER, 5000, 5500);

  /* The last three, by day, are above it: their middle one. */
  F_CHECK(faustus_suggestion_estimate(&schedule, settled, 4u, &amount) && amount == 5500);
  F_CHECK(!faustus_suggestion_estimate(&schedule, settled, 2u, &amount));

  /* One on the other side, a drift of less than 2 percent, and an exact amount: nothing. */
  settled[0].settled = 4900;
  F_CHECK(!faustus_suggestion_estimate(&schedule, settled, 4u, &amount));
  settled[0].settled = 5050;
  settled[3].settled = 5040;
  settled[1].settled = 5030;
  F_CHECK(!faustus_suggestion_estimate(&schedule, settled, 4u, &amount));
  settled[0].settled = 5600;
  settled[3].settled = 5500;
  settled[1].settled = 5400;
  schedule.estimated = FALSE;
  F_CHECK(!faustus_suggestion_estimate(&schedule, settled, 4u, &amount));
}

static void f_test_buckets(void) {
  FaustusBucket     changed[FAUSTUS_SUGGESTION_BUCKETS];
  FaustusLayer      layers[2];
  FaustusSuggestion suggestion;
  NexusDataArena    arena;
  FBudget           budget;

  nexus_data_arena_initialize(&arena);
  f_budget(&arena, &budget);
  layers[0].id             = f_id(70u);
  layers[0].rank           = 2u;
  layers[1].id             = f_id(71u);
  layers[1].rank           = 1u;
  budget.rules.layers      = layers;
  budget.rules.layer_count = 2u;
  budget.buckets[0].amount = 3000;
  budget.buckets[2].amount = 10000;
  nexus_memory_object_clear(suggestion);
  suggestion.subject = f_id(F_GROCERIES);
  suggestion.other   = f_id(F_FUN);
  suggestion.amount  = 5000;

  /* The fixed bucket of the one is raised, the other's lowered, not below zero. */
  F_CHECK(faustus_suggestion_buckets(&budget.rules, &suggestion, changed) == 2u);
  F_CHECK(nexus_uint128_compare(changed[0].id, budget.buckets[2].id) && changed[0].amount == 15000);
  F_CHECK(nexus_uint128_compare(changed[1].id, budget.buckets[0].id) && changed[1].amount == 0);

  /* Without one, a new fixed bucket in the last layer. */
  suggestion.subject = f_id(F_CAR);
  suggestion.other   = nexus_identity_uuid_nil();
  F_CHECK(faustus_suggestion_buckets(&budget.rules, &suggestion, changed) == 1u);
  F_CHECK(nexus_identity_uuid_is_nil(changed[0].id) && changed[0].kind == FBK_FIXED && changed[0].amount == 5000);
  F_CHECK(nexus_uint128_compare(changed[0].layer, layers[0].id) && nexus_uint128_compare(changed[0].virtual_account, f_id(F_CAR)));

  /* A later layer without a bucket is not the last one: it would take what is free with it. */
  layers[1].rank          = 3u;
  budget.buckets[0].layer = layers[0].id;
  F_CHECK(faustus_suggestion_buckets(&budget.rules, &suggestion, changed) == 1u);
  F_CHECK(nexus_uint128_compare(changed[0].layer, layers[0].id));

  budget.rules.layer_count = 0u;
  F_CHECK(faustus_suggestion_buckets(&budget.rules, &suggestion, changed) == 0u);
  nexus_data_arena_release(&arena);
}

int main(void) {
  f_test_overspent();
  f_test_overspent_unassigned();
  f_test_idle();
  f_test_repeated();
  f_test_repeated_left_out();
  f_test_shortfalls();
  f_test_debts();
  f_test_spotted();
  f_test_split();
  f_test_estimate();
  f_test_buckets();

  return 0;
}
