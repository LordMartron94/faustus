#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

#define F_TODAY ((FaustusDay)20000)

/*
One card purchase of EUR 23.50, bought yesterday and not yet debited, in books
with a second counted account, a broker that is not counted and a PayPal account.
*/
typedef struct FShop {
  FaustusAccount        accounts[5];
  FaustusVirtualAccount virtual_accounts[3];
  FaustusChart          chart;

  FaustusLine        lines[3];
  FaustusTransaction purchase;

  FaustusCurrency euro;
  NexusUUID       bank;
  NexusUUID       card;
  NexusUUID       broker; /* not counted */
  NexusUUID       paypal;
  NexusUUID       old; /* counted, closed */
  NexusUUID       unassigned;
  NexusUUID       groceries;
} FShop;

static void f_shop_make(FShop *shop) {
  uint32 index;

  nexus_memory_object_clear(*shop);
  F_CHECK(faustus_money_currency_parse("EUR", &shop->euro));

  shop->bank       = f_id(1);
  shop->card       = f_id(2);
  shop->broker     = f_id(3);
  shop->paypal     = f_id(4);
  shop->old        = f_id(5);
  shop->unassigned = faustus_ledger_unassigned_id();
  shop->groceries  = f_id(6);

  shop->accounts[0].id = shop->bank;
  shop->accounts[1].id = shop->card;
  shop->accounts[2].id = shop->broker;
  shop->accounts[3].id = shop->paypal;
  shop->accounts[4].id = shop->old;

  for (index = 0u; index < 5u; index++) {
    shop->accounts[index].kind    = FAK_MONEY;
    shop->accounts[index].counted = index != 2u;
  }

  shop->accounts[4].closed = TRUE;

  shop->virtual_accounts[0].id = shop->unassigned;
  shop->virtual_accounts[1].id = shop->groceries;

  shop->chart.accounts              = shop->accounts;
  shop->chart.account_count         = 5u;
  shop->chart.virtual_accounts      = shop->virtual_accounts;
  shop->chart.virtual_account_count = 2u;

  shop->lines[0] = faustus_ledger_line_money(shop->card, shop->groceries, shop->euro, -2350, FAUSTUS_DAY_NONE);
  shop->lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), shop->euro, 2350);
  faustus_ledger_transaction_init(&shop->purchase, f_id(100), F_TODAY - 1, shop->lines, 2u);
}

static FaustusFault f_new_check(const FShop *shop) {
  return faustus_ledger_change_check(&shop->chart, NULL, &shop->purchase, F_TODAY, NULL);
}

static void f_still_to_leave_check(void) {
  FShop              shop;
  NexusDataArena     arena;
  FaustusBalances   *balances;
  FaustusLine        opening_lines[2];
  FaustusTransaction opening;
  FaustusAmount      incoming = 1;
  FaustusAmount      outgoing = 1;

  f_shop_make(&shop);
  nexus_data_arena_initialize(&arena);
  balances = faustus_balances_create(&arena, F_TODAY);

  opening_lines[0] = faustus_ledger_line_money(shop.card, shop.unassigned, shop.euro, 10000, F_TODAY - 2);
  opening_lines[1] = faustus_ledger_line_other(FAK_OPENING, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), shop.euro, -10000);
  faustus_ledger_transaction_init(&opening, f_id(101), F_TODAY - 2, opening_lines, 2u);

  F_CHECK(faustus_balances_add(balances, &opening) == FF_NONE);
  F_CHECK(faustus_balances_add(balances, &shop.purchase) == FF_NONE);

  /* It counts for groceries at once, and the account has not changed. */
  F_CHECK(faustus_balances_account(balances, shop.card, shop.euro) == 10000);
  F_CHECK(faustus_balances_virtual(balances, shop.groceries, shop.euro) == -2350);
  faustus_balances_pending(balances, shop.card, shop.euro, &incoming, &outgoing);
  F_CHECK(incoming == 0 && outgoing == -2350);
  F_CHECK(faustus_balances_counted(balances, shop.euro) == 10000 - 2350);

  nexus_data_arena_release(&arena);
}

static void f_via_check(void) {
  FShop shop;

  f_shop_make(&shop);
  shop.purchase.via = shop.paypal;
  F_CHECK(f_new_check(&shop) == FF_NONE);

  /* It went through an account, so it is not one that pays. */
  shop.purchase.via = shop.card;
  F_CHECK(f_new_check(&shop) == FF_VIA_PAYS);

  shop.purchase.via = f_id(99);
  F_CHECK(f_new_check(&shop) == FF_ACCOUNT_UNKNOWN);

  shop.purchase.via = shop.old;
  F_CHECK(f_new_check(&shop) == FF_ACCOUNT_CLOSED);
  /* History stays on a closed account. */
  F_CHECK(faustus_ledger_change_check(&shop.chart, &shop.purchase, &shop.purchase, F_TODAY, NULL) == FF_NONE);
}

