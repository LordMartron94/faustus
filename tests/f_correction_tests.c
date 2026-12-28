#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

#define F_TODAY ((FaustusDay)20000)
#define F_LINES 8u

/* A counted bank and card, an uncounted broker, and two categories and virtual accounts to spend from. */
typedef struct FHome {
  FaustusCurrency euro;
  NexusUUID       bank;
  NexusUUID       card;
  NexusUUID       broker;

  NexusUUID unassigned;
  NexusUUID groceries;
  NexusUUID household;
  NexusUUID food;
  NexusUUID soap;
} FHome;

/* A transaction with room for its lines, so that a test can hold several. */
typedef struct FEntry {
  FaustusLine        lines[F_LINES];
  FaustusTransaction transaction;
} FEntry;

static void f_home_make(FHome *home) {
  nexus_memory_object_clear(*home);
  F_CHECK(faustus_money_currency_parse("EUR", &home->euro));

  home->bank       = f_id(1);
  home->card       = f_id(2);
  home->broker     = f_id(3);
  home->unassigned = faustus_ledger_unassigned_id();
  home->groceries  = f_id(4);
  home->household  = f_id(5);
  home->food       = f_id(6);
  home->soap       = f_id(7);
}

/* A purchase from one account under one virtual account and category. */
static void f_purchase_make(const FHome *home, FEntry *entry, NexusUUID id, NexusUUID account, FaustusAmount amount, FaustusDay day) {
  entry->lines[0] = faustus_ledger_line_money(account, home->groceries, home->euro, -amount, day);
  entry->lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), home->food, home->euro, amount);
  faustus_ledger_transaction_init(&entry->transaction, id, day, entry->lines, 2u);
}

static void f_duplicate_check(void) {
  FHome  home;
  FEntry first;
  FEntry second;

  f_home_make(&home);
  f_purchase_make(&home, &first, f_id(100), home.bank, 2350, F_TODAY - 3);
  f_purchase_make(&home, &second, f_id(101), home.bank, 2350, F_TODAY);

  /* The same account and amount, at most three days apart. */
  F_CHECK(faustus_ledger_duplicate_check(&first.transaction, &second.transaction));
  F_CHECK(faustus_ledger_duplicate_check(&second.transaction, &first.transaction));

  first.transaction.day = F_TODAY - 4;
  F_CHECK(!faustus_ledger_duplicate_check(&first.transaction, &second.transaction));

  f_purchase_make(&home, &first, f_id(100), home.card, 2350, F_TODAY);
  F_CHECK(!faustus_ledger_duplicate_check(&first.transaction, &second.transaction));

  f_purchase_make(&home, &first, f_id(100), home.bank, 2351, F_TODAY);
  F_CHECK(!faustus_ledger_duplicate_check(&first.transaction, &second.transaction));

  /* A void one counts for nothing, and a transaction is no duplicate of itself. */
  f_purchase_make(&home, &first, f_id(100), home.bank, 2350, F_TODAY);
  first.transaction.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(!faustus_ledger_duplicate_check(&first.transaction, &second.transaction));
  F_CHECK(!faustus_ledger_duplicate_check(&second.transaction, &second.transaction));

  /* A move leaves the account as it was, so two alike are not the account's amount entered twice. */
  first.lines[0]          = faustus_ledger_line_money(home.bank, home.groceries, home.euro, -500, F_TODAY);
  first.lines[1]          = faustus_ledger_line_money(home.bank, home.household, home.euro, 500, F_TODAY);
  second.lines[0]         = first.lines[0];
  second.lines[1]         = first.lines[1];
  first.transaction.flags = 0u;
  F_CHECK(!faustus_ledger_duplicate_check(&first.transaction, &second.transaction));
}

static void f_refund_make(const FHome *home, FEntry *entry, NexusUUID id, NexusUUID purchase, FaustusAmount amount) {
  entry->lines[0] = faustus_ledger_line_money(home->bank, home->groceries, home->euro, amount, F_TODAY);
  entry->lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), home->food, home->euro, -amount);
  faustus_ledger_transaction_init(&entry->transaction, id, F_TODAY, entry->lines, 2u);
  entry->transaction.refunds = purchase;
}

