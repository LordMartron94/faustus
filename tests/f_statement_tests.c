/* A money account's statement over a stretch of days. */
#include <nexus.h>

#include <faustus.h>

#include "f_test.h"

#define F_FIRST ((FaustusDay)20000)
#define F_LAST  ((FaustusDay)20030)

/*
EUR 500 opening on the current account before the stretch; then in it a salary
of 3000 (checked), a purchase of 100 over two categories of which 30 was paid in
cash, a move between virtual accounts, a transfer of 200 to cash, a void
purchase, and a purchase debited after the last day.
*/
typedef struct FBooks {
  NexusDataArena     arena;
  FaustusLine        lines[24];
  FaustusTransaction transactions[8];

  FaustusCurrency euro;

  NexusUUID current;
  NexusUUID cash;
  NexusUUID food;
  NexusUUID home;
  NexusUUID salary;
  NexusUUID unassigned;
  NexusUUID holiday;

  uint32 line_count;
  uint32 count;
} FBooks;

static FaustusLine f_outside(const FBooks *books, NexusUUID category, FaustusAmount amount) {
  return faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), category, books->euro, amount);
}

static void f_write(FBooks *books, FaustusDay day, const FaustusLine *lines, uint32 count) {
  FaustusTransaction *made = &books->transactions[books->count];
  uint32              index;

  for (index = 0u; index < count; index++) {
    books->lines[books->line_count + index] = lines[index];
  }

  faustus_ledger_transaction_init(made, f_id((uint8)(100u + books->count)), day, &books->lines[books->line_count], count);
  books->line_count += count;
  books->count++;
}

static void f_books_make(FBooks *books) {
  FaustusLine lines[4];
  NexusUUID   nil = nexus_identity_uuid_nil();

  nexus_memory_object_clear(*books);
  nexus_data_arena_initialize(&books->arena);
  F_CHECK(faustus_money_currency_parse("EUR", &books->euro));
  books->current    = f_id(1);
  books->cash       = f_id(2);
  books->food       = f_id(3);
  books->home       = f_id(4);
  books->salary     = f_id(5);
  books->unassigned = faustus_ledger_unassigned_id();
  books->holiday    = f_id(6);

  lines[0] = faustus_ledger_line_money(books->current, books->unassigned, books->euro, 50000, F_FIRST - 10);
  lines[1] = faustus_ledger_line_other(FAK_OPENING, nil, nil, books->euro, -50000);
  f_write(books, F_FIRST - 10, lines, 2u);

  lines[0]       = faustus_ledger_line_money(books->current, books->unassigned, books->euro, 300000, F_FIRST);
  lines[0].flags = FAUSTUS_LINE_CHECKED;
  lines[1]       = f_outside(books, books->salary, -300000);
  f_write(books, F_FIRST, lines, 2u);

  lines[0] = faustus_ledger_line_money(books->current, books->unassigned, books->euro, -7000, F_FIRST + 5);
  lines[1] = faustus_ledger_line_money(books->cash, books->unassigned, books->euro, -3000, F_FIRST + 3);
  lines[2] = f_outside(books, books->food, 8000);
  lines[3] = f_outside(books, books->home, 2000);
  f_write(books, F_FIRST + 3, lines, 4u);

  lines[0] = faustus_ledger_line_money(books->current, books->unassigned, books->euro, -1000, F_FIRST + 4);
  lines[1] = faustus_ledger_line_money(books->current, books->holiday, books->euro, 1000, F_FIRST + 4);
  f_write(books, F_FIRST + 4, lines, 2u);

  lines[0] = faustus_ledger_line_money(books->current, books->unassigned, books->euro, -20000, F_FIRST + 2);
  lines[1] = faustus_ledger_line_money(books->cash, books->unassigned, books->euro, 20000, F_FIRST + 2);
  f_write(books, F_FIRST + 2, lines, 2u);

  lines[0] = faustus_ledger_line_money(books->current, books->unassigned, books->euro, -999, F_FIRST + 1);
  lines[1] = f_outside(books, books->food, 999);
  f_write(books, F_FIRST + 1, lines, 2u);
  books->transactions[books->count - 1u].flags = FAUSTUS_TRANSACTION_VOID;

  lines[0] = faustus_ledger_line_money(books->current, books->unassigned, books->euro, -4500, F_LAST + 2);
  lines[1] = f_outside(books, books->food, 4500);
  f_write(books, F_LAST - 1, lines, 2u);
}

static FaustusStatement f_statement(FBooks *books, NexusUUID account) {
  FaustusStatement statement;
  FaustusPeriod    stretch = {F_FIRST, F_LAST};

  F_CHECK(faustus_statement_account(&books->arena, books->transactions, books->count, account, books->euro, stretch, &statement) == FF_NONE);

  return statement;
}

