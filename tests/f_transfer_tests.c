/* Money moving between the owner's own accounts and virtual accounts. */
#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

#define F_TODAY    ((FaustusDay)20000)
#define F_ACCOUNTS 4u
#define F_VIRTUALS 4u
#define F_LINES    16u

/* Two counted accounts and one that is not, and a closed one; Unassigned, Holiday, Groceries and a closed virtual account. */
typedef struct FHome {
  NexusDataArena        arena;
  FaustusAccount        accounts[F_ACCOUNTS];
  FaustusVirtualAccount virtual_accounts[F_VIRTUALS];
  FaustusChart          chart;
  FaustusBalances      *balances;
  FaustusLine           lines[F_LINES];
  uint32                count;

  FaustusCurrency euro;
  FaustusCurrency dollar;

  NexusUUID current;
  NexusUUID savings;
  NexusUUID broker; /* not counted */
  NexusUUID old;    /* closed */

  NexusUUID unassigned;
  NexusUUID holiday;
  NexusUUID groceries;
  NexusUUID gone; /* closed */
} FHome;

static void f_home_make(FHome *home) {
  nexus_memory_object_clear(*home);
  nexus_data_arena_initialize(&home->arena);
  F_CHECK(faustus_money_currency_parse("EUR", &home->euro));
  F_CHECK(faustus_money_currency_parse("USD", &home->dollar));

  home->current    = f_id(1);
  home->savings    = f_id(2);
  home->broker     = f_id(3);
  home->old        = f_id(4);
  home->unassigned = faustus_ledger_unassigned_id();
  home->holiday    = f_id(5);
  home->groceries  = f_id(6);
  home->gone       = f_id(7);

  home->accounts[0].id      = home->current;
  home->accounts[0].counted = TRUE;
  home->accounts[1].id      = home->savings;
  home->accounts[1].counted = TRUE;
  home->accounts[2].id      = home->broker;
  home->accounts[3].id      = home->old;
  home->accounts[3].counted = TRUE;
  home->accounts[3].closed  = TRUE;

  home->virtual_accounts[0].id     = home->unassigned;
  home->virtual_accounts[1].id     = home->holiday;
  home->virtual_accounts[2].id     = home->groceries;
  home->virtual_accounts[3].id     = home->gone;
  home->virtual_accounts[3].closed = TRUE;

  home->chart.accounts              = home->accounts;
  home->chart.account_count         = F_ACCOUNTS;
  home->chart.virtual_accounts      = home->virtual_accounts;
  home->chart.virtual_account_count = F_VIRTUALS;

  home->balances = faustus_balances_create(&home->arena, F_TODAY);
}

/* Money that was already there, on a counted account under a virtual account. */
static void f_home_hold(FHome *home, NexusUUID account, NexusUUID virtual_account, FaustusCurrency currency, FaustusAmount amount) {
  FaustusLine        lines[2];
  FaustusTransaction opening;

  lines[0] = faustus_ledger_line_money(account, virtual_account, currency, amount, F_TODAY);
  lines[1] = faustus_ledger_line_other(FAK_OPENING, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), currency, -amount);
  faustus_ledger_transaction_init(&opening, f_id(100), F_TODAY, lines, 2u);
  F_CHECK(faustus_balances_add(home->balances, &opening) == FF_NONE);
}

/* The line the builder made for this account and virtual account, in this currency, is for this amount; 0: there is none. */
static boolean f_home_line(const FHome *home, NexusUUID account, NexusUUID virtual_account, FaustusAmount amount) {
  FaustusAmount found = 0;
  uint32        index;

  for (index = 0u; index < home->count; index++) {
    const FaustusLine *line = &home->lines[index];

    /* A move's two lines on one account are apart by their virtual account. */
    if (nexus_uint128_compare(line->account, account) && nexus_uint128_compare(line->virtual_account, virtual_account)) {
      found += line->amount;
    }
  }

  return found == amount;
}

/* What the builder made keeps the ledger's rules as it stands, and can be counted. */
static void f_home_apply(FHome *home) {
  FaustusTransaction made;

  faustus_ledger_transaction_init(&made, f_id(101), F_TODAY, home->lines, home->count);
  F_CHECK(faustus_ledger_change_check(&home->chart, NULL, &made, F_TODAY, NULL) == FF_NONE);
  F_CHECK(faustus_balances_add(home->balances, &made) == FF_NONE);
}

static FaustusFault f_home_move(FHome *home, NexusUUID from, NexusUUID into, FaustusAmount amount, uint32 capacity) {
  return faustus_ledger_move_lines(&home->chart, home->balances, from, into, amount, home->euro, F_TODAY, home->lines, capacity, &home->count);
}

