/* Orders paid in parts: their lines, where they stand, and what of them is still a bill. */
#include <nexus.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

#define F_ENTRY_CAPACITY 8u
#define F_PART_CAPACITY  8u

/* One order with its transactions: the pay-later account 2, the current account 1, the virtual account 3. */
typedef struct FOrderBooks {
  FaustusOrder       order;
  FaustusOrderPart   parts[3];
  FaustusTransaction transactions[F_ENTRY_CAPACITY];
  FaustusLine        lines[F_ENTRY_CAPACITY][4];
  FaustusOrderEntry  entries[F_ENTRY_CAPACITY];
  uint32             count;

  FaustusOrderState     state;
  FaustusOrderPartState states[F_PART_CAPACITY];
  uint32                state_count;
} FOrderBooks;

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

static FaustusAccount f_account(uint32 number) {
  FaustusAccount account;

  account.id             = f_id(number);
  account.kind           = FAK_MONEY;
  account.counted        = TRUE;
  account.closed         = FALSE;
  account.currencies     = NULL;
  account.currency_count = 0u;

  return account;
}

/* An order of 90.00 in three parts of 30.00, on the first of February, March and April. */
static void f_books_init(FOrderBooks *books) {
  nexus_memory_bytes_clear(books, NEXUS_SIZEOF(*books));

  books->order.id              = f_id(50u);
  books->order.account         = f_id(2u);
  books->order.virtual_account = f_id(3u);
  books->order.currency        = f_euro();

  /* Out of order: the state sorts them. */
  books->parts[0].due    = f_day("2027-03-01");
  books->parts[0].amount = 3000;
  books->parts[1].due    = f_day("2027-04-01");
  books->parts[1].amount = 3000;
  books->parts[2].due    = f_day("2027-02-01");
  books->parts[2].amount = 3000;
}

/* Books the next transaction, whose lines are already written. */
static FaustusTransaction *f_book(FOrderBooks *books, FaustusOrderEntryKind kind, uint32 line_count, FaustusDay day) {
  FaustusTransaction *transaction = &books->transactions[books->count];

  faustus_ledger_transaction_init(transaction, f_id(100u + books->count), day, books->lines[books->count], line_count);

  if (kind == FOE_RETURN || kind == FOE_RETURN_COVERS_FEES) {
    transaction->refunds = books->transactions[0].id;
  }

  books->entries[books->count].transaction = transaction;
  books->entries[books->count].kind        = kind;
  books->count++;

  return transaction;
}

static FaustusFault f_state(FOrderBooks *books) {
  return faustus_order_state(&books->order, books->parts, 3u, books->entries, books->count, &books->state, books->states, F_PART_CAPACITY,
                             &books->state_count);
}

static void f_buy(FOrderBooks *books, boolean set_aside) {
  faustus_order_purchase_lines(&books->order, 9000, set_aside, f_id(7u), f_day("2027-01-05"), books->lines[books->count]);
  (void)f_book(books, FOE_PURCHASE, 2u, f_day("2027-01-05"));
  F_CHECK(f_state(books) == FF_NONE);
}

static void f_set_aside(FOrderBooks *books, FaustusAmount amount) {
  F_CHECK(faustus_order_set_aside_lines(&books->order, &books->state, amount, f_day("2027-01-20"), books->lines[books->count]) == FF_NONE);
  (void)f_book(books, FOE_SET_ASIDE, 2u, f_day("2027-01-20"));
  F_CHECK(f_state(books) == FF_NONE);
}

static uint32 f_pay(FOrderBooks *books, FaustusAmount amount) {
  FaustusAccount current = f_account(1u);
  uint32         count   = 0u;

  F_CHECK(faustus_order_pay_lines(&books->order, &current, &books->state, amount, f_day("2027-02-01"), books->lines[books->count], &count) ==
          FF_NONE);
  (void)f_book(books, FOE_PAYMENT, count, f_day("2027-02-01"));
  F_CHECK(f_state(books) == FF_NONE);

  return count;
}

