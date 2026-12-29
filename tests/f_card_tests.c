/* Cards and pay-later: when a card is collected or filled, and from which virtual accounts. */
#include <nexus.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

#define F_LINE_CAPACITY 16u

static FaustusDay f_day(const char *text) {
  NexusDateTime date;

  F_CHECK(nexus_time_date_parse(text, &date));

  return nexus_time_date_to_days(date);
}

static NexusUUID f_id(uint32 number) {
  return nexus_uint128_make((uint64)number, (uint64)0x4000u);
}

static FaustusCurrency f_euro(void) {
  FaustusCurrency euro;

  F_CHECK(faustus_money_currency_parse("EUR", &euro));

  return euro;
}

/* The current account 1 and the card 2, both counted; the virtual accounts are groceries 3 and fun 4. */
static FaustusCardRule f_rule(FaustusAmount level) {
  FaustusCardRule rule;

  rule.card             = f_id(2u);
  rule.paying_account   = f_id(1u);
  rule.collection.start = f_day("2027-01-25");
  rule.collection.every = 1u;
  rule.collection.unit  = FRU_MONTHS;
  rule.level            = level;
  rule.currency         = f_euro();

  rule.closing = FAUSTUS_DAY_NONE;

  return rule;
}

/* Balances of the test: an opening balance and two purchases on the card. */
static FaustusBalances *f_balances(NexusDataArena *arena) {
  return faustus_balances_create(arena, f_day("2027-02-01"));
}

static void f_add(FaustusBalances *balances, const FaustusLine *lines, uint32 count) {
  FaustusTransaction transaction;

  faustus_ledger_transaction_init(&transaction, f_id(9u), f_day("2027-01-10"), lines, count);
  F_CHECK(faustus_balances_add(balances, &transaction) == FF_NONE);
}

static void f_purchase(FaustusBalances *balances, uint32 account, uint32 virtual_account, FaustusAmount amount) {
  FaustusLine lines[2];

  lines[0] = faustus_ledger_line_money(f_id(account), f_id(virtual_account), f_euro(), -amount, f_day("2027-01-10"));
  lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), f_euro(), amount);
  f_add(balances, lines, 2u);
}

static void f_day_test(void) {
  FaustusCardRule rule = f_rule(0);
  FaustusDay      day  = 0;

  F_CHECK(faustus_card_day(&rule, f_day("2026-06-01"), &day) == FF_NONE && day == f_day("2027-01-25"));
  F_CHECK(faustus_card_day(&rule, f_day("2027-01-25"), &day) == FF_NONE && day == f_day("2027-02-25"));
  F_CHECK(faustus_card_day(&rule, f_day("2027-02-24"), &day) == FF_NONE && day == f_day("2027-02-25"));

  rule.collection.every = 0u;
  F_CHECK(faustus_card_day(&rule, f_day("2027-02-24"), &day) == FF_RHYTHM_INVALID);
}

/* Collected afterwards: the whole debt, from what was spent from, no virtual account changing in total. */
static void f_afterwards_test(void) {
  NexusDataArena     arena;
  FaustusBalances   *balances;
  FaustusCardRule    rule = f_rule(0);
  FaustusLine        lines[F_LINE_CAPACITY];
  FaustusTransaction collection;
  FaustusAmount      groceries;
  uint32             count = 0u;

  nexus_data_arena_initialize(&arena);
  balances = f_balances(&arena);

  f_purchase(balances, 2u, 3u, 3000);
  f_purchase(balances, 2u, 4u, 1000);
  groceries = faustus_balances_virtual(balances, f_id(3u), f_euro());

  F_CHECK(faustus_card_owed(&rule, balances, 0) == 4000);
  F_CHECK(faustus_card_lines(&rule, balances, 4000, f_day("2027-01-25"), lines, F_LINE_CAPACITY, &count) == FF_NONE);
  F_CHECK(count == 4u);

  faustus_ledger_transaction_init(&collection, f_id(10u), f_day("2027-01-25"), lines, count);
  F_CHECK(faustus_balances_add(balances, &collection) == FF_NONE);

  F_CHECK(faustus_balances_account(balances, f_id(2u), f_euro()) == 0);
  F_CHECK(faustus_balances_account(balances, f_id(1u), f_euro()) == -4000);
  F_CHECK(faustus_balances_share(balances, f_id(1u), f_id(3u), f_euro()) == -3000);
  F_CHECK(faustus_balances_share(balances, f_id(2u), f_id(4u), f_euro()) == 0);
  F_CHECK(faustus_balances_virtual(balances, f_id(3u), f_euro()) == groceries);
  F_CHECK(faustus_card_owed(&rule, balances, 0) == 0);

  nexus_data_arena_release(&arena);
}