static void f_move_check(void) {
  FHome               home;
  FaustusBalanceEntry entry;
  uint32              cursor = 0u;
  uint32              seen   = 0u;

  f_home_make(&home);
  f_home_hold(&home, home.current, home.holiday, home.euro, 50);
  f_home_hold(&home, home.current, home.unassigned, home.euro, 100);
  f_home_hold(&home, home.savings, home.holiday, home.euro, 200);
  f_home_hold(&home, home.old, home.holiday, home.euro, 900);
  f_home_hold(&home, home.savings, home.holiday, home.dollar, 1000);

  F_CHECK(faustus_balances_share(home.balances, home.savings, home.holiday, home.euro) == 200);

  for (;;) {
    if (!faustus_balances_next(home.balances, &cursor, &entry)) {
      break;
    }

    seen++;
    F_CHECK(entry.account_kind == FAK_MONEY && entry.pending == 0 && entry.moved != 0);
  }

  F_CHECK(seen == 5u);

  /* Takes first from where most of the source is, and never from a closed account. */
  F_CHECK(f_home_move(&home, home.holiday, home.groceries, 220, F_LINES) == FF_NONE);
  F_CHECK(home.count == 4u);
  F_CHECK(f_home_line(&home, home.savings, home.holiday, -200) && f_home_line(&home, home.savings, home.groceries, 200));
  F_CHECK(f_home_line(&home, home.current, home.holiday, -20) && f_home_line(&home, home.current, home.groceries, 20));

  /* What is not covered stands on the account with the most money, where the source goes below zero. */
  F_CHECK(f_home_move(&home, home.holiday, home.groceries, 300, F_LINES) == FF_NONE);
  F_CHECK(home.count == 4u);
  F_CHECK(f_home_line(&home, home.savings, home.groceries, 250) && f_home_line(&home, home.current, home.groceries, 50));
  f_home_apply(&home);
  F_CHECK(faustus_balances_share(home.balances, home.savings, home.holiday, home.euro) == -50);
  F_CHECK(faustus_balances_account(home.balances, home.savings, home.euro) == 200);
  F_CHECK(faustus_balances_virtual(home.balances, home.groceries, home.euro) == 300);

  /* Too little room is answered with what is needed. */
  F_CHECK(f_home_move(&home, home.groceries, home.holiday, 300, 2u) == FF_CAPACITY && home.count == 4u);
  F_CHECK(f_home_move(&home, home.groceries, home.groceries, 1, F_LINES) == FF_SAME_PLACE);

  nexus_data_arena_release(&home.arena);

  /* Nothing to stand on: no open counted account holds the currency. */
  f_home_make(&home);
  home.accounts[0].currencies     = &home.dollar;
  home.accounts[0].currency_count = 1u;
  home.accounts[1].currencies     = &home.dollar;
  home.accounts[1].currency_count = 1u;
  F_CHECK(f_home_move(&home, home.holiday, home.groceries, 1, F_LINES) == FF_NO_MONEY_ACCOUNT);
  nexus_data_arena_release(&home.arena);
}

static FaustusFault f_home_transfer(FHome *home, NexusUUID from, NexusUUID into, NexusUUID virtual_account, FaustusAmount amount, uint32 capacity) {
  return faustus_ledger_transfer_lines(&home->chart, home->balances, from, into, virtual_account, amount, home->euro, F_TODAY, FAUSTUS_DAY_NONE,
                                       home->lines, capacity, &home->count);
}