static void f_void_and_edit_check(void) {
  FHome              home;
  FEntry             purchase;
  FEntry             refund;
  FaustusTransaction linked[1];

  f_home_make(&home);
  f_purchase_make(&home, &purchase, f_id(100), home.bank, 2350, F_TODAY);
  f_refund_make(&home, &refund, f_id(101), f_id(100), 500);

  F_CHECK(faustus_ledger_void_check(&purchase.transaction, NULL, 0u) == FF_NONE);
  F_CHECK(faustus_ledger_edit_check(&purchase.transaction, NULL, 0u) == FF_NONE);

  /* What a refund returns money of stands while the refund counts. */
  linked[0] = refund.transaction;
  F_CHECK(faustus_ledger_void_check(&purchase.transaction, linked, 1u) == FF_REFUNDED);
  F_CHECK(faustus_ledger_edit_check(&purchase.transaction, linked, 1u) == FF_REFUNDED);

  linked[0].flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(faustus_ledger_void_check(&purchase.transaction, linked, 1u) == FF_NONE);

  /* A refund may be voided; rewritten it could return more than was paid. */
  F_CHECK(faustus_ledger_void_check(&refund.transaction, NULL, 0u) == FF_NONE);
  F_CHECK(faustus_ledger_edit_check(&refund.transaction, NULL, 0u) == FF_REFUND_FIXED);

  purchase.transaction.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(faustus_ledger_void_check(&purchase.transaction, NULL, 0u) == FF_VOID_FINAL);
  F_CHECK(faustus_ledger_edit_check(&purchase.transaction, NULL, 0u) == FF_VOID_FINAL);
}

static void f_apportion_check(void) {
  FaustusPart   parts[3];
  FaustusAmount shares[3];

  parts[0].id     = f_id(3);
  parts[1].id     = f_id(2);
  parts[2].id     = f_id(1);
  parts[0].weight = 1u;
  parts[1].weight = 1u;
  parts[2].weight = 1u;

  /* The units left over go to the smallest IDs when the fractions are equal. */
  F_CHECK(faustus_money_apportion(101, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == 33 && shares[1] == 34 && shares[2] == 34);
  F_CHECK(faustus_money_apportion(-101, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == -33 && shares[1] == -34 && shares[2] == -34);

  /* The largest fraction first: 66.62 and 33.38. */
  parts[0].weight = 1000u;
  parts[1].weight = 501u;
  F_CHECK(faustus_money_apportion(100, parts, 2u, shares) == FF_NONE);
  F_CHECK(shares[0] == 67 && shares[1] == 33);

  /* Exact at the edge of 64 bits. */
  parts[0].weight = UINT64_MAX_VAL - 1u;
  parts[1].weight = 1u;
  F_CHECK(faustus_money_apportion(INT64_MIN_VAL, parts, 2u, shares) == FF_NONE);
  /* 2^63 (2^64 - 2) / (2^64 - 1) leaves a fraction just below a half, the other part one just above: it gets the unit. */
  F_CHECK(shares[0] == INT64_MIN_VAL + 1 && shares[1] == -1);
}

static FaustusAccount f_account(NexusUUID id, boolean is_counted) {
  FaustusAccount account;

  nexus_memory_object_clear(account);
  account.id      = id;
  account.kind    = FAK_MONEY;
  account.counted = is_counted;

  return account;
}

/* Summary: the amount on a line of this account kind with this virtual account or category, 0 without one. */
static FaustusAmount f_amount(const FEntry *entry, FaustusAccountKind kind, NexusUUID name) {
  FaustusAmount amount = 0;
  uint32        index;

  for (index = 0u; index < entry->transaction.line_count; index++) {
    const FaustusLine *line = &entry->lines[index];
    NexusUUID          has  = kind == FAK_MONEY ? line->virtual_account : line->category;

    if (line->account_kind == kind && nexus_uint128_compare(has, name)) {
      amount += line->amount;
    }
  }

  return amount;
}

static FaustusFault f_refund(const FEntry *purchase, const FaustusTransaction *linked, uint32 linked_count, const FaustusAccount *account,
                             FaustusAmount amount, FEntry *out_entry) {
  uint32       count = 0u;
  FaustusFault fault =
      faustus_ledger_refund_lines(&purchase->transaction, linked, linked_count, account, amount, F_TODAY, out_entry->lines, F_LINES, &count);

  if (fault == FF_NONE) {
    faustus_ledger_transaction_init(&out_entry->transaction, f_id(110), F_TODAY, out_entry->lines, count);
    out_entry->transaction.refunds = purchase->transaction.id;
  }

  return fault;
}

/* Groceries EUR 10.00 and household EUR 5.01 in one purchase, as food and soap. */
static void f_split_make(const FHome *home, FEntry *entry) {
  entry->lines[0] = faustus_ledger_line_money(home->bank, home->groceries, home->euro, -1000, F_TODAY);
  entry->lines[1] = faustus_ledger_line_money(home->bank, home->household, home->euro, -501, F_TODAY);
  entry->lines[2] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), home->food, home->euro, 1000);
  entry->lines[3] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), home->soap, home->euro, 501);
  faustus_ledger_transaction_init(&entry->transaction, f_id(100), F_TODAY, entry->lines, 4u);
}