static void f_estimate_check(void) {
  FShop              shop;
  FaustusLine        ticked[3];
  FaustusTransaction after;

  f_shop_make(&shop);
  shop.lines[0].flags = FAUSTUS_LINE_ESTIMATED;
  F_CHECK(f_new_check(&shop) == FF_NONE);

  /* Only money still to leave is an estimate. */
  shop.lines[0].moved = F_TODAY;
  F_CHECK(f_new_check(&shop) == FF_ESTIMATE_MISPLACED);
  shop.lines[0].moved = FAUSTUS_DAY_NONE;
  shop.lines[1].flags = FAUSTUS_LINE_ESTIMATED;
  F_CHECK(f_new_check(&shop) == FF_ESTIMATE_MISPLACED);
  shop.lines[1].flags = 0u;

  /* Ticking off says the estimate was right, or has been corrected. */
  F_CHECK(faustus_ledger_moved_mark(&shop.purchase, shop.card, F_TODAY, ticked) == 1u);
  F_CHECK(ticked[0].flags == 0u && ticked[0].moved == F_TODAY);
  after       = shop.purchase;
  after.lines = ticked;
  F_CHECK(faustus_ledger_change_check(&shop.chart, &shop.purchase, &after, F_TODAY, NULL) == FF_NONE);
}

static void f_billed_check(void) {
  FShop              shop;
  FaustusLine        ticked[3];
  FaustusTransaction after;
  FaustusCurrency    dollar;

  f_shop_make(&shop);
  F_CHECK(faustus_money_currency_parse("USD", &dollar));
  shop.lines[0].billed_amount   = -2500;
  shop.lines[0].billed_currency = dollar;
  shop.lines[0].flags           = FAUSTUS_LINE_ESTIMATED;
  F_CHECK(f_new_check(&shop) == FF_NONE);

  /* Another currency than the money's, the same way, and only on money. */
  shop.lines[0].billed_amount = 2500;
  F_CHECK(f_new_check(&shop) == FF_BILLED_MISPLACED);
  shop.lines[0].billed_amount   = -2500;
  shop.lines[0].billed_currency = shop.euro;
  F_CHECK(f_new_check(&shop) == FF_BILLED_MISPLACED);
  shop.lines[0].billed_currency = FAUSTUS_CURRENCY_NONE;
  F_CHECK(f_new_check(&shop) == FF_BILLED_MISPLACED);
  shop.lines[0].billed_currency = dollar;
  shop.lines[1].billed_amount   = 2500;
  shop.lines[1].billed_currency = dollar;
  F_CHECK(f_new_check(&shop) == FF_BILLED_MISPLACED);
  shop.lines[1].billed_amount   = 0;
  shop.lines[1].billed_currency = FAUSTUS_CURRENCY_NONE;

  /* What the bill said stays when the money is ticked off. */
  F_CHECK(faustus_ledger_moved_mark(&shop.purchase, shop.card, F_TODAY, ticked) == 1u);
  F_CHECK(ticked[0].billed_amount == -2500 && ticked[0].billed_currency == dollar);
  after       = shop.purchase;
  after.lines = ticked;
  F_CHECK(faustus_ledger_change_check(&shop.chart, &shop.purchase, &after, F_TODAY, NULL) == FF_NONE);
}

static void f_correct_check(void) {
  FShop       shop;
  FaustusLine lines[3];
  uint32      index;

  f_shop_make(&shop);

  F_CHECK(faustus_ledger_estimate_correct(shop.lines, 2u, 0u, -2411) == FF_NOT_ESTIMATED);

  shop.lines[0].flags = FAUSTUS_LINE_ESTIMATED;
  F_CHECK(faustus_ledger_estimate_correct(shop.lines, 2u, 0u, 0) == FF_AMOUNT_ZERO);
  F_CHECK(shop.lines[0].amount == -2350);

  F_CHECK(faustus_ledger_estimate_correct(shop.lines, 2u, 0u, -2411) == FF_NONE);
  F_CHECK(shop.lines[0].amount == -2411 && shop.lines[1].amount == 2411 && shop.lines[0].flags == 0u);
  F_CHECK(f_new_check(&shop) == FF_NONE);

  /* A split purchase keeps its proportions, to the last cent. */
  lines[0]       = faustus_ledger_line_money(shop.card, shop.groceries, shop.euro, -300, FAUSTUS_DAY_NONE);
  lines[1]       = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), f_id(7), shop.euro, 100);
  lines[2]       = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), f_id(8), shop.euro, 200);
  lines[0].flags = FAUSTUS_LINE_ESTIMATED;
  F_CHECK(faustus_ledger_estimate_correct(lines, 3u, 0u, -100) == FF_NONE);
  F_CHECK(lines[0].amount == -100 && lines[1].amount == 33 && lines[2].amount == 67);

  /* Other currencies are not touched, and a large one stays exact. */
  for (index = 0u; index < 2u; index++) {
    f_shop_make(&shop);
    shop.lines[0].flags  = FAUSTUS_LINE_ESTIMATED;
    shop.lines[0].amount = index == 0u ? -INT64_MAX_VAL : -1;
    shop.lines[1].amount = -shop.lines[0].amount;
    F_CHECK(faustus_ledger_estimate_correct(shop.lines, 2u, 0u, -INT64_MAX_VAL) == FF_NONE);
    F_CHECK(shop.lines[1].amount == INT64_MAX_VAL);
  }
}

