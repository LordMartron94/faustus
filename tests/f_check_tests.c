#include <nexus.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)
#define F_TODAY            ((FaustusDay)20000)

/*
A counted bank account, a broker that is not counted and cash, with an opening of
EUR 100 in the bank ten days ago and a purchase of EUR 23.50 debited from it two
days ago.
*/
typedef struct FBooks {
  FaustusAccount        accounts[3];
  FaustusVirtualAccount virtual_accounts[2];
  FaustusChart          chart;

  FaustusLine        opening_lines[2];
  FaustusLine        purchase_lines[2];
  FaustusTransaction opening;
  FaustusTransaction purchase;

  FaustusCurrency euro;
  NexusUUID       bank;
  NexusUUID       broker; /* not counted */
  NexusUUID       cash;
  NexusUUID       unassigned;
  NexusUUID       groceries;
} FBooks;

static NexusUUID f_id(uint8 number) {
  byte bytes[16] = {0};

  bytes[15] = number;

  return nexus_identity_uuid_bytes_read(bytes);
}

static void f_books_make(FBooks *books) {
  NexusUUID none = nexus_identity_uuid_nil();
  uint32    index;

  nexus_memory_object_clear(*books);
  F_CHECK(faustus_money_currency_parse("EUR", &books->euro));

  books->bank       = f_id(1);
  books->broker     = f_id(2);
  books->cash       = f_id(3);
  books->unassigned = faustus_ledger_unassigned_id();
  books->groceries  = f_id(6);

  books->accounts[0].id = books->bank;
  books->accounts[1].id = books->broker;
  books->accounts[2].id = books->cash;

  for (index = 0u; index < 3u; index++) {
    books->accounts[index].kind    = FAK_MONEY;
    books->accounts[index].counted = index != 1u;
  }

  books->virtual_accounts[0].id = books->unassigned;
  books->virtual_accounts[1].id = books->groceries;

  books->chart.accounts              = books->accounts;
  books->chart.account_count         = 3u;
  books->chart.virtual_accounts      = books->virtual_accounts;
  books->chart.virtual_account_count = 2u;

  books->opening_lines[0] = faustus_ledger_line_money(books->bank, books->unassigned, books->euro, 10000, F_TODAY - 10);
  books->opening_lines[1] = faustus_ledger_line_other(FAK_OPENING, none, none, books->euro, -10000);
  faustus_ledger_transaction_init(&books->opening, f_id(100), F_TODAY - 10, books->opening_lines, 2u);

  books->purchase_lines[0] = faustus_ledger_line_money(books->bank, books->groceries, books->euro, -2350, F_TODAY - 2);
  books->purchase_lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, none, none, books->euro, 2350);
  faustus_ledger_transaction_init(&books->purchase, f_id(101), F_TODAY - 3, books->purchase_lines, 2u);
}

static FaustusBalances *f_balances_make(const FBooks *books, NexusDataArena *arena, FaustusDay as_of) {
  FaustusBalances *balances = faustus_balances_create(arena, as_of);

  F_CHECK(faustus_balances_add(balances, &books->opening) == FF_NONE);
  F_CHECK(faustus_balances_add(balances, &books->purchase) == FF_NONE);

  return balances;
}

static FaustusCheck f_check(const FBooks *books, NexusUUID account, FaustusDay day) {
  FaustusCheck check;

  check.account  = account;
  check.currency = books->euro;
  check.day      = day;

  return check;
}

static void f_bank_figure_check(void) {
  FBooks          books;
  NexusDataArena  arena;
  FaustusCheck    check;
  FaustusCurrency dollar;
  FaustusAmount   difference = 1;

  f_books_make(&books);
  nexus_data_arena_initialize(&arena);
  check = f_check(&books, books.bank, F_TODAY);

  F_CHECK(faustus_ledger_balance_check(&books.chart, f_balances_make(&books, &arena, F_TODAY), &check, 7650, F_TODAY, &difference) == FF_NONE);
  F_CHECK(difference == 0);
  F_CHECK(faustus_ledger_balance_check(&books.chart, f_balances_make(&books, &arena, F_TODAY), &check, 7500, F_TODAY, &difference) == FF_NONE);
  F_CHECK(difference == -150);

  /* At the end of an earlier day the purchase had not been debited. */
  check.day = F_TODAY - 5;
  F_CHECK(faustus_ledger_balance_check(&books.chart, f_balances_make(&books, &arena, check.day), &check, 10000, F_TODAY, &difference) == FF_NONE);
  F_CHECK(difference == 0);

  check.day = F_TODAY + 1;
  F_CHECK(faustus_ledger_balance_check(&books.chart, f_balances_make(&books, &arena, check.day), &check, 7650, F_TODAY, &difference) ==
          FF_DAY_FUTURE);

  check = f_check(&books, f_id(99), F_TODAY);
  F_CHECK(faustus_ledger_balance_check(&books.chart, f_balances_make(&books, &arena, F_TODAY), &check, 0, F_TODAY, &difference) ==
          FF_ACCOUNT_UNKNOWN);

  F_CHECK(faustus_money_currency_parse("USD", &dollar));
  books.accounts[0].currencies     = &books.euro;
  books.accounts[0].currency_count = 1u;
  check                            = f_check(&books, books.bank, F_TODAY);
  check.currency                   = dollar;
  F_CHECK(faustus_ledger_balance_check(&books.chart, f_balances_make(&books, &arena, F_TODAY), &check, 0, F_TODAY, &difference) ==
          FF_CURRENCY_NOT_HELD);

  /* A difference that 64 bits do not hold, or cannot be booked with its sign turned, is none. */
  check = f_check(&books, books.bank, F_TODAY);
  F_CHECK(faustus_ledger_balance_check(&books.chart, f_balances_make(&books, &arena, F_TODAY), &check, INT64_MIN_VAL, F_TODAY, &difference) ==
          FF_OVERFLOW);
  F_CHECK(faustus_ledger_balance_check(&books.chart, f_balances_make(&books, &arena, F_TODAY), &check, INT64_MIN_VAL + 7650, F_TODAY, &difference) ==
          FF_OVERFLOW);

  nexus_data_arena_release(&arena);
}

