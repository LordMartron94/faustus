/* Holdings, their values, and net worth. */
#include <nexus.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

#define F_TODAY ((FaustusDay)20000)
#define F_UNIT  100000000 /* one of a holding's units */

/* A counted current account, a share and a car, and one virtual account beside Unassigned. */
typedef struct FBooks {
  NexusDataArena        arena;
  FaustusAccount        accounts[3];
  FaustusVirtualAccount virtual_accounts[2];
  FaustusChart          chart;

  FaustusCurrency euro;
  FaustusCurrency dollar;

  NexusUUID current;
  NexusUUID share;
  NexusUUID car;
  NexusUUID investing;
} FBooks;

static NexusUUID f_id(uint8 number) {
  byte bytes[16] = {0};

  bytes[15] = number;

  return nexus_identity_uuid_bytes_read(bytes);
}

static void f_books_make(FBooks *books) {
  nexus_memory_object_clear(*books);
  nexus_data_arena_initialize(&books->arena);
  F_CHECK(faustus_money_currency_parse("EUR", &books->euro));
  F_CHECK(faustus_money_currency_parse("USD", &books->dollar));

  books->current   = f_id(1);
  books->share     = f_id(2);
  books->car       = f_id(3);
  books->investing = f_id(4);

  books->accounts[0].id      = books->current;
  books->accounts[0].counted = TRUE;
  books->accounts[1].id      = books->share;
  books->accounts[1].kind    = FAK_HOLDING;
  books->accounts[2].id      = books->car;
  books->accounts[2].kind    = FAK_HOLDING;

  books->virtual_accounts[0].id = faustus_ledger_unassigned_id();
  books->virtual_accounts[1].id = books->investing;

  books->chart.accounts              = books->accounts;
  books->chart.account_count         = 3u;
  books->chart.virtual_accounts      = books->virtual_accounts;
  books->chart.virtual_account_count = 2u;
}

static FaustusLine f_holding_line(const FBooks *books, NexusUUID holding, FaustusAmount amount, int64 quantity) {
  FaustusLine line = faustus_ledger_line_other(FAK_HOLDING, holding, nexus_identity_uuid_nil(), books->euro, amount);

  line.quantity = quantity;

  return line;
}

/* Checks a transaction of the lines and counts it. */
static void f_books_write(FBooks *books, FaustusBalances *balances, FaustusDay day, const FaustusLine *lines, uint32 count) {
  FaustusTransaction made;

  faustus_ledger_transaction_init(&made, f_id(100), day, lines, count);
  F_CHECK(faustus_ledger_change_check(&books->chart, NULL, &made, F_TODAY, NULL) == FF_NONE);
  F_CHECK(faustus_balances_add(balances, &made) == FF_NONE);
}

/*
Into the books, seen on a day: EUR 1000 opening 100 days ago; 4 shares bought
for EUR 200 50 days ago and split in two 40 days ago; a car owned as of 30
days ago, its cost unknown; 2 shares sold for EUR 150 10 days ago.
*/
static FaustusBalances *f_books_history(FBooks *books, FaustusDay as_of) {
  FaustusBalances *balances = faustus_balances_create(&books->arena, as_of);
  FaustusLine      lines[2];

  lines[0] = faustus_ledger_line_money(books->current, books->virtual_accounts[0].id, books->euro, 100000, F_TODAY - 100);
  lines[1] = faustus_ledger_line_other(FAK_OPENING, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), books->euro, -100000);
  f_books_write(books, balances, F_TODAY - 100, lines, 2u);

  lines[0] = faustus_ledger_line_money(books->current, books->investing, books->euro, -20000, F_TODAY - 50);
  lines[1] = f_holding_line(books, books->share, 20000, 4 * (int64)F_UNIT);
  f_books_write(books, balances, F_TODAY - 50, lines, 2u);

  lines[0] = f_holding_line(books, books->share, 0, 4 * (int64)F_UNIT);
  f_books_write(books, balances, F_TODAY - 40, lines, 1u);

  lines[0] = f_holding_line(books, books->car, 0, F_UNIT);
  f_books_write(books, balances, F_TODAY - 30, lines, 1u);

  lines[0] = faustus_ledger_line_money(books->current, books->investing, books->euro, 15000, F_TODAY - 10);
  lines[1] = f_holding_line(books, books->share, -15000, -2 * (int64)F_UNIT);
  f_books_write(books, balances, F_TODAY - 10, lines, 2u);

  return balances;
}

/* A valuation of so many cents a unit. */
static FaustusValuation f_valuation(const FBooks *books, NexusUUID holding, FaustusAmount cents, FaustusDay day) {
  FaustusValuation valuation;

  valuation.account  = holding;
  valuation.price    = cents * (int64)(F_UNIT / 100u);
  valuation.currency = books->euro;
  valuation.day      = day;

  return valuation;
}