static void f_paying_check(void) {
  FShop              shop;
  FaustusLine        lines[3];
  FaustusTransaction after;

  f_shop_make(&shop);

  F_CHECK(faustus_ledger_paying_change(&shop.chart, &shop.purchase, shop.card, shop.bank, &after, lines) == FF_NONE);
  F_CHECK(nexus_uint128_compare(lines[0].account, shop.bank) && nexus_uint128_compare(lines[0].virtual_account, shop.groceries));
  F_CHECK(lines[0].amount == -2350 && lines[0].moved == FAUSTUS_DAY_NONE);
  F_CHECK(faustus_ledger_change_check(&shop.chart, &shop.purchase, &after, F_TODAY, NULL) == FF_NONE);

  /* An account that is not counted keeps no virtual account; a counted one needs one. */
  F_CHECK(faustus_ledger_paying_change(&shop.chart, &shop.purchase, shop.card, shop.broker, &after, lines) == FF_NONE);
  F_CHECK(nexus_identity_uuid_is_nil(lines[0].virtual_account));
  shop.lines[0].account         = shop.broker;
  shop.lines[0].virtual_account = nexus_identity_uuid_nil();
  F_CHECK(faustus_ledger_paying_change(&shop.chart, &shop.purchase, shop.broker, shop.bank, &after, lines) == FF_NONE);
  F_CHECK(nexus_uint128_compare(lines[0].virtual_account, shop.unassigned));

  /* Paid by the account it went through, it went through none. */
  f_shop_make(&shop);
  shop.purchase.via = shop.paypal;
  F_CHECK(faustus_ledger_paying_change(&shop.chart, &shop.purchase, shop.card, shop.paypal, &after, lines) == FF_NONE);
  F_CHECK(nexus_identity_uuid_is_nil(after.via));

  F_CHECK(faustus_ledger_paying_change(&shop.chart, &shop.purchase, shop.card, shop.card, &after, lines) == FF_SAME_PLACE);
  F_CHECK(faustus_ledger_paying_change(&shop.chart, &shop.purchase, shop.bank, shop.card, &after, lines) == FF_ACCOUNT_UNKNOWN);
  F_CHECK(faustus_ledger_paying_change(&shop.chart, &shop.purchase, shop.card, f_id(99), &after, lines) == FF_ACCOUNT_UNKNOWN);

  shop.lines[0].moved = F_TODAY;
  F_CHECK(faustus_ledger_paying_change(&shop.chart, &shop.purchase, shop.card, shop.bank, &after, lines) == FF_MONEY_LEFT);

  /* A transfer on its way is no purchase. */
  f_shop_make(&shop);
  shop.lines[1] = faustus_ledger_line_money(shop.bank, shop.groceries, shop.euro, 2350, FAUSTUS_DAY_NONE);
  F_CHECK(faustus_ledger_paying_change(&shop.chart, &shop.purchase, shop.card, shop.paypal, &after, lines) == FF_NOT_PURCHASE);
}

static void f_apportion_check(void) {
  FaustusPart   parts[3];
  FaustusAmount shares[3];
  uint32        index;

  for (index = 0u; index < 3u; index++) {
    parts[index].id     = f_id((uint8)(3u - index));
    parts[index].weight = 1u;
  }

  /* The cent left over goes to the smallest ID, whatever the order; a negative amount alike. */
  F_CHECK(faustus_money_apportion(100, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == 33 && shares[1] == 33 && shares[2] == 34);
  F_CHECK(faustus_money_apportion(-101, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == -33 && shares[1] == -34 && shares[2] == -34);

  parts[0].weight = 2u;
  F_CHECK(faustus_money_apportion(10, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == 5 && shares[1] == 2 && shares[2] == 3);
}

int main(void) {
  f_apportion_check();
  f_still_to_leave_check();
  f_via_check();
  f_estimate_check();
  f_billed_check();
  f_correct_check();
  f_paying_check();

  return 0;
}