static FaustusAmount f_total(const FaustusStatement *statement, FaustusAccountKind kind, NexusUUID category) {
  uint32 index;

  for (index = 0u; index < statement->total_count; index++) {
    if (statement->totals[index].kind == kind && nexus_uint128_compare(statement->totals[index].category, category)) {
      return statement->totals[index].amount;
    }
  }

  return 0;
}

static void f_entries_check(FBooks *books) {
  FaustusStatement statement = f_statement(books, books->current);
  FaustusBalances *balances  = faustus_balances_create(&books->arena, F_LAST);
  uint32           index;

  F_CHECK(statement.opening == 50000);
  F_CHECK(statement.entry_count == 3u);
  F_CHECK(statement.entries[0].transaction == 1u && statement.entries[0].amount == 300000 && statement.entries[0].balance == 350000);
  F_CHECK(statement.entries[1].transaction == 4u && statement.entries[1].amount == -20000 && statement.entries[1].balance == 330000);
  F_CHECK(statement.entries[2].transaction == 2u && statement.entries[2].day == F_FIRST + 5 && statement.entries[2].balance == 323000);
  F_CHECK(statement.entries[0].checked && !statement.entries[1].checked && statement.unchecked == 2u);
  F_CHECK(statement.closing == 323000 && statement.received == 300000 && statement.paid == -27000);
  F_CHECK(statement.pending_count == 1u && statement.pending[0].transaction == 6u && statement.pending[0].amount == -4500);

  for (index = 0u; index < books->count; index++) {
    F_CHECK(faustus_balances_add(balances, &books->transactions[index]) == FF_NONE);
  }

  F_CHECK(statement.closing == faustus_balances_account(balances, books->current, books->euro));
}

static void f_totals_check(FBooks *books) {
  FaustusStatement statement = f_statement(books, books->current);
  NexusUUID        nil       = nexus_identity_uuid_nil();

  /* 70 of the purchase's 100 left this account: 80 to 20 over food and home. */
  F_CHECK(statement.total_count == 4u);
  F_CHECK(f_total(&statement, FAK_OUTSIDE, books->salary) == 300000);
  F_CHECK(f_total(&statement, FAK_OUTSIDE, books->food) == -5600);
  F_CHECK(f_total(&statement, FAK_OUTSIDE, books->home) == -1400);
  F_CHECK(f_total(&statement, FAK_MONEY, nil) == -20000);
}

/* Net worth of chosen accounts: the others' money is not counted, everything else is. */
static void f_without_check(FBooks *books) {
  FaustusBalances *balances = faustus_balances_create(&books->arena, F_LAST);
  uint32           index;

  for (index = 0u; index < books->count; index++) {
    F_CHECK(faustus_balances_add_without(balances, &books->transactions[index], &books->cash, 1u) == FF_NONE);
  }

  F_CHECK(faustus_balances_account(balances, books->cash, books->euro) == 0);
  F_CHECK(faustus_balances_account(balances, books->current, books->euro) == 323000);
  F_CHECK(faustus_balances_counted(balances, books->euro) == 318500);
}

/*
A transfer with a fee paid on top: 100 to cash and 2 of fee, both off the
current account. The transfer stays a transfer on the statement that pays it.
*/
static void f_transfer_fee_check(FBooks *books) {
  FaustusLine      lines[3];
  FaustusStatement statement;
  NexusUUID        fee = f_id(7);

  books->line_count = 0u;
  books->count      = 0u;

  lines[0] = faustus_ledger_line_money(books->current, books->unassigned, books->euro, -10200, F_FIRST + 1);
  lines[1] = faustus_ledger_line_money(books->cash, books->unassigned, books->euro, 10000, F_FIRST + 1);
  lines[2] = f_outside(books, fee, 200);
  f_write(books, F_FIRST + 1, lines, 3u);

  statement = f_statement(books, books->current);
  F_CHECK(f_total(&statement, FAK_OUTSIDE, fee) == -200);
  F_CHECK(f_total(&statement, FAK_MONEY, nexus_identity_uuid_nil()) == -10000);

  statement = f_statement(books, books->cash);
  F_CHECK(statement.total_count == 1u && f_total(&statement, FAK_MONEY, nexus_identity_uuid_nil()) == 10000);
}

int main(void) {
  FBooks books;

  f_books_make(&books);
  f_entries_check(&books);
  f_totals_check(&books);
  f_without_check(&books);
  f_transfer_fee_check(&books);
  nexus_data_arena_release(&books.arena);

  return 0;
}