static void f_line_rules_check(void) {
  FBooks             books;
  FaustusLine        lines[2];
  FaustusTransaction made;

  f_books_make(&books);

  /* Only a quantity correction stands alone. */
  lines[0] = f_holding_line(&books, books.share, 500, F_UNIT);
  faustus_ledger_transaction_init(&made, f_id(100), F_TODAY, lines, 1u);
  F_CHECK(faustus_ledger_transaction_check(&books.chart, &made, NULL) == FF_LINES_TOO_FEW);

  lines[0] = f_holding_line(&books, books.share, 0, -F_UNIT);
  F_CHECK(faustus_ledger_transaction_check(&books.chart, &made, NULL) == FF_NONE);

  faustus_ledger_transaction_init(&made, f_id(100), F_TODAY, lines, 0u);
  F_CHECK(faustus_ledger_transaction_check(&books.chart, &made, NULL) == FF_LINES_TOO_FEW);
}

static void f_holding_check(void) {
  FBooks              books;
  FaustusBalances    *balances;
  FaustusValuation    valuations[3];
  FaustusHoldingValue held;

  f_books_make(&books);
  balances = f_books_history(&books, F_TODAY);

  valuations[0] = f_valuation(&books, books.share, 4000, F_TODAY - 20);
  valuations[1] = f_valuation(&books, books.share, 3000, F_TODAY - 35);
  valuations[2] = f_valuation(&books, books.share, 9000, F_TODAY + 1);

  /* 8 after the split less 2 sold, at the latest of the valuations on or before the day. */
  F_CHECK(faustus_wealth_holding_value(balances, books.share, books.euro, F_TODAY, valuations, 3u, &held) == FF_NONE);
  F_CHECK(held.quantity == 6 * (int64)F_UNIT && held.paid == 5000);
  F_CHECK(held.value == 24000 && held.valued_on == F_TODAY - 20);

  /* Never valued: what was paid. */
  F_CHECK(faustus_wealth_holding_value(balances, books.share, books.euro, F_TODAY, NULL, 0u, &held) == FF_NONE);
  F_CHECK(held.value == 5000 && held.valued_on == FAUSTUS_DAY_NONE);

  F_CHECK(faustus_wealth_held_check(balances) == FF_NONE);

  /* A unit worth less than a cent: 6 of them at 0.00412345 are 0.0247, so 2 cents. */
  valuations[0].price = 412345;
  F_CHECK(faustus_wealth_holding_value(balances, books.share, books.euro, F_TODAY, valuations, 1u, &held) == FF_NONE);
  F_CHECK(held.value == 2);
}

static void f_past_check(void) {
  FBooks           books;
  FaustusBalances *balances;
  FaustusValuation valuations[2];
  FaustusWorth     worth;

  f_books_make(&books);

  valuations[0] = f_valuation(&books, books.share, 4000, F_TODAY - 45);
  valuations[1] = f_valuation(&books, books.car, 500000, F_TODAY - 25);

  /* The day after the shares were bought: the money left is not an expense, the shares are worth it at their valuation. */
  balances = f_books_history(&books, F_TODAY - 45);
  F_CHECK(faustus_wealth_worth(balances, F_TODAY - 45, valuations, 2u, NULL, 0u, books.euro, &worth) == FF_NONE);
  F_CHECK(worth.money == 80000 && worth.assets == 16000 && worth.total == 96000);
  F_CHECK(worth.oldest_valuation == F_TODAY - 45);

  balances = f_books_history(&books, F_TODAY);
  F_CHECK(faustus_wealth_worth(balances, F_TODAY, valuations, 2u, NULL, 0u, books.euro, &worth) == FF_NONE);
  F_CHECK(worth.money == 95000 && worth.assets == 24000 + 500000);
  F_CHECK(worth.debts == 0 && worth.claims == 0 && worth.total == 619000);
  F_CHECK(worth.oldest_valuation == F_TODAY - 45);
}

static void f_rate_check(void) {
  FBooks           books;
  FaustusBalances *balances;
  FaustusRate      rates[2];
  FaustusWorth     worth;

  f_books_make(&books);
  balances = f_books_history(&books, F_TODAY);

  F_CHECK(faustus_wealth_worth(balances, F_TODAY, NULL, 0u, NULL, 0u, books.dollar, &worth) == FF_CURRENCY_UNKNOWN);

  rates[0].from  = books.euro;
  rates[0].to    = books.dollar;
  rates[0].value = 100000000;
  rates[1]       = rates[0];
  rates[1].value = 200000000;

  F_CHECK(faustus_wealth_worth(balances, F_TODAY, NULL, 0u, rates, 2u, books.dollar, &worth) == FF_NONE);
  F_CHECK(worth.money == 190000 && worth.assets == 10000);
}

static void f_short_check(void) {
  FBooks           books;
  FaustusBalances *balances;
  FaustusLine      lines[1];

  f_books_make(&books);
  balances = faustus_balances_create(&books.arena, F_TODAY);

  lines[0] = f_holding_line(&books, books.share, 0, -F_UNIT);
  f_books_write(&books, balances, F_TODAY, lines, 1u);
  F_CHECK(faustus_wealth_held_check(balances) == FF_HOLDING_SHORT);
}

static void f_emergency_check(void) {
  F_CHECK(faustus_wealth_emergency(12345, 70u) == 8641);
  F_CHECK(faustus_wealth_emergency(12345, 0u) == 0);
  F_CHECK(faustus_wealth_emergency(12345, FAUSTUS_SHARE_WHOLE) == 12345);
}

int main(void) {
  f_line_rules_check();
  f_holding_check();
  f_past_check();
  f_rate_check();
  f_short_check();
  f_emergency_check();

  return 0;
}