static void f_transfer_check(void) {
  FHome     home;
  NexusUUID any = nexus_identity_uuid_nil();

  f_home_make(&home);
  f_home_hold(&home, home.current, home.holiday, home.euro, 50);
  f_home_hold(&home, home.current, home.unassigned, home.euro, 100);
  f_home_hold(&home, home.current, home.gone, home.euro, 500);

  /* Between counted accounts the money keeps what it is for: the largest share of the source first, a closed one never. */
  F_CHECK(f_home_transfer(&home, home.current, home.savings, any, 120, F_LINES) == FF_NONE);
  F_CHECK(home.count == 4u);
  F_CHECK(f_home_line(&home, home.current, home.unassigned, -100) && f_home_line(&home, home.savings, home.unassigned, 100));
  F_CHECK(f_home_line(&home, home.current, home.holiday, -20) && f_home_line(&home, home.savings, home.holiday, 20));

  /* What they do not cover is Unassigned's. */
  F_CHECK(f_home_transfer(&home, home.current, home.savings, any, 200, F_LINES) == FF_NONE);
  F_CHECK(home.count == 4u);
  F_CHECK(f_home_line(&home, home.current, home.unassigned, -150) && f_home_line(&home, home.savings, home.holiday, 50));

  /* Each side has its own day: money in transit has left one and not reached the other. */
  F_CHECK(home.lines[0].moved == F_TODAY && home.lines[1].moved == FAUSTUS_DAY_NONE);
  f_home_apply(&home);
  F_CHECK(faustus_balances_account(home.balances, home.current, home.euro) == 450);
  F_CHECK(faustus_balances_account(home.balances, home.savings, home.euro) == 0);
  F_CHECK(faustus_balances_virtual(home.balances, home.holiday, home.euro) == 50);
  F_CHECK(faustus_balances_counted(home.balances, home.euro) == 650);

  /* A named virtual account is the one, however little it holds there. */
  F_CHECK(f_home_transfer(&home, home.current, home.savings, home.groceries, 30, F_LINES) == FF_NONE);
  F_CHECK(home.count == 2u && f_home_line(&home, home.current, home.groceries, -30) && f_home_line(&home, home.savings, home.groceries, 30));

  /* Out of the counted accounts, and into them again: there it arrives in Unassigned unless named. */
  F_CHECK(f_home_transfer(&home, home.current, home.broker, home.holiday, 30, F_LINES) == FF_NONE);
  F_CHECK(home.count == 2u && f_home_line(&home, home.current, home.holiday, -30) && f_home_line(&home, home.broker, any, 30));
  f_home_apply(&home);
  F_CHECK(f_home_transfer(&home, home.broker, home.savings, any, 10, F_LINES) == FF_NONE);
  F_CHECK(home.count == 2u && f_home_line(&home, home.broker, any, -10) && f_home_line(&home, home.savings, home.unassigned, 10));
  f_home_apply(&home);

  F_CHECK(f_home_transfer(&home, home.current, home.current, any, 1, F_LINES) == FF_SAME_PLACE);
  F_CHECK(f_home_transfer(&home, home.current, f_id(99), any, 1, F_LINES) == FF_ACCOUNT_UNKNOWN);
  F_CHECK(f_home_transfer(&home, home.current, home.savings, home.holiday, 1, 1u) == FF_CAPACITY && home.count == 2u);
  nexus_data_arena_release(&home.arena);
}

static FaustusFault f_home_again(FHome *home, const FaustusTransaction *before, NexusUUID from, NexusUUID into, FaustusAmount amount,
                                 uint32 capacity) {
  return faustus_ledger_transfer_again(&home->chart, before, from, into, amount, home->euro, F_TODAY, F_TODAY, home->lines, capacity, &home->count);
}

/* A transfer made again, for a correction, keeps what the money was for. */
static void f_again_check(void) {
  FHome              home;
  FaustusLine        lines[F_LINES];
  FaustusTransaction before;
  NexusUUID          any = nexus_identity_uuid_nil();

  f_home_make(&home);
  f_home_hold(&home, home.current, home.unassigned, home.euro, 600);
  f_home_hold(&home, home.current, home.holiday, home.euro, 400);
  F_CHECK(f_home_transfer(&home, home.current, home.savings, any, 1000, F_LINES) == FF_NONE && home.count == 4u);
  nexus_memory_bytes_copy(home.lines, lines, home.count * NEXUS_SIZEOF(*lines));
  faustus_ledger_transaction_init(&before, f_id(103), F_TODAY, lines, home.count);

  /* Whatever the accounts hold by now, the same amount is split as it was. */
  f_home_hold(&home, home.current, home.groceries, home.euro, 5000);
  F_CHECK(f_home_again(&home, &before, home.current, home.savings, 1000, F_LINES) == FF_NONE && home.count == 4u);
  F_CHECK(f_home_line(&home, home.current, home.unassigned, -600) && f_home_line(&home, home.savings, home.unassigned, 600));
  F_CHECK(f_home_line(&home, home.current, home.holiday, -400) && f_home_line(&home, home.savings, home.holiday, 400));

  /* Another amount is split in the same proportion. */
  F_CHECK(f_home_again(&home, &before, home.current, home.savings, 500, F_LINES) == FF_NONE && home.count == 4u);
  F_CHECK(f_home_line(&home, home.current, home.unassigned, -300) && f_home_line(&home, home.current, home.holiday, -200));
  f_home_apply(&home);

  /* To an account that is not counted it arrives in one line. */
  F_CHECK(f_home_again(&home, &before, home.current, home.broker, 1000, F_LINES) == FF_NONE && home.count == 3u);
  F_CHECK(f_home_line(&home, home.current, home.holiday, -400) && f_home_line(&home, home.broker, any, 1000));
  F_CHECK(f_home_again(&home, &before, home.current, home.savings, 1000, 3u) == FF_CAPACITY && home.count == 4u);

  /* Nothing to keep: another account pays, so what it is for is chosen anew. */
  F_CHECK(f_home_again(&home, &before, home.broker, home.current, 1000, F_LINES) == FF_NONE && home.count == 0u);
  F_CHECK(f_home_again(&home, &before, home.current, home.current, 1, F_LINES) == FF_SAME_PLACE);
  F_CHECK(f_home_again(&home, &before, home.current, f_id(99), 1, F_LINES) == FF_ACCOUNT_UNKNOWN);
  nexus_data_arena_release(&home.arena);
}