static void f_difference_check(void) {
  FBooks             books;
  FaustusCheck       check;
  FaustusLine        lines[2];
  FaustusTransaction booked;

  f_books_make(&books);
  check = f_check(&books, books.bank, F_TODAY);

  /* The bank has less: money left Unassigned for the outside world, under no category. */
  faustus_ledger_difference_lines(&books.chart, &check, -150, lines);
  faustus_ledger_transaction_init(&booked, f_id(110), F_TODAY, lines, 2u);
  F_CHECK(faustus_ledger_change_check(&books.chart, NULL, &booked, F_TODAY, NULL) == FF_NONE);
  F_CHECK(lines[0].account_kind == FAK_MONEY && lines[0].amount == -150 && lines[0].moved == F_TODAY);
  F_CHECK(nexus_uint128_compare(lines[0].account, books.bank));
  F_CHECK(nexus_uint128_compare(lines[0].virtual_account, books.unassigned));
  F_CHECK(lines[1].account_kind == FAK_OUTSIDE && lines[1].amount == 150);
  F_CHECK(nexus_identity_uuid_is_nil(lines[1].category));

  /* An account that is not counted has no virtual account. */
  check = f_check(&books, books.broker, F_TODAY);
  faustus_ledger_difference_lines(&books.chart, &check, 40, lines);
  F_CHECK(lines[0].amount == 40 && nexus_identity_uuid_is_nil(lines[0].virtual_account));
  F_CHECK(faustus_ledger_change_check(&books.chart, NULL, &booked, F_TODAY, NULL) == FF_NONE);
}

static void f_check_mark_check(void) {
  FBooks             books;
  FaustusLine        marked[4];
  FaustusLine        lines[4];
  FaustusTransaction after;
  FaustusTransaction move;
  FaustusCurrency    dollar;

  f_books_make(&books);

  /* The account's money up to the day is covered, and no other line. */
  F_CHECK(faustus_ledger_check_mark(&books.purchase, books.bank, books.euro, F_TODAY - 2, marked) == 1u);
  F_CHECK(marked[0].flags == FAUSTUS_LINE_CHECKED && marked[1].flags == 0u);
  F_CHECK(faustus_ledger_check_mark(&books.purchase, books.bank, books.euro, F_TODAY - 3, marked) == 0u);
  F_CHECK(faustus_ledger_check_mark(&books.purchase, books.cash, books.euro, F_TODAY, marked) == 0u);
  F_CHECK(faustus_money_currency_parse("USD", &dollar));
  F_CHECK(faustus_ledger_check_mark(&books.purchase, books.bank, dollar, F_TODAY, marked) == 0u);

  F_CHECK(faustus_ledger_check_mark(&books.purchase, books.bank, books.euro, F_TODAY, marked) == 1u);
  after       = books.purchase;
  after.lines = marked;
  F_CHECK(faustus_ledger_change_check(&books.chart, &books.purchase, &after, F_TODAY, NULL) == FF_NONE);
  /* Once covered it is not covered again. */
  F_CHECK(faustus_ledger_check_mark(&after, books.bank, books.euro, F_TODAY, lines) == 0u);

  /* What has not left the account is not on the bank's statement. */
  books.purchase_lines[0].moved = FAUSTUS_DAY_NONE;
  F_CHECK(faustus_ledger_check_mark(&books.purchase, books.bank, books.euro, F_TODAY, marked) == 0u);
  books.purchase_lines[0].moved = F_TODAY - 2;

  books.purchase.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(faustus_ledger_check_mark(&books.purchase, books.bank, books.euro, F_TODAY, marked) == 0u);

  /* A move leaves the account as it was: the bank never saw it, so a check says nothing of it. */
  lines[0] = faustus_ledger_line_money(books.bank, books.unassigned, books.euro, -500, F_TODAY - 1);
  lines[1] = faustus_ledger_line_money(books.bank, books.groceries, books.euro, 500, F_TODAY - 1);
  faustus_ledger_transaction_init(&move, f_id(102), F_TODAY - 1, lines, 2u);
  F_CHECK(faustus_ledger_check_mark(&move, books.bank, books.euro, F_TODAY, marked) == 0u);
}