static FaustusFault f_return(FOrderBooks *books, uint32 account_number, FaustusAmount amount) {
  FaustusAccount account = f_account(account_number);
  uint32         count   = 0u;
  FaustusFault   fault;

  fault = faustus_order_return_lines(&books->order, &books->transactions[0], books->transactions, books->count, &account, &books->state, amount,
                                     f_day("2027-02-10"), books->lines[books->count], 4u, &count);

  if (fault == FF_NONE) {
    (void)f_book(books, FOE_RETURN, count, f_day("2027-02-10"));
    F_CHECK(f_state(books) == FF_NONE);
  }

  return fault;
}

static void f_check_line(const FaustusLine *line, uint32 account, NexusUUID holder, FaustusAmount amount) {
  F_CHECK(nexus_uint128_compare(line->account, f_id(account)));
  F_CHECK(nexus_uint128_compare(line->virtual_account, holder));
  F_CHECK(line->amount == amount);
}

static void f_check_part(const FaustusOrderPartState *part, FaustusAmount paid, FaustusAmount returned, FaustusAmount owed, FaustusAmount set_aside) {
  F_CHECK(part->paid == paid);
  F_CHECK(part->returned == returned);
  F_CHECK(part->owed == owed);
  F_CHECK(part->set_aside == set_aside);
}

static void f_parts_check_test(void) {
  FOrderBooks books;

  f_books_init(&books);
  F_CHECK(faustus_order_parts_check(books.parts, 3u, 9000, f_day("2027-01-05")) == FF_NONE);
  F_CHECK(faustus_order_parts_check(books.parts, 3u, 9001, f_day("2027-01-05")) == FF_ORDER_PARTS);
  F_CHECK(faustus_order_parts_check(books.parts, 3u, 9000, f_day("2027-02-02")) == FF_ORDER_PARTS);
  F_CHECK(faustus_order_parts_check(books.parts, 0u, 0, f_day("2027-01-05")) == FF_ORDER_PARTS);
}

/* Set aside part by part, paid with more than that, and returned in part: the ledger takes every line. */
static void f_each_part_test(void) {
  FOrderBooks           books;
  FaustusAccount        accounts[2];
  FaustusVirtualAccount virtual_accounts[2];
  FaustusCategory       category;
  FaustusChart          chart;
  NexusUUID             due_later = faustus_ledger_due_later_id();
  uint32                index;

  f_books_init(&books);
  f_buy(&books, FALSE);
  f_check_line(&books.lines[0][0], 2u, due_later, -9000);
  F_CHECK(books.state.total == 9000 && books.state.owed == 9000 && books.state.unset == 9000 && books.state_count == 3u);
  F_CHECK(books.states[0].due == f_day("2027-02-01") && books.states[2].due == f_day("2027-04-01"));

  f_set_aside(&books, 4000);
  F_CHECK(books.state.unset == 5000);
  f_check_part(&books.states[0], 0, 0, 3000, 3000);
  f_check_part(&books.states[1], 0, 0, 3000, 1000);
  f_check_part(&books.states[2], 0, 0, 3000, 0);
  F_CHECK(faustus_order_set_aside_lines(&books.order, &books.state, 5001, f_day("2027-01-20"), books.lines[books.count]) == FF_ORDER_OVER);

  /* 45.00: the 40.00 set aside goes back to the virtual account, 5.00 comes off Due later. */
  F_CHECK(f_pay(&books, 4500) == 3u);
  f_check_line(&books.lines[2][0], 1u, f_id(3u), -4500);
  f_check_line(&books.lines[2][1], 2u, f_id(3u), 4000);
  f_check_line(&books.lines[2][2], 2u, due_later, 500);
  F_CHECK(books.state.paid == 4500 && books.state.owed == 4500 && books.state.unset == 4500);
  f_check_part(&books.states[0], 3000, 0, 0, 0);
  f_check_part(&books.states[1], 1500, 0, 1500, 0);

  /* A return takes the last part first, and what is unset first. */
  F_CHECK(f_return(&books, 2u, 4501) == FF_ORDER_OVER);
  F_CHECK(f_return(&books, 2u, 3500) == FF_NONE);
  F_CHECK(books.state.returned == 3500 && books.state.owed == 1000 && books.state.unset == 1000);
  F_CHECK(books.transactions[3].line_count == 2u);
  f_check_line(&books.lines[3][0], 2u, due_later, 3500);
  f_check_part(&books.states[2], 0, 3000, 0, 0);
  f_check_part(&books.states[1], 1500, 500, 1000, 0);

  accounts[0]                = f_account(1u);
  accounts[1]                = f_account(2u);
  virtual_accounts[0].id     = f_id(3u);
  virtual_accounts[0].closed = FALSE;
  virtual_accounts[1].id     = due_later;
  virtual_accounts[1].closed = FALSE;
  category.id                = f_id(7u);
  category.parent            = nexus_identity_uuid_nil();
  category.income            = FALSE;

  chart.accounts              = accounts;
  chart.virtual_accounts      = virtual_accounts;
  chart.categories            = &category;
  chart.account_count         = 2u;
  chart.virtual_account_count = 2u;
  chart.category_count        = 1u;

  for (index = 0u; index < books.count; index++) {
    F_CHECK(faustus_ledger_transaction_check(&chart, &books.transactions[index], NULL) == FF_NONE);
  }
}

