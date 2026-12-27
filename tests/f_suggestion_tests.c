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
#define F_VIRTUALS  7u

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

  for (index = 0u; index < F_VIRTUALS; index++) {
    budget->virtuals[index].id = f_id((uint8)(F_HOLIDAY + index));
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

int main(void) {
  f_test_overspent();
  f_test_idle();
  f_test_repeated();

  return 0;
}
