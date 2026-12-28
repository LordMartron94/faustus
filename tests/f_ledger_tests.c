#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

/* A small chart and one purchase of EUR 23.50 on a counted account, which each test breaks in one way. */
typedef struct FBooks {
  FaustusAccount        accounts[3];
  FaustusVirtualAccount virtual_accounts[2];
  FaustusCategory       categories[1];
  FaustusCurrency       bank_currencies[1];
  FaustusChart          chart;

  FaustusLine        lines[4];
  FaustusTransaction transaction;

  FaustusCurrency euro;
  FaustusCurrency dollar;
  NexusUUID       bank;    /* counted, EUR only */
  NexusUUID       broker;  /* not counted */
  NexusUUID       holding; /* a share */
  NexusUUID       unassigned;
  NexusUUID       groceries;
  NexusUUID       food;
} FBooks;

#define F_TODAY ((FaustusDay)20000)

static void f_books_make(FBooks *books) {
  nexus_memory_object_clear(*books);
  F_CHECK(faustus_money_currency_parse("EUR", &books->euro));
  F_CHECK(faustus_money_currency_parse("USD", &books->dollar));

  books->bank       = f_id(1);
  books->broker     = f_id(2);
  books->holding    = f_id(3);
  books->unassigned = faustus_ledger_unassigned_id();
  books->groceries  = f_id(4);
  books->food       = f_id(5);

  books->bank_currencies[0] = books->euro;

  books->accounts[0].id             = books->bank;
  books->accounts[0].kind           = FAK_MONEY;
  books->accounts[0].counted        = TRUE;
  books->accounts[0].currencies     = books->bank_currencies;
  books->accounts[0].currency_count = 1u;
  books->accounts[1].id             = books->broker;
  books->accounts[1].kind           = FAK_MONEY;
  books->accounts[2].id             = books->holding;
  books->accounts[2].kind           = FAK_HOLDING;

  books->virtual_accounts[0].id = books->unassigned;
  books->virtual_accounts[1].id = books->groceries;
  books->categories[0].id       = books->food;

  books->chart.accounts              = books->accounts;
  books->chart.account_count         = 3u;
  books->chart.virtual_accounts      = books->virtual_accounts;
  books->chart.virtual_account_count = 2u;
  books->chart.categories            = books->categories;
  books->chart.category_count        = 1u;

  books->lines[0] = faustus_ledger_line_money(books->bank, books->groceries, books->euro, -2350, F_TODAY);
  books->lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), books->food, books->euro, 2350);
  faustus_ledger_transaction_init(&books->transaction, f_id(100), F_TODAY, books->lines, 2u);
}

static boolean f_fault_is(const FBooks *books, FaustusFault expected, uint32 expected_line) {
  uint32       line  = 99u;
  FaustusFault fault = faustus_ledger_transaction_check(&books->chart, &books->transaction, &line);

  return fault == expected && (fault == FF_NONE || line == expected_line);
}