/* Set aside at once: a payment frees it, and money paid back is capped at what was paid. */
static void f_now_test(void) {
  FOrderBooks books;

  f_books_init(&books);
  f_buy(&books, TRUE);
  F_CHECK(books.state.unset == 0);
  f_check_part(&books.states[0], 0, 0, 3000, 3000);

  F_CHECK(f_pay(&books, 3000) == 2u);
  F_CHECK(f_return(&books, 1u, 3001) == FF_ORDER_OVER);
  F_CHECK(f_return(&books, 1u, 2000) == FF_NONE);
  f_check_line(&books.lines[2][0], 1u, f_id(3u), 2000);
  F_CHECK(books.state.returned == 0 && books.state.owed == 6000);
  F_CHECK(f_return(&books, 1u, 1001) == FF_ORDER_OVER);
  F_CHECK(f_return(&books, 2u, 1000) == FF_NONE);
  f_check_line(&books.lines[3][0], 2u, f_id(3u), 1000);
  F_CHECK(books.state.returned == 1000 && books.state.owed == 5000);
}

/* A late fee is a part of its own; void transactions count for nothing. */
static void f_fee_and_void_test(void) {
  FOrderBooks books;

  f_books_init(&books);
  f_buy(&books, FALSE);
  faustus_order_purchase_lines(&books.order, 500, FALSE, nexus_identity_uuid_nil(), f_day("2027-02-05"), books.lines[books.count]);
  (void)f_book(&books, FOE_FEE, 2u, f_day("2027-02-05"));
  F_CHECK(f_state(&books) == FF_NONE);
  F_CHECK(books.state.fees == 500 && books.state.owed == 9500 && books.state.unset == 9500 && books.state_count == 4u);
  F_CHECK(books.states[1].due == f_day("2027-02-05") && books.states[1].amount == 500);

  books.transactions[1].flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_state(&books) == FF_NONE && books.state.owed == 9000 && books.state_count == 3u);

  /* A voided purchase with something else still counting is refused; alone it leaves nothing. */
  books.transactions[0].flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_state(&books) == FF_NONE && books.state.owed == 0 && books.state_count == 0u);
  books.transactions[1].flags = 0u;
  F_CHECK(f_state(&books) == FF_ORDER_OVER);
}

/* Returns come off the agreed parts first, or take the late fee with them when the owner says so. */
static void f_return_fee_test(void) {
  FOrderBooks books;

  f_books_init(&books);
  f_buy(&books, TRUE);
  faustus_order_purchase_lines(&books.order, 500, TRUE, nexus_identity_uuid_nil(), f_day("2027-05-01"), books.lines[books.count]);
  (void)f_book(&books, FOE_FEE, 2u, f_day("2027-05-01"));
  F_CHECK(f_state(&books) == FF_NONE && books.states[3].fee && !books.states[2].fee);

  F_CHECK(f_return(&books, 2u, 1000) == FF_NONE);
  f_check_part(&books.states[2], 0, 1000, 2000, 2000);
  f_check_part(&books.states[3], 0, 0, 500, 500);

  /* The same return, said to cover the fee: the parts due last first, the fee among them. */
  books.entries[2].kind = FOE_RETURN_COVERS_FEES;
  F_CHECK(f_state(&books) == FF_NONE && books.state.covering == 1000);
  f_check_part(&books.states[2], 0, 500, 2500, 2500);
  f_check_part(&books.states[3], 0, 500, 0, 0);

  /*
  Only what passes the agreed parts comes off the fee. The ledger refunds no more than the purchase, so the second
  return is raised by hand past what the agreed parts have left.
  */
  books.entries[2].kind = FOE_RETURN;
  F_CHECK(f_return(&books, 2u, 8000) == FF_NONE);
  books.lines[3][0].amount = 8200;
  books.lines[3][1].amount = -8200;
  F_CHECK(f_state(&books) == FF_NONE);
  f_check_part(&books.states[0], 0, 3000, 0, 0);
  f_check_part(&books.states[3], 0, 200, 300, 300);

  /* One of each: the covering one is dealt first, and the other takes what the parts have left. */
  books.entries[2].kind = FOE_RETURN_COVERS_FEES;
  F_CHECK(f_state(&books) == FF_NONE);
  f_check_part(&books.states[0], 0, 2700, 300, 300);
  f_check_part(&books.states[1], 0, 3000, 0, 0);
  f_check_part(&books.states[2], 0, 3000, 0, 0);
  f_check_part(&books.states[3], 0, 500, 0, 0);
}

