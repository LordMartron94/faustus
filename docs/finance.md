# Finance rules: how a caller uses them

How a caller uses Faustus's finance API. The declarations are in
[faustus.h](../faustus.h). The caller in every example is the Sovereign finance
module, which adapts Faustus to the Sovereign host: it keeps the records, takes
the operations and draws the screens.

The ledger is shown in full below. The later parts are shown in outline, and
`faustus.h` says what each function takes and returns. All of them are built. A
rule of theirs never needs a field of its own on a transaction or a line.

## Who owns what

Faustus keeps no records and no state of its own. It takes plain structs, and
writes its answers into memory the caller owns. The one thing with a lifetime is
an accumulator, such as `FaustusBalances`, which lives in the caller's arena.

| The module keeps | Faustus gets |
|---|---|
| Parties, names, categories' names and suggestions, account details, bank references, notes | nothing |
| Money accounts, holdings, debts | a `FaustusAccount` each |
| Virtual accounts, categories | a `FaustusVirtualAccount`, a `FaustusCategory` each |
| Transactions and their lines | `FaustusTransaction`, filled from its rows |
| Balance checks | a `FaustusCheck` each: the account, the currency and the day |
| Rules, targets, schedules, terms, valuations | the matching struct |

The module stores each field of a `FaustusLine` and a `FaustusTransaction` and
nothing derived from them: no balance, no kind of transaction, no "pending".

Money is a whole number of the currency's smallest unit (`FaustusAmount`, an
`int64`). Nothing is a float. The module turns the operations' decimal strings
and date texts into numbers, and UUID texts into `NexusUUID`, with Nexus:
`nexus_strings_decimal_parse` at the scale of
`faustus_money_currency_digits`, `nexus_time_date_parse` followed by
`nexus_time_date_to_days` (a `FaustusDay` is that number), and
`nexus_identity_uuid_parse`.

A positive amount means the account gets more. An expense takes from a money
account (negative) and adds to the outside world (positive), so the lines of a
transaction add up to zero in each currency.

## The module's chart

At `load`, the module describes what exists:

```c
FaustusChart chart;

chart.accounts              = module_accounts;  /* money, holdings, debts */
chart.account_count         = module_account_count;
chart.virtual_accounts      = module_virtual_accounts; /* Unassigned included */
chart.virtual_account_count = module_virtual_account_count;
chart.categories            = module_categories;
chart.category_count        = module_category_count;
```

Categories form a tree: each names its `parent`, nil at the top. Before writing
one, the module puts it in the chart and calls
`faustus_ledger_category_check`, which refuses a parent that is not there, a
category under itself and income under spending.