/* A smaller amount is split over what was spent from, in proportion. */
static void f_part_test(void) {
  NexusDataArena   arena;
  FaustusBalances *balances;
  FaustusCardRule  rule = f_rule(0);
  FaustusLine      lines[F_LINE_CAPACITY];
  uint32           count = 0u;

  nexus_data_arena_initialize(&arena);
  balances = f_balances(&arena);

  f_purchase(balances, 2u, 3u, 3000);
  f_purchase(balances, 2u, 4u, 1000);

  F_CHECK(faustus_card_lines(&rule, balances, 1000, f_day("2027-01-25"), lines, 3u, &count) == FF_CAPACITY && count == 4u);
  F_CHECK(faustus_card_lines(&rule, balances, 1000, f_day("2027-01-25"), lines, F_LINE_CAPACITY, &count) == FF_NONE && count == 4u);
  F_CHECK(lines[0].amount + lines[2].amount == -1000 && (lines[0].amount == -750 || lines[0].amount == -250));

  nexus_data_arena_release(&arena);
}

/* Filled in advance to 100: the first time from Unassigned, after spending from what was spent from. */
static void f_advance_test(void) {
  NexusDataArena     arena;
  FaustusBalances   *balances;
  FaustusCardRule    rule = f_rule(10000);
  FaustusLine        lines[F_LINE_CAPACITY];
  FaustusTransaction filled;
  uint32             count = 0u;

  nexus_data_arena_initialize(&arena);
  balances = f_balances(&arena);

  F_CHECK(faustus_card_owed(&rule, balances, 0) == 10000);
  F_CHECK(faustus_card_lines(&rule, balances, 10000, f_day("2027-01-25"), lines, F_LINE_CAPACITY, &count) == FF_NONE && count == 2u);
  F_CHECK(nexus_uint128_compare(lines[1].virtual_account, faustus_ledger_unassigned_id()) && lines[1].amount == 10000);

  faustus_ledger_transaction_init(&filled, f_id(10u), f_day("2027-01-25"), lines, count);
  F_CHECK(faustus_balances_add(balances, &filled) == FF_NONE);
  F_CHECK(faustus_card_owed(&rule, balances, 0) == 0);

  f_purchase(balances, 2u, 3u, 2500);
  F_CHECK(faustus_card_owed(&rule, balances, 0) == 2500);
  F_CHECK(faustus_card_lines(&rule, balances, 2500, f_day("2027-01-25"), lines, F_LINE_CAPACITY, &count) == FF_NONE && count == 2u);
  F_CHECK(nexus_uint128_compare(lines[1].virtual_account, f_id(3u)) && lines[1].amount == 2500);

  /* More than was spent: the rest is Unassigned's. */
  F_CHECK(faustus_card_lines(&rule, balances, 3000, f_day("2027-01-25"), lines, F_LINE_CAPACITY, &count) == FF_NONE && count == 4u);
  F_CHECK(lines[1].amount + lines[3].amount == 3000);

  nexus_data_arena_release(&arena);
}

static void f_check_test(void) {
  FaustusAccount  accounts[2] = {{{0}}};
  FaustusChart    chart       = {0};
  FaustusCardRule rule        = f_rule(0);

  accounts[0].id      = f_id(1u);
  accounts[0].kind    = FAK_MONEY;
  accounts[0].counted = TRUE;
  accounts[1]         = accounts[0];
  accounts[1].id      = f_id(2u);
  chart.accounts      = accounts;
  chart.account_count = 2u;

  F_CHECK(faustus_card_check(&rule, &chart) == FF_NONE);

  accounts[0].counted = FALSE;
  F_CHECK(faustus_card_check(&rule, &chart) == FF_NOT_COUNTED);
  accounts[0].counted = TRUE;

  rule.level = -1;
  F_CHECK(faustus_card_check(&rule, &chart) == FF_RULE_AMOUNT);
  rule.level = 0;

  rule.paying_account = rule.card;
  F_CHECK(faustus_card_check(&rule, &chart) == FF_SAME_PLACE);
  rule.paying_account = f_id(7u);
  F_CHECK(faustus_card_check(&rule, &chart) == FF_ACCOUNT_UNKNOWN);
}