/* Voiding a set aside that a payment has used leaves less unset than nothing. */
static void f_void_refused_test(void) {
  FOrderBooks books;

  f_books_init(&books);
  f_buy(&books, FALSE);
  f_set_aside(&books, 9000);
  (void)f_pay(&books, 9000);
  F_CHECK(books.state.owed == 0 && books.state.unset == 0);

  books.transactions[1].flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_state(&books) == FF_ORDER_OVER);

  /* What was paid back to another account keeps the payment it gave back from being made void. */
  f_books_init(&books);
  f_buy(&books, TRUE);
  (void)f_pay(&books, 3000);
  F_CHECK(f_return(&books, 1u, 3000) == FF_NONE);
  books.transactions[1].flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_state(&books) == FF_ORDER_OVER);

  books.transactions[2].flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_state(&books) == FF_NONE && books.state.owed == 9000);
}

/* Only what is unset is a bill. */
static void f_commitments_test(void) {
  FOrderBooks       books;
  FaustusSchedule   schedules[F_PART_CAPACITY];
  FaustusCommitment commitments[F_PART_CAPACITY];
  uint32            count = 0u;

  f_books_init(&books);
  f_buy(&books, FALSE);
  f_set_aside(&books, 4000);
  F_CHECK(faustus_order_commitments(&books.order, books.states, books.state_count, schedules, commitments, 1u, &count) == FF_CAPACITY);
  F_CHECK(count == 2u);
  F_CHECK(faustus_order_commitments(&books.order, books.states, books.state_count, schedules, commitments, F_PART_CAPACITY, &count) == FF_NONE);
  F_CHECK(count == 2u);
  F_CHECK(schedules[0].amount == 2000 && schedules[0].rhythm.start == f_day("2027-03-01") && schedules[1].amount == 3000);
  F_CHECK(commitments[1].schedule == &schedules[1] && commitments[1].since == f_day("2027-04-01"));
  F_CHECK(faustus_schedule_check(&schedules[0]) == FF_NONE);
}

/* The figures skip Due later, and count what an order moves as spending. */
static void f_figures_test(void) {
  NexusDataArena              arena;
  FOrderBooks                 books;
  FaustusRules                rules;
  FaustusPeriod               period;
  FaustusFigures             *figures;
  const FaustusPeriodFigures *result;
  uint32                      index;

  f_books_init(&books);
  f_buy(&books, FALSE);
  f_set_aside(&books, 4000);
  (void)f_pay(&books, 4500);
  F_CHECK(f_return(&books, 2u, 4500) == FF_NONE);

  nexus_memory_bytes_clear(&rules, NEXUS_SIZEOF(rules));
  rules.currency = f_euro();
  period.first   = f_day("2027-01-01");
  period.last    = f_day("2027-02-28");

  nexus_data_arena_initialize(&arena);
  figures = faustus_figures_create(&arena, &rules, period, f_day("2027-02-10"));

  for (index = 0u; index < books.count; index++) {
    F_CHECK(faustus_figures_add(figures, &books.transactions[index]) == FF_NONE);
  }

  result = faustus_figures_get(figures);
  F_CHECK(result->account_count == 1u);
  F_CHECK(nexus_uint128_compare(result->accounts[0].virtual_account, f_id(3u)));
  /* 45.00 was paid, all of it from this virtual account. */
  F_CHECK(result->accounts[0].spent == 4500 && result->accounts[0].moved == 0 && result->accounts[0].before_spending == 0);
  nexus_data_arena_release(&arena);
}