static void f_transaction_rules_check(void) {
  FBooks books;

  f_books_make(&books);
  F_CHECK(f_fault_is(&books, FF_NONE, 0u));

  /* Rule 1: the lines of each currency add up to zero. */
  books.lines[1].amount = 2349;
  F_CHECK(f_fault_is(&books, FF_UNBALANCED, 2u));

  f_books_make(&books);
  books.lines[1].currency = books.dollar;
  F_CHECK(f_fault_is(&books, FF_UNBALANCED, 2u));

  /* Sums beyond 64 bits are still sums, not wraps: these two would wrap to zero. */
  f_books_make(&books);
  books.lines[0].amount = INT64_MIN_VAL;
  books.lines[1].amount = INT64_MIN_VAL;
  F_CHECK(f_fault_is(&books, FF_UNBALANCED, 2u));

  f_books_make(&books);
  books.transaction.line_count = 1u;
  F_CHECK(f_fault_is(&books, FF_LINES_TOO_FEW, 1u));

  /* Rule 2: one virtual account on every line of a counted account, and on no other. */
  f_books_make(&books);
  books.lines[0].virtual_account = nexus_identity_uuid_nil();
  F_CHECK(f_fault_is(&books, FF_VIRTUAL_ACCOUNT_MISSING, 0u));

  f_books_make(&books);
  books.lines[1].virtual_account = books.groceries;
  F_CHECK(f_fault_is(&books, FF_VIRTUAL_ACCOUNT_MISPLACED, 1u));

  f_books_make(&books);
  books.lines[0].account = books.broker;
  F_CHECK(f_fault_is(&books, FF_VIRTUAL_ACCOUNT_MISPLACED, 0u));

  f_books_make(&books);
  books.lines[0].virtual_account = f_id(50);
  F_CHECK(f_fault_is(&books, FF_VIRTUAL_ACCOUNT_UNKNOWN, 0u));

  /* What a line is on. */
  f_books_make(&books);
  books.lines[0].account = f_id(50);
  F_CHECK(f_fault_is(&books, FF_ACCOUNT_UNKNOWN, 0u));

  f_books_make(&books);
  books.lines[0].account = books.holding;
  F_CHECK(f_fault_is(&books, FF_ACCOUNT_UNKNOWN, 0u));

  f_books_make(&books);
  books.lines[1].account = books.bank;
  F_CHECK(f_fault_is(&books, FF_ACCOUNT_UNKNOWN, 1u));

  f_books_make(&books);
  books.lines[1].account_kind = FAK_COUNT;
  F_CHECK(f_fault_is(&books, FF_ACCOUNT_UNKNOWN, 1u));

  f_books_make(&books);
  books.lines[0].currency = books.dollar;
  books.lines[1].currency = books.dollar;
  F_CHECK(f_fault_is(&books, FF_CURRENCY_NOT_HELD, 0u));

  f_books_make(&books);
  books.lines[1].currency = FAUSTUS_CURRENCY_NONE;
  F_CHECK(f_fault_is(&books, FF_CURRENCY_UNKNOWN, 1u));

  f_books_make(&books);
  books.lines[0].amount = 0;
  books.lines[1].amount = 0;
  F_CHECK(f_fault_is(&books, FF_AMOUNT_ZERO, 0u));

  f_books_make(&books);
  books.lines[1].category = f_id(50);
  F_CHECK(f_fault_is(&books, FF_CATEGORY_UNKNOWN, 1u));

  f_books_make(&books);
  books.lines[0].category = books.food;
  F_CHECK(f_fault_is(&books, FF_CATEGORY_MISPLACED, 0u));

  f_books_make(&books);
  books.lines[0].quantity = 1;
  F_CHECK(f_fault_is(&books, FF_QUANTITY_MISPLACED, 0u));

  f_books_make(&books);
  books.lines[1].moved = F_TODAY;
  F_CHECK(f_fault_is(&books, FF_DAY_MISPLACED, 1u));

  f_books_make(&books);
  books.transaction.day = FAUSTUS_DAY_NONE;
  F_CHECK(f_fault_is(&books, FF_DAY_MISSING, 2u));

  /* A closed account keeps its history, and a void transaction is checked like any other. */
  f_books_make(&books);
  books.accounts[0].closed         = TRUE;
  books.virtual_accounts[1].closed = TRUE;
  books.transaction.flags          = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_fault_is(&books, FF_NONE, 0u));
}

/* The stored transaction is the purchase of f_books_make; `after` starts as a copy of it. */
typedef struct FChange {
  FBooks             books;
  FaustusLine        stored_lines[2];
  FaustusTransaction stored;
} FChange;

static void f_change_make(FChange *change) {
  f_books_make(&change->books);
  change->books.lines[0].moved = FAUSTUS_DAY_NONE; /* still to leave */

  change->stored_lines[0] = change->books.lines[0];
  change->stored_lines[1] = change->books.lines[1];
  change->stored          = change->books.transaction;
  change->stored.lines    = change->stored_lines;
}

static boolean f_change_is(const FChange *change, boolean is_new, FaustusFault expected) {
  FaustusFault fault = faustus_ledger_change_check(&change->books.chart, is_new ? NULL : &change->stored, &change->books.transaction, F_TODAY, NULL);

  return fault == expected;
}