static void f_late_entry_check(void) {
  FBooks             books;
  FaustusCheck       checks[2];
  FaustusTransaction pending;
  FaustusLine        lines[2];

  f_books_make(&books);
  checks[0] = f_check(&books, books.bank, F_TODAY - 8);
  checks[1] = f_check(&books, books.bank, F_TODAY - 1);

  /* Dated before a check: the debit two days ago arrives after the check of yesterday. */
  F_CHECK(faustus_ledger_entry_late(&books.purchase, books.bank, books.euro, F_TODAY - 1));
  F_CHECK(!faustus_ledger_entry_late(&books.purchase, books.bank, books.euro, F_TODAY - 2));
  F_CHECK(!faustus_ledger_entry_late(&books.purchase, books.cash, books.euro, F_TODAY));
  F_CHECK(faustus_ledger_change_late(NULL, &books.purchase, checks, 2u));
  F_CHECK(!faustus_ledger_change_late(NULL, &books.purchase, checks, 1u));
  F_CHECK(!faustus_ledger_change_late(NULL, &books.purchase, NULL, 0u));
  checks[1].account = books.cash;
  F_CHECK(!faustus_ledger_change_late(NULL, &books.purchase, checks, 2u));
  checks[1].account = books.bank;

  /* What already stood before the check does not arrive again. */
  F_CHECK(!faustus_ledger_change_late(&books.purchase, &books.purchase, checks, 2u));

  /* Money still to leave is late only once it is ticked off with a day before the check. */
  lines[0]       = books.purchase_lines[0];
  lines[1]       = books.purchase_lines[1];
  lines[0].moved = FAUSTUS_DAY_NONE;
  pending        = books.purchase;
  pending.lines  = lines;
  F_CHECK(!faustus_ledger_change_late(NULL, &pending, checks, 2u));
  F_CHECK(faustus_ledger_change_late(&pending, &books.purchase, checks, 2u));

  books.purchase.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(!faustus_ledger_change_late(NULL, &books.purchase, checks, 2u));
}

static void f_checked_changes_check(void) {
  FBooks             books;
  FaustusLine        stored_lines[2];
  FaustusLine        lines[2];
  FaustusTransaction stored;
  FaustusTransaction after;

  /* A transfer whose first side a check covers, and whose money is still on its way. */
  f_books_make(&books);
  stored_lines[0]       = faustus_ledger_line_money(books.bank, books.groceries, books.euro, -500, F_TODAY - 3);
  stored_lines[1]       = faustus_ledger_line_money(books.cash, books.groceries, books.euro, 500, FAUSTUS_DAY_NONE);
  stored_lines[0].flags = FAUSTUS_LINE_CHECKED;
  faustus_ledger_transaction_init(&stored, f_id(103), F_TODAY - 3, stored_lines, 2u);

  lines[0]       = stored_lines[0];
  lines[1]       = stored_lines[1];
  lines[1].moved = F_TODAY - 2;
  after          = stored;
  after.lines    = lines;
  after.flags    = FAUSTUS_TRANSACTION_LATE;
  /* Ticking the other side may find it late, and says so. */
  F_CHECK(faustus_ledger_change_check(&books.chart, &stored, &after, F_TODAY, NULL) == FF_NONE);

  after.flags = FAUSTUS_TRANSACTION_UNEXPLAINED;
  F_CHECK(faustus_ledger_change_check(&books.chart, &stored, &after, F_TODAY, NULL) == FF_CHECKED);

  after.flags    = 0u;
  lines[0].moved = F_TODAY - 4;
  F_CHECK(faustus_ledger_change_check(&books.chart, &stored, &after, F_TODAY, NULL) == FF_CHECKED);
  lines[0]        = stored_lines[0];
  lines[0].amount = -501;
  lines[1].amount = 501;
  F_CHECK(faustus_ledger_change_check(&books.chart, &stored, &after, F_TODAY, NULL) == FF_CHECKED);
}

int main(void) {
  f_bank_figure_check();
  f_difference_check();
  f_check_mark_check();
  f_late_entry_check();
  f_checked_changes_check();

  return 0;
}