static void f_exchange_check(void) {
  FHome        home;
  FaustusFault fault;

  f_home_make(&home);
  f_home_hold(&home, home.current, home.unassigned, home.euro, 100);

  /* EUR 1.00 for USD 1.10, on one account: two lines of the world's exchange make each currency add up. */
  fault = faustus_ledger_exchange_lines(&home.chart, home.current, home.current, nexus_identity_uuid_nil(), 100, home.euro, 110, home.dollar, F_TODAY,
                                        F_TODAY, home.lines);
  F_CHECK(fault == FF_NONE);
  home.count = FAUSTUS_EXCHANGE_LINES;
  F_CHECK(home.lines[0].currency == home.euro && home.lines[0].amount == -100);
  F_CHECK(home.lines[1].currency == home.dollar && home.lines[1].amount == 110);
  F_CHECK(nexus_uint128_compare(home.lines[1].virtual_account, home.unassigned));
  F_CHECK(home.lines[2].account_kind == FAK_EXCHANGE && home.lines[2].amount == 100);
  F_CHECK(home.lines[3].account_kind == FAK_EXCHANGE && home.lines[3].amount == -110);
  f_home_apply(&home);
  F_CHECK(faustus_balances_virtual(home.balances, home.unassigned, home.euro) == 0);
  F_CHECK(faustus_balances_virtual(home.balances, home.unassigned, home.dollar) == 110);
  F_CHECK(faustus_balances_account(home.balances, home.current, home.dollar) == 110);

  /* Only a counted side names what the money is for. */
  fault = faustus_ledger_exchange_lines(&home.chart, home.current, home.broker, home.holiday, 50, home.dollar, 40, home.euro, F_TODAY,
                                        FAUSTUS_DAY_NONE, home.lines);
  F_CHECK(fault == FF_NONE);
  F_CHECK(nexus_uint128_compare(home.lines[0].virtual_account, home.holiday) && nexus_identity_uuid_is_nil(home.lines[1].virtual_account));
  F_CHECK(home.lines[1].moved == FAUSTUS_DAY_NONE);
  F_CHECK(faustus_ledger_exchange_lines(&home.chart, home.current, f_id(99), home.holiday, 1, home.euro, 1, home.dollar, F_TODAY, F_TODAY,
                                        home.lines) == FF_ACCOUNT_UNKNOWN);
  nexus_data_arena_release(&home.arena);
}

static void f_arrival_check(void) {
  FHome              home;
  FaustusTransaction transit;
  FaustusLine        marked[F_LINES];

  f_home_make(&home);
  F_CHECK(f_home_transfer(&home, home.current, home.savings, home.holiday, 30, F_LINES) == FF_NONE);
  faustus_ledger_transaction_init(&transit, f_id(102), F_TODAY, home.lines, home.count);

  /* Only the side still to happen is ticked off, on the account named or on any. */
  F_CHECK(faustus_ledger_moved_mark(&transit, home.current, F_TODAY, marked) == 0u);
  F_CHECK(faustus_ledger_moved_mark(&transit, home.savings, F_TODAY, marked) == 1u);
  F_CHECK(marked[0].moved == F_TODAY && marked[1].moved == F_TODAY);
  F_CHECK(faustus_ledger_moved_mark(&transit, nexus_identity_uuid_nil(), F_TODAY, marked) == 1u);

  transit.flags = FAUSTUS_TRANSACTION_VOID;
  F_CHECK(faustus_ledger_moved_mark(&transit, nexus_identity_uuid_nil(), F_TODAY, marked) == 0u);
  nexus_data_arena_release(&home.arena);
}

int main(void) {
  f_move_check();
  f_transfer_check();
  f_again_check();
  f_exchange_check();
  f_arrival_check();

  return 0;
}