static void f_change_rules_check(void) {
  FChange change;

  f_change_make(&change);
  F_CHECK(f_change_is(&change, TRUE, FF_NONE));
  F_CHECK(f_change_is(&change, FALSE, FF_NONE));

  /* What the transaction itself breaks is refused first. */
  change.books.lines[1].amount = 1;
  F_CHECK(f_change_is(&change, TRUE, FF_UNBALANCED));

  /* Rule 4: only what has happened. */
  f_change_make(&change);
  change.books.transaction.day = F_TODAY + 1;
  F_CHECK(f_change_is(&change, TRUE, FF_DAY_FUTURE));

  f_change_make(&change);
  change.books.lines[0].moved = F_TODAY + 1;
  F_CHECK(f_change_is(&change, TRUE, FF_DAY_FUTURE));

  /* A closed account or virtual account takes no new line, and keeps the ones it has. */
  f_change_make(&change);
  change.books.accounts[0].closed = TRUE;
  F_CHECK(f_change_is(&change, TRUE, FF_ACCOUNT_CLOSED));
  F_CHECK(f_change_is(&change, FALSE, FF_NONE));
  change.books.lines[0].amount = -100;
  change.books.lines[1].amount = 100;
  F_CHECK(f_change_is(&change, FALSE, FF_ACCOUNT_CLOSED));

  f_change_make(&change);
  change.books.virtual_accounts[1].closed = TRUE;
  F_CHECK(f_change_is(&change, TRUE, FF_ACCOUNT_CLOSED));
  change.books.lines[0].moved = F_TODAY;
  F_CHECK(f_change_is(&change, FALSE, FF_NONE));

  /* Rule 5: a mistake is marked void and stays so. */
  f_change_make(&change);
  change.stored.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_change_is(&change, FALSE, FF_VOID_FINAL));
  change.books.transaction.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_change_is(&change, FALSE, FF_NONE));
  change.books.transaction.party = f_id(60);
  F_CHECK(f_change_is(&change, FALSE, FF_VOID_FINAL));

  /* Rule 5: a checked transaction may be voided, checked further or have a debit ticked off. */
  f_change_make(&change);
  change.stored_lines[1].flags = FAUSTUS_LINE_CHECKED;
  change.books.lines[1].flags  = FAUSTUS_LINE_CHECKED;
  change.books.lines[0].moved  = F_TODAY;
  F_CHECK(f_change_is(&change, FALSE, FF_NONE));
  change.books.lines[0].flags = FAUSTUS_LINE_CHECKED;
  F_CHECK(f_change_is(&change, FALSE, FF_NONE));
  change.books.transaction.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_change_is(&change, FALSE, FF_NONE));

  /* And nothing else. */
  change.books.transaction.party = f_id(60);
  F_CHECK(f_change_is(&change, FALSE, FF_CHECKED));

  f_change_make(&change);
  change.stored_lines[0].flags = FAUSTUS_LINE_CHECKED;
  F_CHECK(f_change_is(&change, FALSE, FF_CHECKED)); /* a check mark does not come off */

  change.books.lines[0].flags = FAUSTUS_LINE_CHECKED;
  change.books.lines[0].moved = F_TODAY; /* nor does a checked line's day change */
  F_CHECK(f_change_is(&change, FALSE, FF_CHECKED));

  change.books.lines[0].moved  = FAUSTUS_DAY_NONE;
  change.books.lines[0].amount = -100;
  change.books.lines[1].amount = 100;
  F_CHECK(f_change_is(&change, FALSE, FF_CHECKED));

  f_change_make(&change);
  change.stored_lines[1].flags = FAUSTUS_LINE_CHECKED;
  change.books.lines[1].flags  = FAUSTUS_LINE_CHECKED;
  change.books.transaction.day = F_TODAY - 1;
  F_CHECK(f_change_is(&change, FALSE, FF_CHECKED));
}