static void f_refund_check(void) {
  FHome              home;
  FEntry             purchase;
  FEntry             first;
  FEntry             second;
  FaustusTransaction linked[1];
  FaustusAccount     bank;
  FaustusAccount     broker;
  uint32             count = 0u;

  f_home_make(&home);
  bank   = f_account(home.bank, TRUE);
  broker = f_account(home.broker, FALSE);
  f_split_make(&home, &purchase);

  /* Back to where it was spent from, in proportion, and adding up. */
  F_CHECK(f_refund(&purchase, NULL, 0u, &bank, 100, &first) == FF_NONE);
  F_CHECK(first.transaction.line_count == 4u);
  F_CHECK(f_amount(&first, FAK_MONEY, home.groceries) == 67 && f_amount(&first, FAK_MONEY, home.household) == 33);
  F_CHECK(f_amount(&first, FAK_OUTSIDE, home.food) == -67 && f_amount(&first, FAK_OUTSIDE, home.soap) == -33);

  /* A second one gets what is left of each, so that all of it back is exactly what was paid. */
  linked[0] = first.transaction;
  F_CHECK(f_refund(&purchase, linked, 1u, &bank, 1401, &second) == FF_NONE);
  F_CHECK(f_amount(&second, FAK_MONEY, home.groceries) == 933 && f_amount(&second, FAK_MONEY, home.household) == 468);
  F_CHECK(f_amount(&second, FAK_OUTSIDE, home.food) == -933 && f_amount(&second, FAK_OUTSIDE, home.soap) == -468);
  F_CHECK(f_refund(&purchase, linked, 1u, &bank, 1402, &second) == FF_REFUND_OVER);

  /* A void refund returned nothing. */
  linked[0].flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_refund(&purchase, linked, 1u, &bank, 1501, &second) == FF_NONE);

  /* An account that is not counted gets it in one line. */
  F_CHECK(f_refund(&purchase, NULL, 0u, &broker, 100, &second) == FF_NONE);
  F_CHECK(second.transaction.line_count == 3u && f_amount(&second, FAK_MONEY, nexus_identity_uuid_nil()) == 100);

  F_CHECK(faustus_ledger_refund_lines(&purchase.transaction, NULL, 0u, &bank, 100, F_TODAY, first.lines, 3u, &count) == FF_CAPACITY);
  F_CHECK(count == 4u);

  /* What was paid without a virtual account comes back to Unassigned. */
  f_purchase_make(&home, &purchase, f_id(100), home.broker, 2350, F_TODAY);
  purchase.lines[0].virtual_account = nexus_identity_uuid_nil();
  F_CHECK(f_refund(&purchase, NULL, 0u, &bank, 2350, &second) == FF_NONE);
  F_CHECK(f_amount(&second, FAK_MONEY, home.unassigned) == 2350);

  F_CHECK(f_refund(&second, NULL, 0u, &bank, 1, &first) == FF_NOT_PURCHASE);
  purchase.transaction.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(f_refund(&purchase, NULL, 0u, &bank, 1, &first) == FF_VOID_FINAL);

  /* Nothing is refunded of an amount that is still a guess. */
  f_split_make(&home, &purchase);
  purchase.lines[0].moved = FAUSTUS_DAY_NONE;
  purchase.lines[0].flags = FAUSTUS_LINE_ESTIMATED;
  F_CHECK(f_refund(&purchase, NULL, 0u, &bank, 1, &first) == FF_STILL_ESTIMATED);

  /* Sums past 64 bits are refused, not wrapped. */
  f_split_make(&home, &purchase);
  purchase.lines[0].amount = -INT64_MAX_VAL;
  purchase.lines[1].amount = -INT64_MAX_VAL;
  purchase.lines[2].amount = INT64_MAX_VAL;
  purchase.lines[3].amount = INT64_MAX_VAL;
  F_CHECK(f_refund(&purchase, NULL, 0u, &bank, 1, &first) == FF_OVERFLOW);
  f_purchase_make(&home, &purchase, f_id(100), home.bank, 2350, F_TODAY);

  /* Money moved between own accounts was not spent. */
  purchase.lines[1]          = faustus_ledger_line_money(home.card, home.groceries, home.euro, 2350, F_TODAY);
  purchase.transaction.flags = 0u;
  F_CHECK(f_refund(&purchase, NULL, 0u, &bank, 1, &first) == FF_NOT_PURCHASE);
}