Unassigned is a virtual account like the others, with the fixed ID of
`faustus_ledger_unassigned_id()`. A module that keeps orders paid in parts also
puts Due later, `faustus_ledger_due_later_id()`, in its chart
([Orders paid in parts](#orders-paid-in-parts)).

## An operation: record a purchase

A purchase of EUR 23.50 at a shop, paid from the current account, debited later:

```c
FaustusLine        lines[2];
FaustusTransaction purchase;
FaustusFault       fault;
uint32             line;

lines[0] = faustus_ledger_line_money(current_account, groceries, euro, -2350, FAUSTUS_DAY_NONE); /* still to leave */
lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), food, euro, 2350);

faustus_ledger_transaction_init(&purchase, id, bought, lines, 2);
purchase.party = shop;

fault = faustus_ledger_change_check(&chart, NULL, &purchase, today, &line);
if (fault != FF_NONE) {
  return sovereign_transaction_refuse(host, transaction, faustus_fault_describe(fault));
}
/* record_create, then append the rows */
```

Build lines and transactions with these functions rather than field by field: a
zeroed day is 1970-01-01, not `FAUSTUS_DAY_NONE`. A chart, and every accumulator,
holds one owner's books; which owner a record is of is the module's to keep.

Every write of the ledger goes through `faustus_ledger_change_check`: it takes the
transaction as stored (`NULL` for a new one) and as it would be stored.

- **Tick off** the debit: `faustus_ledger_moved_mark`, check, store. A foreign
  purchase's line is `FAUSTUS_LINE_ESTIMATED` until then; what it came to is put
  in first with `faustus_ledger_estimate_correct`, which divides it over the
  other side.
- **Through another account,** such as PayPal: set `via`. No line is on it, so its
  balance does not change.
- **Change the paying account:** `faustus_ledger_paying_change` gives the purchase
  paid from another account, which it refuses once the money has left.
- **Edit** an unchecked purchase: the same call.
- **Void:** `faustus_ledger_void_check`, then the same call with
  `FAUSTUS_TRANSACTION_VOID` set. A rewrite asks `faustus_ledger_edit_check`
  first. Both take the refunds that name the transaction, and so does a change
  of the paying account.
- **Correct:** `faustus_ledger_edit_check`, void it, and add the right one with
  `corrects` set to the old ID. Both writes are checked, in one operation.
- **Refund:** `faustus_ledger_refund_lines` gives lines back to the purchase's
  categories and virtual accounts, given the refunds already made of it; the new
  transaction sets `refunds`.

A **transfer** is money lines on two accounts, each side with its own `moved`
day, from `faustus_ledger_transfer_lines`; between the two days the money is in
transit, which the balances show as pending. A **currency exchange** is
`faustus_ledger_exchange_lines`: the two sides and two `FAK_EXCHANGE` lines, so
each currency adds up to zero. An **opening balance** is a money line into
Unassigned against `FAK_OPENING`.

A **corrected transfer** that names no virtual account keeps what the money was
for: `faustus_ledger_transfer_again` splits the new amount as the replaced one
was, and gives no line when the side that says so has changed, such as when
another account now pays, for `faustus_ledger_transfer_lines` to choose anew.

A side still to happen is ticked off later with `faustus_ledger_moved_mark`, and
the marked lines are written through the change check:

```c
if (faustus_ledger_moved_mark(&stored, account, day, lines) > 0u) {
  after       = stored;
  after.lines = lines;
  fault       = faustus_ledger_change_check(&chart, &stored, &after, today, NULL);
}
```

A **move** is two lines per money account, so no account balance changes. The
owner names virtual accounts only, so Faustus picks the accounts:

```c
FaustusLine lines[MODULE_MOVE_LINES];
uint32      count;

fault = faustus_ledger_move_lines(&chart, balances, holiday_from, holiday_to, amount, euro,
                                  today, lines, MODULE_MOVE_LINES, &count);
```

**Totals** across currencies convert each currency's sum with
`faustus_money_convert` at the last rate typed, rounded half away from zero.

## Balances

Balances are computed from the transactions:

```c
FaustusBalances *balances = faustus_balances_create(arena, today);

for (i = 0; i < count; i++) {
  module_transaction_read(i, &transaction, lines); /* from Forma rows */
  fault = faustus_balances_add(balances, &transaction);
}

in_bank   = faustus_balances_account(balances, current_account, euro);
set_aside = faustus_balances_virtual(balances, groceries, euro);
at_bank   = faustus_balances_share(balances, current_account, groceries, euro);
```

`faustus_balances_remove` takes a transaction out again, so an edit is
remove-then-add and needs no pass over the ledger. The account view's running
balance is `faustus_balances_account` read after each add, in date order.

`faustus_balances_next` lists every (account, virtual account, currency) with
money. The "to move at the bank" list is its entries with a negative share on a
money account that is not a card: a card's share is negative until collected.

The rule that virtual accounts add up to the money in counted accounts, plus what
is in transit, minus what is still to leave, holds by construction: every counted
line names one virtual account, and `transaction_check` refuses a line that does
not.

## Checks

- **Balance check:** build balances as of the check day and ask
  `faustus_ledger_balance_check` how far the typed figure is from the books. On a
  difference the owner leaves the account unchecked, or books it:
  `faustus_ledger_difference_lines` gives an ordinary two-line transaction from
  Unassigned, which the module marks `FAUSTUS_TRANSACTION_UNEXPLAINED`. Once the
  figures match, call `faustus_ledger_check_mark` on each transaction and write
  those it marked through the change check, and keep the `FaustusCheck`.
- **A late entry:** at every write, `faustus_ledger_change_late` says whether it
  puts an entry dated before a check onto the checked account; the module then
  sets `FAUSTUS_TRANSACTION_LATE`.
- **A likely duplicate:** `faustus_ledger_duplicate_check` against each
  transaction around that day.
- **The module's `check`** (start, nightly, restore): run
  `faustus_ledger_transaction_check` on every transaction, and
  `faustus_ledger_links_check` on every one that corrects or refunds another, and
  append the fault's description with the transaction's title.

## Previews

A preview is the same function called on rules or records that are not stored.

```c
faustus_waterfall_divide(&current_rules, &figures, before);
faustus_waterfall_divide(&changed_rules, &figures, after);
```

The budget preview shows `before` beside `after`. A draft is a list of
`FaustusDraftEdit`, each one rule as it was and as the draft wants it, which the
module keeps. `faustus_draft_lay` lays only what each edit changed over the rules
as they are, gives the edits that fit as rule changes, in an order in which they
can be made one by one, and marks the rest. `faustus_draft_forecast` looks ahead
under those changes and the draft's assumptions. Unless an income is typed, a
period receives what the income schedules expect, the running one also what was
due since it started and is neither received nor skipped. With no income
schedule it receives the history's average of a month
(`faustus_history_income_monthly`, `income_monthly` of the books), the running
one what has arrived when that is more. With none of these the view says
`income_unknown` and no row lacks anything. A change of start day is previewed with
`faustus_period_containing` on the longer list of period rules. A debt "what if"
is `faustus_debt_project` with extra payments that are not saved.

## Periods and the waterfall

The budget period is a list of rules: the one first chosen, and one more for each
time the owner changed it, each with the day it was changed.

```c
rules[count].rhythm = new_rhythm;  /* every 1 FRU_MONTHS from the new start day */
rules[count].from   = today;

/* The preview: where the open period ends under the longer list. */
fault = faustus_period_containing(rules, count + 1u, today, &open);

/* "A year": the periods that start within 12 months, here the open one first. */
fault = faustus_period_year(rules, count + 1u, open.first, periods, capacity, &listed);
```

`faustus_period_starts` counts how often an own period starts in a budget period,
and `faustus_period_view_amount` shows an amount per week, month, quarter or year.

The waterfall needs figures of a period: the income to divide, and per virtual
account its balance before this period's spending and what the waterfall has
already moved. Faustus collects them from the same transactions:

```c
FaustusFigures *figures = faustus_figures_create(arena, &rules, period, today);

/* every transaction, as for balances */
fault = faustus_figures_add(figures, &transaction);

fault = faustus_waterfall_divide(&rules, faustus_figures_get(figures), shares);
fault = faustus_waterfall_difference(faustus_figures_get(figures), shares, rules.bucket_count, moves, capacity, &move_count);
```

Every minimum is reserved first, then each layer takes from what those above it
left: by priority, equal priorities in proportion to what they still ask, and
what is left to the remainder buckets by weight. A percentage is of the money its
layer has, which is without what is reserved for lower layers, or of the income,
and rounds down. Every split is `faustus_money_apportion`'s: largest fraction
first, then the smallest bucket ID.

Confirming a division records each difference as a move from Unassigned, with
`FAUSTUS_TRANSACTION_DIVISION` and `period` set to the period's first day. That is what
recalculation later subtracts, and what tells it apart from the owner's own moves.
Income enters the waterfall when its money line is on Unassigned and the
transaction has `FAUSTUS_TRANSACTION_DIVIDE`; `period` counts it towards another period.

The rules also carry the targets, the leftover choices and the period rules.
Cover the bills needs the period's bills, added to the figures:

```c
fault = faustus_schedule_bills(commitments, count, payments, payment_count, periods, period_count, period, bills, capacity, &bill_count);

for (i = 0; i < bill_count; i++) {
  faustus_figures_bill_add(figures, &bills[i]);
}
```

`faustus_waterfall_leftovers` gives the moves of what was unspent when the
period, or a shorter own period, began. The caller records them with
`FAUSTUS_TRANSACTION_RETURN` and `period` set to the figure's `since`, before the
division. `faustus_waterfall_divide` counts those not yet recorded, so a preview
and a confirmed period say the same.

## Closing and rule changes

A closed period is kept by the module as it was when the owner confirmed it: its
shares and figures. `faustus_closing_check` says whether a period may be closed,
and nothing divides a closed one again. Every write of money to divide goes
through `faustus_closing_route`, so that late income counts in the open period.
Spending that reaches a closed period keeps its day; comparing the kept figures
with the books now (`faustus_closing_adjustments`) is what shows it.

A rule change holds from the current period or a later one
(`faustus_rules_from`). The module keeps each change with the rule before and
after it, and asks `faustus_rules_at` for the rules of a period: the current
ones, later changes taken back and due ones made.

```c
faustus_rules_at(arena, &rules, changes, change_count, period.first, &then);
fault = faustus_waterfall_divide(&then, &figures, shares);
```

The preview of a change is `faustus_waterfall_forecast`, once without it and
once with it among the changes: this period as confirming it would leave it, then
the coming ones, with money that returns taken as spent and bills paid.

## Schedules

A `FaustusCommitment` is a schedule with its price history and the occurrences the
module keeps. It keeps of an occurrence only what was done to it: a changed day or
amount, how much was paid, that it was skipped or needs no more. A day or amount
left out follows the schedule, so a price entered ahead still reaches it.

```c
fault = faustus_schedule_expected(&commitment, today - 31, today + 62, expected, capacity, &count);
owed  = faustus_schedule_lacking(&expected[0]); /* 0: settled or skipped */
```

One action settles: `faustus_schedule_lines` gives the lines of the payment, the
module records them as any transaction, and links it to the occurrence after
`faustus_schedule_settle_check`. A transaction entered by itself is offered when
`faustus_schedule_match` says it looks like the payment. The links are the
module's: what is settled is what `faustus_schedule_paid` still gives of the
linked transactions, so a voided one opens its occurrence again.

The forecast and the runway take the same commitments, as
`faustus_schedule_bills` does for cover the bills.

## Subscriptions

A subscription is a schedule with terms (`FaustusSubscription`): the day its
trial or minimum term ends or it renews, the notice period and how often it
renews after that. Ask `faustus_subscription_cancel_by` with today: it gives the
next renewal that can still be stopped and the last day to do so, or none. For
an overview `faustus_subscription_cost` gives each commitment's next payment and
what it comes to per month and year; adding them up is the caller's.

To cancel, set the schedule's `end` to the last payment's day.
`faustus_subscription_freed` says how much set-aside money that leaves spare, for
a move the owner makes or not, and `faustus_subscription_later_charge` whether a
transaction looks like a charge that should not have come.

## Cards and pay-later

A card is a counted money account, so a purchase on it takes from its virtual
account at once. A `FaustusCardRule` says which account pays it, on which days,
and whether it is filled to a level in advance. A card collected afterwards may
have a `closing`, a day a statement closed on: the collection then takes what
was owed at the end of the last one before it, which `faustus_card_closing`
gives, less what earlier collections moved onto the card since.

```c
fault = faustus_card_check(&rule, &chart);
fault = faustus_card_day(&rule, collected_through, &due); /* the expected transfer's day */
fault = faustus_card_closing(&rule, due, &closed);        /* FAUSTUS_DAY_NONE without a statement */
owed  = faustus_card_owed(&rule, balances, collected);    /* and its amount, from the balances then */
fault = faustus_card_lines(&rule, balances, owed, day, lines, capacity, &count);
over  = faustus_card_over(limits, limit_count, today, balance); /* a warning only */
```

The lines move money from the paying account to the card under the virtual
accounts that were spent from, so none of them changes in total. What the module
keeps is the rule, the limits and the day collected through.

## Orders paid in parts

A pay-later purchase that is paid in parts is a `FaustusOrder` with its agreed
`FaustusOrderPart`s. Its money is set aside on a virtual account when bought, or
part by part. Until it is, it stands below zero on Due later, which is no budget:
the figures skip it, suggestions leave it alone, and it is no bucket or leftover
receiver. In a transaction with a line on Due later every other virtual account's
line counts as spending both ways, so setting aside 40 spends 40 and a payment of
it nets to nothing.

An account has a card rule or orders, not both: a collection would take Due
later's share too.

```c
fault = faustus_order_parts_check(parts, part_count, price, day);
faustus_order_purchase_lines(&order, price, set_aside_now, category, day, lines); /* also a late fee */
fault = faustus_order_state(&order, parts, part_count, entries, entry_count, &state, states, capacity, &count);
fault = faustus_order_set_aside_lines(&order, &state, amount, day, lines);
fault = faustus_order_pay_lines(&order, paying, &state, amount, day, lines, &line_count);
fault = faustus_order_return_lines(&order, purchase, linked, linked_count, account, &state, amount, moved, lines, capacity, &line_count);
fault = faustus_order_commitments(&order, states, count, schedules, commitments, capacity, &bill_count);
```

The module stores the order, the parts and which transactions are the order's,
each with its `FaustusOrderEntryKind`. Everything else is derived by
`faustus_order_state`, which also gates a void: with the transaction left out or
flagged void it returns `FF_ORDER_OVER` when the rest no longer holds.

- A late fee is an ordinary expense on the pay-later account and a part of its
  own, due on its day.
- A return (`FOE_RETURN`) takes the agreed parts, the last due first; a refund
  never exceeds the purchase, so it never reaches a late fee. One the owner says covers the fee
  (`FOE_RETURN_COVERS_FEES`) takes the parts due last first, fees among them,
  and is dealt before the others. The choice moves no money, so the caller
  stores it and passes it as the entry's kind.
- Payments fill the earliest parts first, and what is set aside belongs to the
  earliest parts still owed.
- Every refund of an order's purchase takes its lines from
  `faustus_order_return_lines`, not `faustus_ledger_refund_lines`, which would
  put money paid back on Due later.
- The commitments are what is owed and not set aside, one for each due day, all
  with the order's ID. Append them to the schedules' for
  `faustus_schedule_bills`; they are not schedules the owner can change.

## Wealth, debts, runway, suggestions

- **Holdings** are accounts. A line on one carries the money that moved and the
  `quantity` bought or sold. A purchase or sale is money out of or into a money
  account and its virtual account against the holding, so it is neither spending
  nor income. A split, and something already owned at an unknown cost, is one
  line with a quantity and no amount; with a cost, the other side is
  `FAK_OPENING`. A listed thing, such as a car, is a holding of quantity 1.
- **Net worth** is `faustus_wealth_worth` on balances of the day asked about:
  money, each holding at its latest valuation on or before that day
  (`faustus_wealth_holding_value`, which also says how old the valuation is),
  debts and claims. A holding never valued counts at what was paid.
  `faustus_wealth_held_check` refuses fewer units than none, and
  `faustus_wealth_emergency` gives what of a value counts to live on.
- **Debts** are accounts whose balance is negative when the owner owes.
  `faustus_debt_lines` gives the lines of what happens to one: what was owed
  before the books, borrowing or lending, a payment with its interest share, a
  charge of interest or a fee, and a write-off against `FAK_WRITE_OFF`. Only
  interest and fees reach `FAK_OUTSIDE`. `faustus_debt_check` refuses paying
  more than is owed.
- **A required payment** is a schedule with `repays` set, so that it is a bill
  and its second line is on the debt. `faustus_debt_interest_lines` adds the
  interest share to the lines that settle it.
- **Projections:** `faustus_debt_split` proposes the split,
  `faustus_debt_project` gives the debt-free day and total interest (also the
  "what if", with extra payments that are not saved),
  `faustus_debt_payment_by` the payment that finishes by a day, and
  `faustus_debt_order` what an extra amount per period does in an order.
  Interest runs by the day over a year of 365, each day at the rate of the terms
  in force, and is added to what is owed at each payment. An extra with
  `with_payments` follows the required payment days and stops in a pause. A debt
  that outgrows the numbers is never repaid. Nothing is assumed forgiven.

### Worked examples

To be agreed with Mr. Hoorn. Owed EUR 1,000.00 on 1 January 2026.

| Terms | Result |
|---|---|
| 0%, 300.00 on the 15th | repaid 15 April, the last payment 100.00 |
| 12%, 500.00 on the 1st from February | repaid 1 April, 15.04 interest |
| 0%, 300.00 and 200.00 extra with each | repaid 15 February |
| 12% paused until 1 March, then 6%, 2,000.00 | repaid 1 March, 19.40 interest (59 days at 12%) |
| 12%, 5.00 a month | never repaid |
| 0%, finish by 30 April, payments on the 15th | 250.00 a payment |

- **Runway:** `faustus_runway_project` over a scenario the module fills: the
  money to live on, spending per virtual account and budget period, the
  schedules to count, debts with their terms, single amounts and the choices
  that override spending or a schedule's amount. It goes day by day and gives
  the first day not covered, the money left at each period's end and the gap to
  a target. `faustus_runway_history` says which past periods to average
  (`faustus_runway_average`); with fewer than
  `FAUSTUS_RUNWAY_HISTORY_LEAST`, `faustus_runway_budgeted` gives the fixed
  buckets instead. `faustus_runway_would` applies a choice to what was spent.
- **Suggestions:** one function per rule, each returning figures and a `state`
  number. The module stores the state of a dismissed one and hides the
  suggestion while it comes back with the same number; nothing changes by
  itself. `faustus_suggestion_moves` covers overspent accounts (Unassigned, the
  Buffer as far as unexpected purchases go, returning accounts, others without a
  target; never bill or dated-target money, and never Due later) and places idle
  money.
  `faustus_suggestion_repeated_moves` and `faustus_suggestion_schedule` read a
  `FaustusHistory`; `faustus_suggestion_shortfalls` reads a forecast,
  `faustus_suggestion_debts` what waits for extra repayment,
  `faustus_suggestion_estimate` a schedule's settled payments.

## Reports

For the analytics views. A month means a budget period and money shows when
spent: a transaction counts by its day.

```c
faustus_report_year(periods, period_count, today, &stretch);    /* or any two days */
faustus_report_periods(periods, period_count, stretch, list, capacity, &count);
report = faustus_report_create(&arena, &chart, list, count, rates, rate_count, currency);
faustus_report_add(report, &transaction);                       /* each of them */
faustus_report_next(report, &cursor, &total);
```

A total is what was spent, or received, in one period on one category, from one
virtual account and money account, with one party; a caller filters and adds up
totals to drill down. Comparing with the year before is a second report over
`faustus_report_year_before(stretch)`. Net worth over time is
`faustus_wealth_worth` at each period's end, and whether the budget held is
each period's figures with `faustus_report_held`.

## The Buffer

Feed a `FaustusHistory` every transaction once, then ask it for the average net
income of a month and the worst twelve months of unexpected payments:

```c
history = faustus_history_create(&arena, &chart, periods, period_count, currency, today);
fault   = faustus_history_add(history, &entry); /* each transaction */
fault   = faustus_history_income_monthly(history, &income);
size    = faustus_suggestion_buffer_size(income, faustus_history_worst_unexpected(history));
fault   = faustus_suggestion_buffer_fill(periods, period_count, today, size - held, each, &count, &by);
```

A size of 0 means nothing is suggested. `faustus_history_unmarked` gives what a
transaction took out of the Buffer without being marked, and
`faustus_history_mark_check` whether it may be marked. None of this changes a
target.

## Statements

`faustus_statement_account` draws up one money account in one currency over a
stretch of days: the opening balance, every transaction that changed it with the
balance after it and whether a check covers it, what is still to leave or arrive
at the end, and the totals by purpose, which add up to closing less opening. It
takes no filter, so no entry can be left out. Entries stand on the day the money
moved, as the bank has them, so totals are by that day too. Net worth over only
the accounts an owner chose counts balances with
`faustus_balances_add_without`.

## Choices made here

These are settled by the design and may be overruled.

- Money in transit and still-to-leave are not accounts: a money line without a
  `moved` day, or with a later one, is pending.
- A chart is one owner's books, so lines add up per currency and owner. A
  payment between two owners would be one transaction in each.
- A transaction's kind (expense, transfer, move) is read from its lines, not
  stored.
- A correction is a void plus a new transaction that names the old one.
- A move has no entry at the bank, so a balance check neither marks it nor makes
  it late. An entry dated on the day of a check is not late.
- A move picks the open money accounts holding the most of the source first; a
  transfer between counted accounts the virtual accounts with the most there.
- An exchange with no virtual account named is Unassigned's.
- A likely duplicate is the same account and amount within 3 days. A move, which
  leaves the account as it was, is none.
- A purchase with a counting refund is neither voided nor changed, and a refund
  is voided and entered again rather than changed.
- A correction puts no new entry on a closed account: the owner opens it first.