static void f_balances_check(void) {
  NexusDataArena   arena;
  FaustusBalances *balances;
  FBooks           opening;
  FBooks           pending;
  FBooks           huge;

  nexus_data_arena_initialize(&arena);
  balances = faustus_balances_create(&arena, F_TODAY);

  /* An opening balance: EUR 100.00 on the bank, in Unassigned. */
  f_books_make(&opening);
  opening.lines[0] = faustus_ledger_line_money(opening.bank, opening.unassigned, opening.euro, 10000, F_TODAY);
  opening.lines[1] = faustus_ledger_line_other(FAK_OPENING, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), opening.euro, -10000);
  F_CHECK(faustus_balances_add(balances, &opening.transaction) == FF_NONE);
  F_CHECK(faustus_balances_account(balances, opening.bank, opening.euro) == 10000);
  F_CHECK(faustus_balances_account(balances, opening.bank, opening.dollar) == 0);
  F_CHECK(faustus_balances_virtual(balances, opening.unassigned, opening.euro) == 10000);
  F_CHECK(faustus_balances_counted(balances, opening.euro) == 10000);

  /* A purchase not yet debited has left its virtual account and not the bank. */
  f_books_make(&pending);
  pending.lines[0].moved = FAUSTUS_DAY_NONE;
  F_CHECK(faustus_balances_add(balances, &pending.transaction) == FF_NONE);
  F_CHECK(faustus_balances_account(balances, pending.bank, pending.euro) == 10000);
  F_CHECK(faustus_balances_virtual(balances, pending.groceries, pending.euro) == -2350);
  F_CHECK(faustus_balances_counted(balances, pending.euro) == 7650);

  F_CHECK(faustus_balances_remove(balances, &pending.transaction) == FF_NONE);
  F_CHECK(faustus_balances_virtual(balances, pending.groceries, pending.euro) == 0);
  F_CHECK(faustus_balances_counted(balances, pending.euro) == 10000);

  /* A void transaction counts for nothing, and neither does one of a later day. */
  f_books_make(&pending);
  pending.transaction.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(faustus_balances_add(balances, &pending.transaction) == FF_NONE);
  pending.transaction.flags = 0u;
  pending.transaction.day   = F_TODAY + 1;
  pending.lines[0].moved    = F_TODAY + 1;
  F_CHECK(faustus_balances_add(balances, &pending.transaction) == FF_NONE);
  F_CHECK(faustus_balances_account(balances, pending.bank, pending.euro) == 10000);
  F_CHECK(faustus_balances_virtual(balances, pending.groceries, pending.euro) == 0);

  /* What would not fit is refused and changes nothing, in whatever account or virtual account it lands. */
  f_books_make(&huge);
  huge.lines[0] = faustus_ledger_line_money(huge.bank, huge.groceries, huge.euro, INT64_MAX_VAL - 1, F_TODAY);
  F_CHECK(faustus_balances_add(balances, &huge.transaction) == FF_OVERFLOW);
  F_CHECK(faustus_balances_account(balances, huge.bank, huge.euro) == 10000);
  F_CHECK(faustus_balances_virtual(balances, huge.groceries, huge.euro) == 0);
  huge.lines[0].amount = INT64_MIN_VAL;
  F_CHECK(faustus_balances_add(balances, &huge.transaction) == FF_OVERFLOW);
  F_CHECK(faustus_balances_counted(balances, huge.euro) == 10000);

  nexus_data_arena_release(&arena);
}

static void f_currencies_check(void) {
  FaustusCurrency euro = FAUSTUS_CURRENCY_NONE;
  FaustusCurrency other;
  char            code[FAUSTUS_CURRENCY_CODE_CAPACITY];

  F_CHECK(faustus_money_currency_parse("EUR", &euro));
  F_CHECK(euro != FAUSTUS_CURRENCY_NONE);
  F_CHECK(faustus_money_currency_digits(euro) == 2u);

  faustus_money_currency_write(euro, code);
  F_CHECK(nexus_strings_string_equals(code, "EUR"));

  F_CHECK(faustus_money_currency_parse("JPY", &other) && faustus_money_currency_digits(other) == 0u && other != euro);
  F_CHECK(faustus_money_currency_parse("KWD", &other) && faustus_money_currency_digits(other) == 3u);
  F_CHECK(faustus_money_currency_parse("CLF", &other) && faustus_money_currency_digits(other) == 4u);

  other = euro;
  F_CHECK(!faustus_money_currency_parse("eur", &other));
  F_CHECK(!faustus_money_currency_parse("EURO", &other));
  F_CHECK(!faustus_money_currency_parse("EU", &other));
  F_CHECK(!faustus_money_currency_parse("", &other));
  F_CHECK(!faustus_money_currency_parse("XXX", &other));
  F_CHECK(other == euro); /* a refusal writes nothing */
}