/* A limit holds from its day; it says how far past it the card is. */
static void f_limit_test(void) {
  FaustusSingle limits[2];

  limits[0].day    = f_day("2027-03-01");
  limits[0].amount = 200000;
  limits[1].day    = f_day("2027-01-01");
  limits[1].amount = 100000;

  F_CHECK(faustus_card_over(limits, 2u, f_day("2026-12-31"), -500000) == 0);
  F_CHECK(faustus_card_over(limits, 2u, f_day("2027-02-01"), -150000) == 50000);
  F_CHECK(faustus_card_over(limits, 2u, f_day("2027-03-01"), -150000) == 0);
  F_CHECK(faustus_card_over(limits, 2u, f_day("2027-02-01"), 150000) == 0);
  F_CHECK(faustus_card_over(NULL, 0u, f_day("2027-02-01"), -1) == 0);
}

/* A card whose statement closes on the 10th and is collected on the 25th. */
static void f_statement_test(void) {
  FaustusCardRule  rule = f_rule(0);
  NexusDataArena   arena;
  FaustusBalances *balances;
  FaustusDay       closing = 0;

  F_CHECK(faustus_card_closing(&rule, f_day("2027-01-25"), &closing) == FF_NONE && closing == FAUSTUS_DAY_NONE);

  /* One closing says them all, before and after it. */
  rule.closing = f_day("2027-03-10");
  F_CHECK(faustus_card_closing(&rule, f_day("2027-01-25"), &closing) == FF_NONE && closing == f_day("2027-01-10"));
  F_CHECK(faustus_card_closing(&rule, f_day("2027-04-25"), &closing) == FF_NONE && closing == f_day("2027-04-10"));

  /* A closing on the collection's own day is the next statement's. */
  rule.closing = f_day("2027-01-25");
  F_CHECK(faustus_card_closing(&rule, f_day("2027-02-25"), &closing) == FF_NONE && closing == f_day("2027-01-25"));

  nexus_data_arena_initialize(&arena);
  balances = f_balances(&arena);
  f_purchase(balances, 2u, 3u, 3000);
  F_CHECK(faustus_card_owed(&rule, balances, 0) == 3000);
  /* What an earlier statement's collection moved after the closing is no longer owed. */
  F_CHECK(faustus_card_owed(&rule, balances, 1000) == 2000);
  F_CHECK(faustus_card_owed(&rule, balances, 4000) == 0);
  nexus_data_arena_release(&arena);

  /* Collected at each month's end, a statement that closes on the 15th still closes on the 15th. */
  rule                  = f_rule(0);
  rule.collection.start = f_day("2027-01-31");
  rule.collection.unit  = FRU_MONTH_END;
  rule.closing          = f_day("2027-01-15");
  F_CHECK(faustus_card_closing(&rule, f_day("2027-04-30"), &closing) == FF_NONE && closing == f_day("2027-04-15"));
  rule.closing = f_day("2027-02-28");
  F_CHECK(faustus_card_closing(&rule, f_day("2027-04-30"), &closing) == FF_NONE && closing == f_day("2027-03-31"));

  /* Filled in advance, there is no statement. */
  rule.level = 5000;
  F_CHECK(faustus_card_closing(&rule, f_day("2027-02-25"), &closing) == FF_NONE && closing == FAUSTUS_DAY_NONE);
}

/* Only orders put money on Due later: a collection never moves it. */
static void f_due_later_test(void) {
  NexusDataArena   arena;
  FaustusBalances *balances;
  FaustusCardRule  rule = f_rule(0);
  FaustusLine      lines[F_LINE_CAPACITY];
  FaustusLine      ordered[2];
  uint32           count = 0u;
  uint32           index;

  nexus_data_arena_initialize(&arena);
  balances = f_balances(&arena);

  f_purchase(balances, 2u, 3u, 3000);
  ordered[0] = faustus_ledger_line_money(f_id(2u), faustus_ledger_due_later_id(), f_euro(), -1000, f_day("2027-01-10"));
  ordered[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), f_euro(), 1000);
  f_add(balances, ordered, 2u);

  F_CHECK(faustus_card_lines(&rule, balances, 4000, f_day("2027-01-25"), lines, F_LINE_CAPACITY, &count) == FF_NONE && count == 4u);

  for (index = 0u; index < count; index++) {
    F_CHECK(!nexus_uint128_compare(lines[index].virtual_account, faustus_ledger_due_later_id()));
  }

  nexus_data_arena_release(&arena);
}

int main(void) {
  f_day_test();
  f_afterwards_test();
  f_part_test();
  f_advance_test();
  f_statement_test();
  f_check_test();
  f_limit_test();
  f_due_later_test();

  return 0;
}