/* Due later is no rule's bucket or receiver, and being below zero is nothing to cover. */
static void f_no_budget_test(void) {
  NexusDataArena        arena;
  FOrderBooks           books;
  FaustusVirtualAccount virtual_accounts[3];

  FaustusChart        chart;
  FaustusRules        rules;
  FaustusBucket       bucket;
  FaustusLayer        layer;
  FaustusLeftoverRule leftover;

  FaustusPeriodFigures   figures;
  FaustusSuggestionBooks suggestion_books;
  FaustusSuggestion      suggestions[8];

  FaustusBalances   *balances;
  FaustusLine        opening[2];
  FaustusTransaction opened;
  uint32             index = 0u;
  uint32             count = 1u;

  virtual_accounts[0].id     = faustus_ledger_unassigned_id();
  virtual_accounts[0].closed = FALSE;
  virtual_accounts[1].id     = f_id(3u);
  virtual_accounts[1].closed = FALSE;
  virtual_accounts[2].id     = faustus_ledger_due_later_id();
  virtual_accounts[2].closed = FALSE;

  nexus_memory_object_clear(chart);
  nexus_memory_object_clear(rules);
  nexus_memory_object_clear(bucket);
  nexus_memory_object_clear(layer);
  layer.id                    = f_id(60u);
  layer.rank                  = 1u;
  bucket.layer                = layer.id;
  bucket.kind                 = FBK_FIXED;
  rules.layers                = &layer;
  rules.layer_count           = 1u;
  chart.virtual_accounts      = virtual_accounts;
  chart.virtual_account_count = 3u;
  rules.currency              = f_euro();
  rules.buckets               = &bucket;
  rules.bucket_count          = 1u;
  bucket.virtual_account      = faustus_ledger_due_later_id();
  F_CHECK(faustus_waterfall_rules_check(&rules, &chart, &index) == FF_SAME_PLACE);

  rules.bucket_count       = 0u;
  rules.leftovers          = &leftover;
  rules.leftover_count     = 1u;
  leftover.virtual_account = f_id(3u);
  leftover.rule            = FL_MOVE;
  leftover.to              = faustus_ledger_due_later_id();
  F_CHECK(faustus_waterfall_rules_check(&rules, &chart, &index) == FF_SAME_PLACE);
  rules.leftover_count = 0u;

  f_books_init(&books);
  f_buy(&books, FALSE);
  opening[0] = faustus_ledger_line_money(f_id(1u), f_id(3u), f_euro(), 20000, f_day("2027-01-01"));
  opening[1] = faustus_ledger_line_other(FAK_OPENING, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), f_euro(), -20000);
  faustus_ledger_transaction_init(&opened, f_id(90u), f_day("2027-01-01"), opening, 2u);

  nexus_data_arena_initialize(&arena);
  balances = faustus_balances_create(&arena, f_day("2027-02-01"));
  F_CHECK(faustus_balances_add(balances, &opened) == FF_NONE);
  F_CHECK(faustus_balances_add(balances, &books.transactions[0]) == FF_NONE);

  nexus_memory_object_clear(figures);
  nexus_memory_object_clear(suggestion_books);
  figures.period.first      = f_day("2027-02-01");
  figures.period.last       = f_day("2027-02-28");
  suggestion_books.chart    = &chart;
  suggestion_books.rules    = &rules;
  suggestion_books.balances = balances;
  suggestion_books.figures  = &figures;
  suggestion_books.today    = f_day("2027-02-01");
  F_CHECK(faustus_suggestion_moves(&suggestion_books, suggestions, 8u, &count) == FF_NONE);
  F_CHECK(count == 0u);
  nexus_data_arena_release(&arena);
}

int main(void) {
  f_parts_check_test();
  f_each_part_test();
  f_now_test();
  f_fee_and_void_test();
  f_return_fee_test();
  f_void_refused_test();
  f_commitments_test();
  f_figures_test();
  f_no_budget_test();

  return 0;
}