/* Categories form a tree: a top one, one under it, and a second top one for income. */
static void f_category_rules_check(void) {
  FaustusCategory categories[3];
  FaustusChart    chart;

  nexus_memory_object_clear(categories);
  nexus_memory_object_clear(chart);

  categories[0].id     = f_id(5);
  categories[1].id     = f_id(6);
  categories[1].parent = f_id(5);
  categories[2].id     = f_id(7);
  categories[2].income = TRUE;

  chart.categories     = categories;
  chart.category_count = 3u;

  F_CHECK(faustus_ledger_category_check(&chart, f_id(5)) == FF_NONE);
  F_CHECK(faustus_ledger_category_check(&chart, f_id(6)) == FF_NONE);
  F_CHECK(faustus_ledger_category_check(&chart, f_id(50)) == FF_CATEGORY_UNKNOWN);

  categories[1].parent = f_id(50);
  F_CHECK(faustus_ledger_category_check(&chart, f_id(6)) == FF_CATEGORY_UNKNOWN);

  /* Under itself, directly or through another. */
  categories[1].parent = f_id(6);
  F_CHECK(faustus_ledger_category_check(&chart, f_id(6)) == FF_CATEGORY_LOOP);

  categories[1].parent = f_id(5);
  categories[0].parent = f_id(6);
  F_CHECK(faustus_ledger_category_check(&chart, f_id(5)) == FF_CATEGORY_LOOP);
  F_CHECK(faustus_ledger_category_check(&chart, f_id(6)) == FF_CATEGORY_LOOP);

  /* Income and spending are separate branches. */
  categories[0].parent = nexus_identity_uuid_nil();
  categories[1].parent = f_id(7);
  F_CHECK(faustus_ledger_category_check(&chart, f_id(6)) == FF_CATEGORY_INCOME);

  categories[1].income = TRUE;
  F_CHECK(faustus_ledger_category_check(&chart, f_id(6)) == FF_NONE);
}

static FaustusRate f_rate(const FBooks *books, int64 value) {
  FaustusRate rate;

  rate.value = value;
  rate.from  = books->dollar;
  rate.to    = books->euro;

  return rate;
}