/* What the stored books must keep about the links between transactions. */
static void f_links_check(void) {
  FHome              home;
  FEntry             purchase;
  FEntry             first;
  FEntry             second;
  FaustusTransaction linked[2];

  f_home_make(&home);
  f_purchase_make(&home, &purchase, f_id(100), home.bank, 2350, F_TODAY);
  F_CHECK(faustus_ledger_links_check(&purchase.transaction, NULL, 0u) == FF_NONE);

  f_refund_make(&home, &first, f_id(101), f_id(100), 2000);
  f_refund_make(&home, &second, f_id(102), f_id(100), 350);
  linked[0] = purchase.transaction;
  linked[1] = second.transaction;
  F_CHECK(faustus_ledger_links_check(&first.transaction, linked, 2u) == FF_NONE);
  F_CHECK(faustus_ledger_links_check(&first.transaction, NULL, 0u) == FF_NOT_PURCHASE);

  /* Nothing is returned before it was bought. */
  first.transaction.day = linked[0].day - 1;
  F_CHECK(faustus_ledger_links_check(&first.transaction, linked, 2u) == FF_REFUND_EARLY);
  first.transaction.day = linked[0].day;

  linked[0].flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(faustus_ledger_links_check(&first.transaction, linked, 2u) == FF_VOID_FINAL);

  linked[0].flags = 0u;
  f_refund_make(&home, &second, f_id(102), f_id(100), 351);
  linked[1] = second.transaction;
  F_CHECK(faustus_ledger_links_check(&first.transaction, linked, 2u) == FF_REFUND_OVER);

  /* A correction stands for a transaction that is void, and only one does. */
  first.transaction.refunds  = nexus_identity_uuid_nil();
  first.transaction.corrects = f_id(100);
  F_CHECK(faustus_ledger_links_check(&first.transaction, linked, 1u) == FF_CORRECTS_LIVE);
  linked[0].flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(faustus_ledger_links_check(&first.transaction, linked, 1u) == FF_NONE);
  linked[1].refunds  = nexus_identity_uuid_nil();
  linked[1].corrects = f_id(100);
  F_CHECK(faustus_ledger_links_check(&first.transaction, linked, 2u) == FF_CORRECTS_LIVE);
  F_CHECK(faustus_ledger_links_check(&first.transaction, NULL, 0u) == FF_CORRECTS_LIVE);
}

int main(void) {
  f_duplicate_check();
  f_void_and_edit_check();
  f_apportion_check();
  f_refund_check();
  f_links_check();

  return 0;
}