static void f_conversion_check(void) {
  FBooks        books;
  FaustusRate   rates[3];
  FaustusRate   rate;
  FaustusAmount amount = 7;

  f_books_make(&books);

  /* One dollar is 0.92 euro: USD 100.00 is EUR 92.00. */
  rate = f_rate(&books, 92000000);
  F_CHECK(faustus_money_convert(10000, &rate, &amount) == FF_NONE && amount == 9200);

  /* Half a cent goes away from zero, both ways: 0.5 of USD 0.01 and 0.03. */
  rate = f_rate(&books, 50000000);
  F_CHECK(faustus_money_convert(1, &rate, &amount) == FF_NONE && amount == 1);
  F_CHECK(faustus_money_convert(-3, &rate, &amount) == FF_NONE && amount == -2);

  /* Currencies with different smallest units: one yen is EUR 0.0062, so JPY 1000 is EUR 6.20. */
  rate = f_rate(&books, 620000);
  F_CHECK(faustus_money_currency_parse("JPY", &rate.from));
  F_CHECK(faustus_money_convert(1000, &rate, &amount) == FF_NONE && amount == 620);

  /* And back: EUR 6.20 at 161.29 yen a euro is JPY 1000. */
  rate.to    = rate.from;
  rate.from  = books.euro;
  rate.value = (int64)16129032 * 1000;
  F_CHECK(faustus_money_convert(620, &rate, &amount) == FF_NONE && amount == 1000);

  /* An answer past 64 bits is refused and nothing is written. */
  rate = f_rate(&books, 200000000);
  F_CHECK(faustus_money_convert(INT64_MAX_VAL, &rate, &amount) == FF_OVERFLOW && amount == 1000);

  /* By pair among several: the later of two counts, and another pair's is passed over. */
  rates[0]    = f_rate(&books, 90000000);
  rates[1]    = f_rate(&books, 92000000);
  rates[2]    = f_rate(&books, 50000000);
  rates[2].to = rates[2].from;
  F_CHECK(faustus_money_convert_into(10000, rates[0].from, books.euro, rates, 3u, &amount) == FF_NONE && amount == 9200);
  F_CHECK(faustus_money_convert_into(10000, books.euro, rates[0].from, rates, 3u, &amount) == FF_CURRENCY_UNKNOWN && amount == 9200);

  /* What is there already, and nothing, need no rate. */
  F_CHECK(faustus_money_convert_into(7, books.euro, books.euro, NULL, 0u, &amount) == FF_NONE && amount == 7);
  F_CHECK(faustus_money_convert_into(0, books.euro, rates[0].from, NULL, 0u, &amount) == FF_NONE && amount == 0);
}

static void f_faults_check(void) {
  uint32 fault;

  F_CHECK(faustus_fault_describe(FF_NONE)[0] == '\0');

  for (fault = 1u; fault < (uint32)FF_COUNT; fault++) {
    F_CHECK(faustus_fault_describe((FaustusFault)fault)[0] != '\0');
  }
}

static void f_kind_check(void) {
  FBooks books;

  f_books_make(&books);
  F_CHECK(faustus_ledger_transaction_kind(&books.chart, &books.transaction) == FTK_EXPENSE);

  /* Money in under an income category is income; under another, or none, it is not. */
  books.lines[0].amount      = 2350;
  books.lines[1].amount      = -2350;
  books.categories[0].income = TRUE;
  F_CHECK(faustus_ledger_transaction_kind(&books.chart, &books.transaction) == FTK_INCOME);
  books.categories[0].income = FALSE;
  F_CHECK(faustus_ledger_transaction_kind(&books.chart, &books.transaction) == FTK_OTHER);

  /* A refund is neither. */
  books.categories[0].income = TRUE;
  books.transaction.refunds  = f_id(101);
  F_CHECK(faustus_ledger_transaction_kind(&books.chart, &books.transaction) == FTK_OTHER);
  books.transaction.refunds = nexus_identity_uuid_nil();

  books.lines[1].account_kind = FAK_OPENING;
  F_CHECK(faustus_ledger_transaction_kind(&books.chart, &books.transaction) == FTK_OPENING);
  books.lines[1].account_kind = FAK_EXCHANGE;
  F_CHECK(faustus_ledger_transaction_kind(&books.chart, &books.transaction) == FTK_EXCHANGE);
  books.lines[1].account_kind = FAK_DEBT;
  F_CHECK(faustus_ledger_transaction_kind(&books.chart, &books.transaction) == FTK_OTHER);

  books.lines[0] = faustus_ledger_line_money(books.bank, books.groceries, books.euro, -100, F_TODAY);
  books.lines[1] = faustus_ledger_line_money(books.broker, nexus_identity_uuid_nil(), books.euro, 100, F_TODAY);
  F_CHECK(faustus_ledger_transaction_kind(&books.chart, &books.transaction) == FTK_TRANSFER);
  books.lines[1] = faustus_ledger_line_money(books.bank, books.unassigned, books.euro, 100, F_TODAY);
  F_CHECK(faustus_ledger_transaction_kind(&books.chart, &books.transaction) == FTK_MOVE);
}

int main(void) {
  f_kind_check();
  f_currencies_check();
  f_faults_check();
  f_transaction_rules_check();
  f_change_rules_check();
  f_category_rules_check();
  f_balances_check();
  f_conversion_check();

  return 0;
}
