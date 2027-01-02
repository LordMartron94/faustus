#pragma once

#include <nexus.h>
#include <blaze.h>

/*
Summary: Faustus: the rules of personal finance, and stock forecasts.
Layer: finance, above Nexus and Blaze.
See: docs/finance.md
*/

/*
Summary: stock forecast variants supported by Faustus.
Values: FPV_AVERAGE_CHANGE uses mean consecutive change; FPV_COUNT is a sentinel.
*/
typedef enum FaustusProjectionVariant {
  FPV_AVERAGE_CHANGE = 0,

  FPV_COUNT
} FaustusProjectionVariant;

/*
Summary: Faustus's FAUS library identifier for Nexus error codes.
*/
#define FAUSTUS_ERROR_LIBRARY_IDENTIFIER NEXUS_PROGRAM_ERROR_LIBRARY_IDENTIFIER_CREATE((uint32)'F', (uint32)'A', (uint32)'U', (uint32)'S')

/*
Summary: the PROJ facility for Faustus projection errors.
*/
#define FAUSTUS_ERROR_PROJECTION_FACILITY NEXUS_PROGRAM_ERROR_FACILITY_IDENTIFIER_CREATE((uint32)'P', (uint32)'R', (uint32)'O', (uint32)'J')

/*
Summary: categories of Faustus projection failures.
*/
typedef enum FaustusProjectionErrorCategory {
  FPEC_INPUT,

  FPEC_COUNT
} FaustusProjectionErrorCategory;

/*
Summary: recoverable input errors returned by Faustus projections.
*/
#define FAUSTUS_PROJECTION_ERROR_LIST(X, library, facility)                                                                                          \
  X(FAUSTUS_ERROR_PROJECTION_EMPTY_HISTORY, (uint32)FPEC_INPUT, 1u, library, facility)                                                               \
  X(FAUSTUS_ERROR_PROJECTION_ZERO_STOCKS, (uint32)FPEC_INPUT, 2u, library, facility)                                                                 \
  X(FAUSTUS_ERROR_PROJECTION_ZERO_PERIODS, (uint32)FPEC_INPUT, 3u, library, facility)                                                                \
  X(FAUSTUS_ERROR_PROJECTION_UNSUPPORTED_VARIANT, (uint32)FPEC_INPUT, 4u, library, facility)                                                         \
  X(FAUSTUS_ERROR_PROJECTION_OUTPUT_TOO_LARGE, (uint32)FPEC_INPUT, 5u, library, facility)

NEXUS_ERROR_FACILITY_DEFINE(FaustusProjectionError, FAUSTUS_ERROR_LIBRARY_IDENTIFIER, FAUSTUS_ERROR_PROJECTION_FACILITY,
                            FAUSTUS_PROJECTION_ERROR_LIST)

/*
Summary: public alias retaining BProjectionSeries's type identity.
*/
typedef BProjectionSeries FaustusStockData;

/*
Summary: forecast stock_count histories into densely packed output rows.
Description:
  FPV_AVERAGE_CHANGE uses mean consecutive change. One observation gives a
  flat forecast. Integer ties round away from zero and saturate to uint32.
  Every stock range must fit stock_history. Input and output must not overlap.
  Validation failure leaves the entire output unchanged.
Params:
  stock_history  borrowed chronological uint32 observations; non-null
  stocks  borrowed array of at least stock_count descriptors; non-null
  out_stock_projection  caller-owned writable stock_count * required_projection
    elements, arranged as one consecutive row per stock; non-null
Returns:
  A borrowed NexusError. Compare its code to the Nexus success sentinel.
  Copy failure details before resetting the Nexus error pool. Coordinate pool
  resets and access to shared buffers with other callers.
Ownership:
  All buffers remain caller-owned. No pointer is retained after return.
*/
extern NexusError *faustus_projection_stock_forecast(FaustusProjectionVariant variant, const uint32 *stock_history, const FaustusStockData *stocks,
                                                     uint16 stock_count, uint16 required_projection, uint32 *out_stock_projection);

/* ============================================================================ */
/* ---------------------------------------------------------------------------- */
/* FINANCE RULES                                                                */
/* ---------------------------------------------------------------------------- */
/* ============================================================================ */

/*
How a caller uses what follows: docs/finance.md.

Faustus keeps no records. A caller passes its own facts as the structs below and
owns every output. No pointer is retained after a call returns, except by the
two accumulators, which copy what they need into the caller's arena. Every
function may be called concurrently on distinct data.
*/

/*
Summary: why a finance function refused; FF_NONE when it did not.
Description:
  An anticipated failure, for the caller to translate or show:
  faustus_fault_describe gives the sentence. A function that fails leaves its
  outputs unchanged unless it says otherwise.
*/
typedef enum FaustusFault {
  FF_NONE = 0,

  FF_LINES_TOO_FEW,             /* fewer than two lines */
  FF_UNBALANCED,                /* the lines of a currency do not add up to zero */
  FF_AMOUNT_ZERO,               /* a line with neither an amount nor a quantity */
  FF_CURRENCY_UNKNOWN,          /* not a currency Faustus knows */
  FF_ACCOUNT_UNKNOWN,           /* no such account, or of another kind than the line says */
  FF_ACCOUNT_CLOSED,            /* a new entry on a closed account or virtual account */
  FF_VIRTUAL_ACCOUNT_MISSING,   /* a line on a counted account without one */
  FF_VIRTUAL_ACCOUNT_MISPLACED, /* one on any other line */
  FF_VIRTUAL_ACCOUNT_UNKNOWN,
  FF_CATEGORY_UNKNOWN,
  FF_CATEGORY_MISPLACED, /* a category on a line that is not FAK_OUTSIDE */
  FF_QUANTITY_MISPLACED, /* a quantity on a line that is not FAK_HOLDING */
  FF_DAY_MISSING,        /* a transaction without its day */
  FF_DAY_MISPLACED,      /* a moved day on a line that is not FAK_MONEY */
  FF_DAY_FUTURE,         /* the ledger holds only what has happened */
  FF_VOID_FINAL,         /* a void transaction does not change */
  FF_CHECKED,            /* a checked transaction changes only by correction */
  FF_NO_MONEY_ACCOUNT,   /* a move with no money account to stand on */
  FF_RULE_REFERENCE,     /* a rule names something that does not exist */
  FF_PERCENTAGE_OVER,    /* a layer's percentages exceed 100 */
  FF_TARGET_MISSING,     /* a bucket that fills to a target its account lacks */
  FF_RHYTHM_INVALID,
  FF_OVERFLOW,           /* a figure does not fit 64 bits */
  FF_CAPACITY,           /* the output array is too small; the count says what it needs */
  FF_CURRENCY_NOT_HELD,  /* a line in a currency its account does not hold */
  FF_CATEGORY_LOOP,      /* a category under itself */
  FF_CATEGORY_INCOME,    /* income under spending, or spending under income */
  FF_SAME_PLACE,         /* money moved or transferred to where it already is */
  FF_VIA_PAYS,           /* a purchase through an account that also pays it */
  FF_NOT_ESTIMATED,      /* an amount corrected that was no estimate */
  FF_ESTIMATE_MISPLACED, /* an estimate that is not money still to leave or arrive */
  FF_MONEY_LEFT,         /* another paying account after the money has left */
  FF_NOT_PURCHASE,       /* a refund or a paying account of what is no purchase */
  FF_REFUNDED,           /* a purchase with a refund that counts is not voided or changed */
  FF_REFUND_FIXED,       /* a refund is voided, never rewritten */
  FF_REFUND_OVER,        /* the refunds of a purchase would pass what was paid */
  FF_STILL_ESTIMATED,    /* a refund of a purchase whose amount is still a guess */
  FF_CORRECTS_LIVE,      /* a correction of a transaction that is missing or still counts */
  FF_RULE_AMOUNT,        /* a bucket's amount or minimum below zero */
  FF_NOT_OPEN,           /* nothing is still to pay of the occurrence */
  FF_SETTLE_UNFIT,       /* a transaction that does not pay the schedule */
  FF_SETTLE_OVER,        /* more settled than the transaction holds unlinked */
  FF_HOLDING_SHORT,      /* fewer units of a holding than none */
  FF_LEFTOVER_CHAIN,     /* leftovers moved to an account that does not keep its own */
  FF_NOT_COUNTED,        /* a card, or what pays it, outside the virtual accounts */
  FF_PERIOD_CLOSED,      /* a closed period does not change */
  FF_PERIOD_RUNNING,     /* a period is closed once it is over */
  FF_RULE_PAST,          /* a rule change from a period that is over */

  FF_DEBT_OVERPAID,  /* more paid than is owed */
  FF_DEBT_UNPAYABLE, /* no payment finishes the debt by that day */

  FF_DRAFT_GONE,  /* a draft changes a rule that is not there any more */
  FF_DRAFT_THERE, /* a draft adds a rule that is there already */

  FF_REFUND_EARLY, /* a refund dated before its purchase */

  FF_ORDER_PARTS, /* the parts of an order do not add up to its price, or one is due before it was bought */
  FF_ORDER_OVER,  /* more paid, set aside or returned than an order has for it */

  FF_BILLED_MISPLACED, /* a billed amount that is not another currency's, on money, in the direction of the line */

  FF_COUNT
} FaustusFault;

/*
Summary: faustus_fault_describe gives a fault as one sentence for the owner.
Returns: a static string; "" for FF_NONE.
Errors: a value that is not a fault panics.
*/
extern const char *faustus_fault_describe(FaustusFault fault);

/* ---------------------------------------------------------------------------- */
/* DAYS, MONEY AND CURRENCIES                                                   */
/* ---------------------------------------------------------------------------- */

/*
Summary: a calendar day, as the number nexus_time_date_to_days gives: days from
  1970-01-01, negative before it.
Description: Nexus reads, writes and does the arithmetic of dates.
*/
typedef int64 FaustusDay;

/* No day: not yet, or no end. No date has this number. */
#define FAUSTUS_DAY_NONE ((FaustusDay)INT64_MIN_VAL)

/* Summary: an amount as a whole number of its currency's smallest unit. */
typedef int64 FaustusAmount;

/* Summary: an ISO 4217 currency; 0 is none. Made by faustus_money_currency_parse. */
typedef uint32 FaustusCurrency;

#define FAUSTUS_CURRENCY_NONE ((FaustusCurrency)0u)

/* A currency code is three capital letters and its NUL. */
#define FAUSTUS_CURRENCY_CODE_CAPACITY 4u

/* A FaustusCurrency holds its three letters this many bits apart, the first highest. */
#define FAUSTUS_CURRENCY_LETTER_BITS 8u

/*
Summary: faustus_money_currency_parse reads a code such as "EUR".
Returns: FALSE for a code Faustus has no smallest unit for.
*/
extern boolean faustus_money_currency_parse(const char *code, FaustusCurrency *out_currency);

/* Summary: faustus_money_currency_write gives a currency's code back. */
static NEXUS_MAYBE_UNUSED void faustus_money_currency_write(FaustusCurrency currency, char out_code[FAUSTUS_CURRENCY_CODE_CAPACITY]) {
  out_code[0] = (char)(currency >> (2u * FAUSTUS_CURRENCY_LETTER_BITS));
  out_code[1] = (char)(currency >> FAUSTUS_CURRENCY_LETTER_BITS);
  out_code[2] = (char)currency;
  out_code[3] = '\0';
}

/*
Summary: faustus_money_currency_digits gives how many decimals its amounts have:
  2 for EUR, 0 for JPY. It is the scale for reading and writing decimal text.
Errors: a value that is not a currency is a programmer error (asserts).
*/
extern uint32 faustus_money_currency_digits(FaustusCurrency currency);

/* The decimals of a rate and of a holding's quantity. */
#define FAUSTUS_RATE_SCALE     8u
#define FAUSTUS_QUANTITY_SCALE 8u
/* The decimals of a unit's price, in whole units of its currency: a coin may be worth less than a cent. */
#define FAUSTUS_PRICE_SCALE 8u

/*
Summary: a rate the owner typed.
Fields:
  value  how much of `to` one whole unit of `from` is, with FAUSTUS_RATE_SCALE
    decimals: 92000000 says 1 from is 0.92 to
*/
typedef struct FaustusRate {
  int64           value;
  FaustusCurrency from;
  FaustusCurrency to;
} FaustusRate;

/*
Summary: faustus_money_convert gives an amount of rate->from in rate->to,
  rounded half away from zero.
Errors: a rate from or to what is not a currency is a programmer error
  (asserts). Returns FF_NONE or FF_OVERFLOW.
*/
extern FaustusFault faustus_money_convert(FaustusAmount amount, const FaustusRate *rate, FaustusAmount *out_amount);

/*
Summary: faustus_money_convert_into gives an amount of one currency in another at
  the rate for that pair among those given.
Description: of two rates for the pair the later in the array counts. An amount
  in `into` already, and 0 in any currency, need no rate.
Returns: FF_NONE, FF_OVERFLOW, or FF_CURRENCY_UNKNOWN when no rate is for the
  pair.
*/
extern FaustusFault faustus_money_convert_into(FaustusAmount amount, FaustusCurrency from, FaustusCurrency into, const FaustusRate *rates,
                                               uint32 rate_count, FaustusAmount *out_amount);

/* Summary: one claim on an amount being split: its weight, and the ID that breaks ties. */
typedef struct FaustusPart {
  NexusUUID id;
  uint64    weight;
} FaustusPart;

/*
Summary: faustus_money_apportion splits an amount in proportion to weights, to
  the last smallest unit.
Description:
  Every part gets its share rounded toward zero; the units left over go one each
  to the largest fractions, ties to the smallest ID. The shares add up to
  amount exactly and do not depend on the order of the parts. This is the one
  rounding of a split in Faustus.
Params:
  out_shares  out; part_count amounts, in the order of parts
Errors:
  No parts, or weights that are all zero, is a programmer error (asserts).
  Returns FF_NONE: no amount or weight overflows.
*/
extern FaustusFault faustus_money_apportion(FaustusAmount amount, const FaustusPart *parts, uint32 part_count, FaustusAmount *out_shares);

/* Summary: one amount on one day; below zero goes out. */
typedef struct FaustusSingle {
  FaustusDay    day;
  FaustusAmount amount;
} FaustusSingle;

/* ---------------------------------------------------------------------------- */
/* THE CHART                                                                     */
/* ---------------------------------------------------------------------------- */

/*
Summary: what a line is on.
Description:
  The first three are accounts the caller has, named by their ID. The others are
  the ledger's own and have none.
*/
typedef enum FaustusAccountKind {
  FAK_MONEY,     /* where money is: bank, cash, card, pay-later */
  FAK_HOLDING,   /* a share, fund, coin or listed thing */
  FAK_DEBT,      /* owed by the owner (below zero) or to the owner */
  FAK_OUTSIDE,   /* the world: spending and income */
  FAK_OPENING,   /* what was there before the books began */
  FAK_EXCHANGE,  /* the other side of a currency exchange */
  FAK_WRITE_OFF, /* a debt that will not be repaid */

  FAK_COUNT
} FaustusAccountKind;

/*
Summary: one money account, holding or debt.
Fields:
  counted     money of it is divided among virtual accounts; FAK_MONEY only
  currencies  those it holds; NULL with a count of 0: any
*/
typedef struct FaustusAccount {
  NexusUUID          id;
  FaustusAccountKind kind;
  boolean            counted;
  boolean            closed;

  const FaustusCurrency *currencies;
  uint32                 currency_count;
} FaustusAccount;

/* Summary: what money is for. */
typedef struct FaustusVirtualAccount {
  NexusUUID id;
  boolean   closed;
} FaustusVirtualAccount;

/*
Summary: what money was spent on, or came from. Categories form a tree
  (faustus_ledger_category_check).
*/
typedef struct FaustusCategory {
  NexusUUID id;
  NexusUUID parent; /* the category it is under; nil at the top */
  boolean   income; /* money in under it is income */
} FaustusCategory;

/*
Summary: the facts a transaction is checked against.
Description:
  One owner's books: an account of another owner is not in it. Balances, figures,
  reports and histories are of one owner too: the caller adds only that owner's
  transactions.
Ownership: the caller's arrays, read during the call. Each may be NULL when its count is 0.
*/
typedef struct FaustusChart {
  const FaustusAccount        *accounts;
  const FaustusVirtualAccount *virtual_accounts;
  const FaustusCategory       *categories;
  uint32                       account_count;
  uint32                       virtual_account_count;
  uint32                       category_count;
} FaustusChart;

/* ---------------------------------------------------------------------------- */
/* LEDGER                                                                        */
/* ---------------------------------------------------------------------------- */

/* Summary: a line's flags, or'ed together in FaustusLine.flags. */
typedef enum FaustusLineFlag {
  FAUSTUS_LINE_CHECKED   = 1, /* covered by a balance check that matched */
  FAUSTUS_LINE_ESTIMATED = 2  /* money that has not moved, whose amount is a guess until it does */
} FaustusLineFlag;

/*
Summary: one part of a transaction: an amount on an account.
Fields:
  account          FAK_MONEY, FAK_HOLDING, FAK_DEBT: its ID; else nil
  virtual_account  required on a counted money account, nil on every other line
  category         FAK_OUTSIDE only; nil for none
  amount           above zero when the account gets more
  quantity         FAK_HOLDING only: units bought (above zero) or sold, with
                   FAUSTUS_QUANTITY_SCALE decimals
  moved            FAK_MONEY: the day the account itself changed, such as the
                   debit of a purchase; FAUSTUS_DAY_NONE while it has not. Every
                   other line: FAUSTUS_DAY_NONE, and it counts from the
                   transaction's day
  billed_amount    FAK_MONEY only: what the bill said, when it was in another
                   currency than the account's, with the sign of amount; 0 for
                   none. amount is what the account loses or gets, and stays an
                   estimate (FAUSTUS_LINE_ESTIMATED) until it is known
  billed_currency  the currency of billed_amount; FAUSTUS_CURRENCY_NONE when
                   there is none
*/
typedef struct FaustusLine {
  NexusUUID account;
  NexusUUID virtual_account;
  NexusUUID category;

  FaustusAmount      amount;
  int64              quantity;
  FaustusDay         moved;
  FaustusCurrency    currency;
  FaustusAccountKind account_kind;
  uint32             flags;

  FaustusAmount   billed_amount;
  FaustusCurrency billed_currency;
} FaustusLine;

/* Summary: a transaction's flags, or'ed together in FaustusTransaction.flags. */
typedef enum FaustusTransactionFlag {
  FAUSTUS_TRANSACTION_VOID        = 1,  /* recorded by mistake; kept, counts for nothing */
  FAUSTUS_TRANSACTION_UNEXPECTED  = 2,  /* a purchase the owner marked unexpected */
  FAUSTUS_TRANSACTION_DUPLICATE   = 4,  /* saved although it looked like another */
  FAUSTUS_TRANSACTION_LATE        = 8,  /* dated before a balance check it arrived after */
  FAUSTUS_TRANSACTION_DIVIDE      = 16, /* its money on Unassigned enters the waterfall */
  FAUSTUS_TRANSACTION_DIVISION    = 32, /* a move the waterfall made */
  FAUSTUS_TRANSACTION_RETURN      = 64, /* a move of unspent money back to be divided */
  FAUSTUS_TRANSACTION_UNEXPLAINED = 128 /* a difference a balance check found and the owner booked */
} FaustusTransactionFlag;

/*
Summary: one event in the ledger.
Fields:
  party     the other side; may be nil
  via       the money account a purchase went through without changing its
            balance, such as PayPal; no line is on it; else nil
  refunds   the purchase this one refunds; else nil
  corrects  the void transaction this one replaces; else nil
  day       the day it happened: the bought date of a purchase
  period    the first day of the budget period it counts in, when that is not the
            period of its day; else FAUSTUS_DAY_NONE
Ownership: lines is the caller's, read during a call.
*/
typedef struct FaustusTransaction {
  NexusUUID id;
  NexusUUID party;
  NexusUUID via;
  NexusUUID refunds;
  NexusUUID corrects;

  const FaustusLine *lines;
  uint32             line_count;
  uint32             flags;

  FaustusDay day;
  FaustusDay period;
} FaustusTransaction;

/* Summary: the day a transaction counts on in the budget: that of the period it was put in, or else its own. */
static NEXUS_MAYBE_UNUSED FaustusDay faustus_transaction_counted_day(const FaustusTransaction *transaction) {
  return transaction->period != FAUSTUS_DAY_NONE ? transaction->period : transaction->day;
}

/*
Summary: TRUE when what the transaction brings to Unassigned is income for the
  waterfall: it is to be divided, and is no move the waterfall itself made.
*/
static NEXUS_MAYBE_UNUSED boolean faustus_transaction_is_divided_income(const FaustusTransaction *transaction) {
  return (transaction->flags & FAUSTUS_TRANSACTION_DIVIDE) != 0u &&
         (transaction->flags & (FAUSTUS_TRANSACTION_DIVISION | FAUSTUS_TRANSACTION_RETURN)) == 0u;
}

/*
Summary: faustus_ledger_line_money makes a line on a money account.
Params: virtual_account  nil for an account that is not counted
*/
static NEXUS_MAYBE_UNUSED FaustusLine faustus_ledger_line_money(NexusUUID account, NexusUUID virtual_account, FaustusCurrency currency,
                                                                FaustusAmount amount, FaustusDay moved) {
  FaustusLine line;

  line.account         = account;
  line.virtual_account = virtual_account;
  line.category        = nexus_identity_uuid_nil();

  line.amount   = amount;
  line.quantity = 0;

  line.moved        = moved;
  line.currency     = currency;
  line.account_kind = FAK_MONEY;
  line.flags        = 0u;

  line.billed_amount   = 0;
  line.billed_currency = FAUSTUS_CURRENCY_NONE;

  return line;
}

/*
Summary: faustus_ledger_line_other makes any other line: the counterpart of
  spending, income, an opening balance, an exchange, a holding or a debt.
Params:
  account   the holding or debt; nil for the ledger's own
  category  FAK_OUTSIDE only; else nil
*/
static NEXUS_MAYBE_UNUSED FaustusLine faustus_ledger_line_other(FaustusAccountKind kind, NexusUUID account, NexusUUID category,
                                                                FaustusCurrency currency, FaustusAmount amount) {
  FaustusLine line;

  line.account         = account;
  line.virtual_account = nexus_identity_uuid_nil();
  line.category        = category;

  line.amount   = amount;
  line.quantity = 0;

  line.moved        = FAUSTUS_DAY_NONE;
  line.currency     = currency;
  line.account_kind = kind;
  line.flags        = 0u;

  line.billed_amount   = 0;
  line.billed_currency = FAUSTUS_CURRENCY_NONE;

  return line;
}

/* Summary: faustus_ledger_transaction_init makes a plain transaction of the lines, with no links or flags. */
static NEXUS_MAYBE_UNUSED void faustus_ledger_transaction_init(FaustusTransaction *out_transaction, NexusUUID id, FaustusDay day,
                                                               const FaustusLine *lines, uint32 line_count) {
  NexusUUID none;

  none = nexus_identity_uuid_nil();

  out_transaction->id       = id;
  out_transaction->party    = none;
  out_transaction->via      = none;
  out_transaction->refunds  = none;
  out_transaction->corrects = none;

  out_transaction->lines      = lines;
  out_transaction->line_count = line_count;
  out_transaction->flags      = 0u;

  out_transaction->day    = day;
  out_transaction->period = FAUSTUS_DAY_NONE;
}

/* Summary: what a transaction is, read from its lines. */
typedef enum FaustusTransactionKind {
  FTK_EXPENSE,  /* money or debt to the outside world */
  FTK_INCOME,   /* money in under an income category */
  FTK_TRANSFER, /* between own money accounts */
  FTK_MOVE,     /* only the virtual account changes */
  FTK_EXCHANGE,
  FTK_OPENING,
  FTK_OTHER, /* investing, borrowing, repaying, writing off, a refund */

  FTK_COUNT
} FaustusTransactionKind;

/*
Summary: faustus_ledger_transaction_kind reads what a transaction is.
Description: it may be one the ledger has not checked yet. Money in under no
  category, or under a spending one, is FTK_OTHER.
*/
extern FaustusTransactionKind faustus_ledger_transaction_kind(const FaustusChart *chart, const FaustusTransaction *transaction);

/*
Summary: faustus_ledger_unassigned_id gives the ID of the built-in virtual
  account for money nothing has claimed. The caller puts it in its chart.
*/
static NEXUS_MAYBE_UNUSED NexusUUID faustus_ledger_unassigned_id(void) {
  /* The version digit 8 keeps it apart from every ID a caller makes for a record of its own. */
  return nexus_uint128_make((uint64)0x8000000000000001u, (uint64)0x0000000000008000u);
}

/*
Summary: faustus_ledger_due_later_id gives the ID of the built-in virtual account
  for what orders still owe and nothing has been set aside for. The caller puts
  it in its chart.
Description:
  It stands below zero by what is unset. It is no budget: the figures skip it, no
  rule or suggestion may name it, and only the lines of faustus_order_* put money
  on it.
*/
static NEXUS_MAYBE_UNUSED NexusUUID faustus_ledger_due_later_id(void) {
  return nexus_uint128_make((uint64)0x8000000000000002u, (uint64)0x0000000000008000u);
}

/*
Summary: faustus_ledger_category_check says whether a category stands rightly in
  the chart's tree: the gate of every write of a category.
Description:
  Every category above it is in the chart, none of them twice, and each says of
  income what the one under it says.
Errors: returns FF_NONE, FF_CATEGORY_UNKNOWN, FF_CATEGORY_LOOP or FF_CATEGORY_INCOME.
*/
extern FaustusFault faustus_ledger_category_check(const FaustusChart *chart, NexusUUID category);

/*
Summary: faustus_ledger_transaction_check says whether a transaction, as it
  stands, keeps the ledger's rules.
Description:
  The rules: at least two lines, or the one of a quantity correction (a
  FAK_HOLDING line with a quantity and no amount, such as a split); the lines of each currency add up to zero; every
  account, virtual account and category is in the chart; via is a money account
  that no line is on; only a money line that has not moved is estimated;
  every line on a counted money account names exactly one virtual account and no
  other line does; category, quantity and moved day only where FaustusLine
  allows them. Because of these, the virtual accounts always add up to the money
  in counted accounts, plus what is in transit, minus what is still to leave.
    A closed account is not a fault here: history stays on it. A void
  transaction is checked like any other. Use it on stored books.
Params:
  out_line  out, may be NULL; on a fault, the line at fault, or line_count when
    it is the transaction as a whole
Errors: returns FF_NONE, or the first rule broken.
*/
extern FaustusFault faustus_ledger_transaction_check(const FaustusChart *chart, const FaustusTransaction *transaction, uint32 *out_line);

/*
Summary: faustus_ledger_change_check says whether the ledger may be written so:
  the gate of every write.
Description:
  Everything faustus_ledger_transaction_check says about `after`, and: nothing
  dated or moved after today; no new line on a closed account or virtual
  account, and no closed account newly gone through; a void transaction does not change; a transaction with a checked line
  may only be voided, have lines marked checked, or have the moved day of an
  unchecked line set. A transaction is never deleted, so there is no such change.
Params:
  before    the transaction as stored; NULL for a new one
  after     as it would be stored
  out_line  as for faustus_ledger_transaction_check, of `after`
Errors: a before and an after of different IDs is a programmer error (asserts).
  Returns FF_NONE, or the first rule broken.
*/
extern FaustusFault faustus_ledger_change_check(const FaustusChart *chart, const FaustusTransaction *before, const FaustusTransaction *after,
                                                FaustusDay today, uint32 *out_line);

/*
Summary: faustus_ledger_void_check says whether a transaction may be voided;
  faustus_ledger_edit_check whether it may be rewritten, in place or by a
  correction.
Description:
  A void one is final. A purchase stays as it is while a refund of it counts:
  void the refund first. A refund is voided and entered again, never rewritten.
  These are beside faustus_ledger_change_check, which the write itself still
  passes and which refuses rewriting a checked transaction in place.
    A correction is two writes: the old one voided, and a new one whose corrects
  names it. The old one passes faustus_ledger_edit_check first.
Params: linked  the transactions whose refunds names this one; others are
  passed over. May be NULL when linked_count is 0.
Errors: returns FF_NONE, FF_VOID_FINAL, FF_REFUNDED or, of edit_check, FF_REFUND_FIXED.
*/
extern FaustusFault faustus_ledger_void_check(const FaustusTransaction *transaction, const FaustusTransaction *linked, uint32 linked_count);
extern FaustusFault faustus_ledger_edit_check(const FaustusTransaction *transaction, const FaustusTransaction *linked, uint32 linked_count);

/*
Summary: faustus_ledger_links_check says whether what a stored transaction says
  it corrects or refunds bears that out: for a check of stored books.
Description:
  What it corrects is there and void, and no other counting transaction corrects
  it. What it refunds is a purchase that counts, made on or before its day, and
  its refunds together return no more than was paid. A void transaction is bound
  by neither.
Params: linked  the transaction it corrects or refunds, and the others that name
  that one so; more are passed over. May be NULL when linked_count is 0.
Errors: returns FF_NONE, FF_CORRECTS_LIVE, FF_NOT_PURCHASE, FF_VOID_FINAL,
  FF_REFUND_EARLY, FF_REFUND_OVER or FF_OVERFLOW.
*/
extern FaustusFault faustus_ledger_links_check(const FaustusTransaction *transaction, const FaustusTransaction *linked, uint32 linked_count);

/*
Summary: faustus_ledger_check_mark gives a transaction's lines with those a
  matching balance check covers marked: the account's and currency's that moved
  on or before `through`. A void transaction gets none, and neither does one that
  leaves the account as it was, such as a move: the bank has no entry of it.
Params: out_lines  out; transaction->line_count lines, for the `after` of a change
Returns: how many it newly marked; 0: nothing to write.
*/
extern uint32 faustus_ledger_check_mark(const FaustusTransaction *transaction, NexusUUID account, FaustusCurrency currency, FaustusDay through,
                                        FaustusLine *out_lines);

/*
Summary: faustus_ledger_entry_late says whether a transaction moved money of the
  account and currency before the day of their last check, so that the check did
  not see it if the transaction was entered after. What moved on the day itself
  may have moved after the check. A void transaction, and one that leaves the
  account as it was, moved none.
*/
extern boolean faustus_ledger_entry_late(const FaustusTransaction *transaction, NexusUUID account, FaustusCurrency currency, FaustusDay last_checked);

/* How far apart two likely duplicates may be. */
#define FAUSTUS_DUPLICATE_DAYS 3

/*
Summary: faustus_ledger_duplicate_check says whether two transactions look like
  one entered twice: a money line with the same account, currency and amount, at
  most FAUSTUS_DUPLICATE_DAYS apart, neither void.
*/
extern boolean faustus_ledger_duplicate_check(const FaustusTransaction *first, const FaustusTransaction *second);

/*
Summary: faustus_ledger_estimate_correct gives an estimated amount its real one.
Description:
  Sets lines[line_index] to amount and rescales the lines on the other side in
  proportion (faustus_money_apportion, ties by category), so the transaction
  still adds up, and clears FAUSTUS_LINE_ESTIMATED.
Params:
  lines   in and out; changed in place only on success
  amount  what was debited or credited, with the sign the line has
Errors: an index out of range, a sign turned round or a line with no other side
  is a programmer error (asserts).
  Returns FF_NONE, FF_NOT_ESTIMATED, FF_AMOUNT_ZERO or FF_OVERFLOW.
*/
extern FaustusFault faustus_ledger_estimate_correct(FaustusLine *lines, uint32 line_count, uint32 line_index, FaustusAmount amount);

/*
Summary: faustus_ledger_paying_change gives a purchase paid from another money
  account, which it may be until the money has left.
Description:
  The lines on `from` move to `into`. A counted `into` keeps their virtual
  account, or takes them under Unassigned when they had none; on one that is not
  counted they have none. A purchase that went through `into` no longer goes
  through any. The result is for the `after` of faustus_ledger_change_check,
  which says whether `into` takes it.
Params:
  out_transaction  out; the purchase with out_lines as its lines
  out_lines        out; purchase->line_count lines
Errors: returns FF_NONE, FF_SAME_PLACE, FF_ACCOUNT_UNKNOWN, FF_NOT_PURCHASE (nothing
  is spent in it) or FF_MONEY_LEFT.
*/
extern FaustusFault faustus_ledger_paying_change(const FaustusChart *chart, const FaustusTransaction *purchase, NexusUUID from, NexusUUID into,
                                                 FaustusTransaction *out_transaction, FaustusLine *out_lines);

/*
Summary: faustus_ledger_refund_lines gives the lines that return `amount` of a
  purchase to the categories and virtual accounts it was spent from, in
  proportion, into one money account.
Description:
  In proportion to what of each the refunds before it have left, so that
  refunding all of a purchase returns to each exactly what it gave. Money lines
  come first, one for each virtual account on a counted account and else one;
  then the lines of the categories. What was paid without a virtual account
  returns to Unassigned.
Params:
  purchase    the purchase refunded
  linked      the refunds already made of it; void ones and others are passed
    over. May be NULL when linked_count is 0.
  account     the money account the money comes back to
  moved       the day it arrived; FAUSTUS_DAY_NONE while it has not
  out_lines   out; up to capacity lines
  out_count   out; how many there are, or are needed
Errors: an amount of zero or less is a programmer error (asserts).
  Returns FF_NONE, FF_VOID_FINAL, FF_NOT_PURCHASE (no spending from money in
  one currency, or a refund itself), FF_STILL_ESTIMATED, FF_REFUND_OVER,
  FF_CAPACITY or FF_OVERFLOW.
*/
extern FaustusFault faustus_ledger_refund_lines(const FaustusTransaction *purchase, const FaustusTransaction *linked, uint32 linked_count,
                                                const FaustusAccount *account, FaustusAmount amount, FaustusDay moved, FaustusLine *out_lines,
                                                uint32 capacity, uint32 *out_count);

/* ---------------------------------------------------------------------------- */
/* BALANCES                                                                      */
/* ---------------------------------------------------------------------------- */

/*
Summary: balances of one owner's or all owners' transactions, as of one day.
Ownership: lives in the arena it was made in, and goes with it.
Thread-safety: one instance is used by one thread at a time.
*/
typedef struct FaustusBalances FaustusBalances;

/*
Summary: faustus_balances_create starts empty balances as of a day.
Description:
  A money line counts in its account's balance when it moved on or before as_of;
  until then it is pending. Every line of a transaction dated on or before as_of
  counts for its virtual account at once. A void transaction counts for nothing.
*/
extern FaustusBalances *faustus_balances_create(NexusDataArena *arena, FaustusDay as_of);

/*
Summary: faustus_balances_add counts a transaction; faustus_balances_remove takes
  the same one out again.
Errors: removing what was not added is a programmer error that is not detected.
  Returns FF_NONE, or FF_OVERFLOW with the balances unchanged.
*/
extern FaustusFault faustus_balances_add(FaustusBalances *balances, const FaustusTransaction *transaction);
extern FaustusFault faustus_balances_remove(FaustusBalances *balances, const FaustusTransaction *transaction);

/*
Summary: faustus_balances_add counting every line but those on some money
  accounts: for sums over the accounts an owner chose.
Params: accounts  those left out; may be NULL when account_count is 0
Returns: as faustus_balances_add.
*/
extern FaustusFault faustus_balances_add_without(FaustusBalances *balances, const FaustusTransaction *transaction, const NexusUUID *accounts,
                                                 uint32 account_count);
/* Summary: what an account holds; for a counted one, what the bank would say. */
extern FaustusAmount faustus_balances_account(const FaustusBalances *balances, NexusUUID account, FaustusCurrency currency);

/* Summary: what a virtual account has to spend. */
extern FaustusAmount faustus_balances_virtual(const FaustusBalances *balances, NexusUUID virtual_account, FaustusCurrency currency);

/*
Summary: a virtual account's part of one money account: what of it sits there,
  less what is still to leave from there, plus what is on its way. Below zero is
  money to move at the bank.
*/
extern FaustusAmount faustus_balances_share(const FaustusBalances *balances, NexusUUID account, NexusUUID virtual_account, FaustusCurrency currency);

/*
Summary: faustus_balances_pending gives what has not reached or left an account:
  in transit to it (above zero), and still to leave it (below zero).
*/
extern void faustus_balances_pending(const FaustusBalances *balances, NexusUUID account, FaustusCurrency currency, FaustusAmount *out_incoming,
                                     FaustusAmount *out_outgoing);

/*
Summary: one sum the balances hold.
Fields:
  virtual_account  nil on accounts that are not counted
  moved            what the account itself has
  pending          incoming and outgoing that has not moved, summed
  quantity         a holding's units
*/
typedef struct FaustusBalanceEntry {
  NexusUUID          account;
  NexusUUID          virtual_account;
  FaustusAmount      moved;
  FaustusAmount      pending;
  int64              quantity;
  FaustusCurrency    currency;
  FaustusAccountKind account_kind;
} FaustusBalanceEntry;

/*
Summary: faustus_balances_next lists the sums on the caller's money accounts,
  holdings and debts, in no order.
Params: cursor  in and out; 0 to begin
Returns: FALSE when there are no more.
*/
extern boolean faustus_balances_next(const FaustusBalances *balances, uint32 *cursor, FaustusBalanceEntry *out_entry);

/* Summary: a balance check: one money account and currency, against the bank's figure at the end of a day. */
typedef struct FaustusCheck {
  NexusUUID       account;
  FaustusCurrency currency;
  FaustusDay      day;
} FaustusCheck;

/*
Summary: faustus_ledger_balance_check compares the bank's figure with the books.
Description:
  A match is a difference of 0: the caller then marks the entries it covers
  (faustus_ledger_check_mark). A difference is the owner's to resolve: by leaving
  the account unchecked, or by booking it (faustus_ledger_difference_lines).
  Nothing is booked here.
Params:
  balances        every stored transaction, counted as of check->day
  bank            what the bank says the account held at the end of that day
  out_difference  out; the bank's figure less the books'; only on FF_NONE
Errors: returns FF_NONE, FF_DAY_FUTURE, FF_ACCOUNT_UNKNOWN, FF_CURRENCY_NOT_HELD or
  FF_OVERFLOW.
*/
extern FaustusFault faustus_ledger_balance_check(const FaustusChart *chart, const FaustusBalances *balances, const FaustusCheck *check,
                                                 FaustusAmount bank, FaustusDay today, FaustusAmount *out_difference);

/*
Summary: faustus_ledger_difference_lines gives the lines that book a difference
  no entry explains: money from Unassigned to the outside world, or from it,
  under no category, on the day of the check.
Params:
  check       one that faustus_ledger_balance_check accepted
  difference  what it gave, not 0
  out_lines   out; the account's line first
Errors: an account that is not in the chart, or a difference of 0 or of
  INT64_MIN_VAL, is a programmer error (asserts).
*/
extern void faustus_ledger_difference_lines(const FaustusChart *chart, const FaustusCheck *check, FaustusAmount difference, FaustusLine out_lines[2]);

/*
Summary: faustus_ledger_change_late says whether a write puts onto a checked
  account an entry that arrives after its check: the caller then marks the
  transaction FAUSTUS_TRANSACTION_LATE. It is accepted and stays unchecked.
Params:
  before  the transaction as stored; NULL for a new one
  after   as it will be stored
  checks  the balance checks made, in any order. May be NULL when check_count is 0.
Returns: TRUE when faustus_ledger_entry_late is true of `after` and not of
  `before` for one of them.
*/
extern boolean faustus_ledger_change_late(const FaustusTransaction *before, const FaustusTransaction *after, const FaustusCheck *checks,
                                          uint32 check_count);

/*
Summary: faustus_ledger_move_lines gives the lines of a move between two virtual
  accounts, choosing the money accounts.
Description:
  Two lines per money account used, adding up to zero on it. It takes from the
  open accounts holding the most of `from` first; what they do not cover stands
  on the open account with the most money, where `from` goes below zero. Ties go
  to the smallest ID. To make several moves, add each to the balances before
  asking for the next.
Params: day  the day of the move, which its lines carry as moved
Errors: an amount of zero or less is a programmer error (asserts).
  Returns FF_NONE, FF_SAME_PLACE, FF_NO_MONEY_ACCOUNT or FF_CAPACITY.
*/
extern FaustusFault faustus_ledger_move_lines(const FaustusChart *chart, const FaustusBalances *balances, NexusUUID from, NexusUUID into,
                                              FaustusAmount amount, FaustusCurrency currency, FaustusDay day, FaustusLine *out_lines, uint32 capacity,
                                              uint32 *out_count);

/*
Summary: faustus_balances_counted gives all the money in counted accounts, with
  what is in transit and less what is still to leave.
*/
extern FaustusAmount faustus_balances_counted(const FaustusBalances *balances, FaustusCurrency currency);

/*
Summary: faustus_ledger_transfer_lines gives the lines of a transfer between two
  money accounts.
Description:
  Between counted accounts the money keeps its virtual account: the one given,
  or, when it is nil, those holding the most of the source, as
  faustus_ledger_move_lines chooses. From an account that is not counted it
  arrives in the one given, or Unassigned.
  Closed virtual accounts are not chosen; what the others do not cover is
  Unassigned's. Lines of one virtual account stand together, the source first.
Params: left, arrived  each side's day; FAUSTUS_DAY_NONE while it has not happened
Errors: an amount of zero or less is a programmer error (asserts).
  Returns FF_NONE, FF_SAME_PLACE, FF_ACCOUNT_UNKNOWN or FF_CAPACITY.
*/
extern FaustusFault faustus_ledger_transfer_lines(const FaustusChart *chart, const FaustusBalances *balances, NexusUUID from, NexusUUID into,
                                                  NexusUUID virtual_account, FaustusAmount amount, FaustusCurrency currency, FaustusDay left,
                                                  FaustusDay arrived, FaustusLine *out_lines, uint32 capacity, uint32 *out_count);

/*
Summary: faustus_ledger_transfer_again gives the lines of a transfer that takes
  the place of `before`, keeping what its money was for: for a correction.
Description:
  The amount is split over the virtual accounts `before` took from `from`, or,
  from an account that is not counted, brought into `into`, in proportion
  (faustus_money_apportion): the same amount is split as it was. When `before`
  says nothing of that side, such as when another account now pays, out_count is
  0 and faustus_ledger_transfer_lines chooses anew.
Params:
  before         the transaction it replaces
  left, arrived  as for faustus_ledger_transfer_lines
Errors: an amount of zero or less is a programmer error (asserts). Returns
  FF_NONE, FF_SAME_PLACE, FF_ACCOUNT_UNKNOWN or FF_CAPACITY.
*/
extern FaustusFault faustus_ledger_transfer_again(const FaustusChart *chart, const FaustusTransaction *before, NexusUUID from, NexusUUID into,
                                                  FaustusAmount amount, FaustusCurrency currency, FaustusDay left, FaustusDay arrived,
                                                  FaustusLine *out_lines, uint32 capacity, uint32 *out_count);

/* The lines of a currency exchange. */
#define FAUSTUS_EXCHANGE_LINES 4u

/*
Summary: faustus_ledger_exchange_lines gives the lines of changing money of one
  currency into another, between two money accounts or on one.
Description:
  The source loses `sent`, the destination gains `received`, and two FAK_EXCHANGE
  lines make each currency add up to zero. A counted side takes the virtual
  account given, or Unassigned when it is nil.
Params:
  left, arrived  as for faustus_ledger_transfer_lines
  out_lines      out; FAUSTUS_EXCHANGE_LINES lines: source, destination, then
    the two of the exchange
Errors: an amount of zero or less, or one currency twice, is a programmer error
  (asserts).
  Returns FF_NONE or FF_ACCOUNT_UNKNOWN.
*/
extern FaustusFault faustus_ledger_exchange_lines(const FaustusChart *chart, NexusUUID from, NexusUUID into, NexusUUID virtual_account,
                                                  FaustusAmount sent, FaustusCurrency currency, FaustusAmount received,
                                                  FaustusCurrency received_currency, FaustusDay left, FaustusDay arrived,
                                                  FaustusLine out_lines[FAUSTUS_EXCHANGE_LINES]);

/*
Summary: faustus_ledger_moved_mark gives a transaction's lines with its money
  still to leave or arrive ticked off as moved on a day. A void transaction has
  none.
Params:
  account    only this money account's; nil: every one
  An estimate ticked off stands as it is (faustus_ledger_estimate_correct first).
  out_lines  out; transaction->line_count lines, for the `after` of a change
Returns: how many it newly marked; 0: nothing to write.
*/
extern uint32 faustus_ledger_moved_mark(const FaustusTransaction *transaction, NexusUUID account, FaustusDay day, FaustusLine *out_lines);

/* ---------------------------------------------------------------------------- */
/* PERIODS                                                                       */
/* ---------------------------------------------------------------------------- */

typedef enum FaustusRhythmUnit {
  FRU_DAYS,
  FRU_WEEKS,
  FRU_MONTHS,
  FRU_YEARS,
  FRU_MONTH_END, /* the last day of every `every`th month */

  FRU_COUNT
} FaustusRhythmUnit;

/*
Summary: something that repeats every `every` units from `start`. A budget
  period, an own period, a card cycle and a schedule are all one. every 0 is none.
  Occurrences are counted from start, so a clamped month end does not drift
  (see nexus_time_date_add_months).
*/
typedef struct FaustusRhythm {
  FaustusDay        start;
  uint32            every;
  FaustusRhythmUnit unit;
} FaustusRhythm;

/* Summary: the budget period in force from a day on; a changed start day adds one. */
typedef struct FaustusPeriodRule {
  FaustusRhythm rhythm; /* FRU_WEEKS or FRU_MONTHS */
  FaustusDay    from;
} FaustusPeriodRule;

/* Summary: one stretch of days, both ends included. */
typedef struct FaustusPeriod {
  FaustusDay first;
  FaustusDay last;
} FaustusPeriod;

/*
Summary: faustus_period_containing gives the budget period a day is in.
Description:
  A period starts on every occurrence of the rule's rhythm, before its start too:
  a monthly one that starts on a 31st starts on the last day of a shorter month.
  A later rule is a change made on its `from`. The period open on that day keeps
  its first day and ends the day before the new rhythm next comes round, on
  `from` or later, however long or short that leaves it. A further change before
  then replaces the earlier one. The first rule's `from` is not read.
Params: rules  ordered by from, at least one
Returns: FF_NONE, or a fault (Errors).
Errors: no rule is a programmer error (asserts). Returns FF_RHYTHM_INVALID for a
  rule that is not every one or more weeks or months; FF_OVERFLOW for a day or
  period outside the years 0000 to 9999.
*/
extern FaustusFault faustus_period_containing(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay day, FaustusPeriod *out_period);

/*
Summary: how many periods of a rhythm start within the stretch.
Description: none starts before the rhythm's own start; every 0 has none.
Params: rhythm, stretch  in the years 0000 to 9999, more than a period from their ends
Errors: a day outside them is a programmer error (asserts).
*/
extern uint32 faustus_period_starts(const FaustusRhythm *rhythm, FaustusPeriod stretch);

/*
Summary: faustus_period_year lists the budget periods that start within 12 months
  of a day, which is what "a year" means to every rule.
Description: the day is within; the same day 12 months later is not. To count the
  open period too, give its first day.
Params:
  rules       as faustus_period_containing takes them
  out_count   out; how many start within the 12 months
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_RHYTHM_INVALID, FF_OVERFLOW, or FF_CAPACITY, with out_periods
  then holding the first `capacity` of them and out_count all.
*/
extern FaustusFault faustus_period_year(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay from, FaustusPeriod *out_periods,
                                        uint32 capacity, uint32 *out_count);

typedef enum FaustusView {
  FV_WEEK,
  FV_MONTH,
  FV_QUARTER,
  FV_YEAR,

  FV_COUNT
} FaustusView;

/*
Summary: how many budget periods there are from `period` through the one holding
  a day; 1 for a day before its end.
Returns: FF_NONE, or a fault (Errors).
Errors: returns what faustus_period_containing says, or FF_OVERFLOW past 1200
  periods.
*/
extern FaustusFault faustus_period_until(const FaustusPeriodRule *rules, uint32 rule_count, FaustusPeriod period, FaustusDay day, uint32 *out_count);

/*
Summary: an amount per `from` shown per week, month and so on, by year average.
Description: a year is 12 months, 4 quarters, 52 weeks and 364 days, so that a
  week is 12/52 of a month. Rounded half away from zero. Only what is shown
  changes: no rule works with the result.
Returns: FF_NONE, or a fault (Errors).
Errors: a view that is none is a programmer error (asserts). Returns
  FF_RHYTHM_INVALID or FF_OVERFLOW.
*/
extern FaustusFault faustus_period_view_amount(FaustusAmount amount, const FaustusRhythm *from, FaustusView view, FaustusAmount *out_amount);

/* ---------------------------------------------------------------------------- */
/* WATERFALL                                                                     */
/* ---------------------------------------------------------------------------- */

typedef struct FaustusLayer {
  NexusUUID id;
  uint32    rank; /* lower is filled first */
} FaustusLayer;

typedef enum FaustusBucketKind {
  FBK_FIXED,     /* amount */
  FBK_PERCENT,   /* points of what entered the layer, or of income */
  FBK_FILL,      /* what fills its virtual account to the target */
  FBK_BY_DATE,   /* what reaches the target by its date */
  FBK_BILLS,     /* cover the bills */
  FBK_REMAINDER, /* what is left, by weight */

  FBK_COUNT
} FaustusBucketKind;

/*
Summary: a rule saying how much goes to a virtual account.
Fields:
  amount      FBK_FIXED: what it asks; FBK_BILLS: the most it asks a budget
    period, 0 is no such limit
  points      FBK_PERCENT: hundredths of a percent; FBK_BILLS: the limit as
    that share, as FBK_PERCENT reads it, 0 is none. Not with an amount
  of_income   FBK_PERCENT and a FBK_BILLS limit: of the period's income
  weight      FBK_REMAINDER: its share among them; 0 is 1
  own_period  every 0: the budget period
*/
typedef struct FaustusBucket {
  NexusUUID id;
  NexusUUID layer;
  NexusUUID virtual_account;

  FaustusRhythm own_period;
  FaustusAmount amount;
  FaustusAmount minimum;

  uint32            points;
  uint32            weight;
  uint32            priority; /* higher fills first within its layer */
  FaustusBucketKind kind;
  boolean           of_income;
} FaustusBucket;

/* Summary: what a virtual account should hold, optionally by a day. */
typedef struct FaustusTarget {
  NexusUUID     virtual_account;
  FaustusAmount amount;
  FaustusDay    by;
} FaustusTarget;

typedef enum FaustusLeftover {
  FL_DEFAULT,
  FL_RETURN,
  FL_KEEP,
  FL_MOVE, /* to another virtual account */

  FL_COUNT
} FaustusLeftover;

/* Summary: what happens to a virtual account's unspent money. */
typedef struct FaustusLeftoverRule {
  NexusUUID       virtual_account;
  NexusUUID       to;
  FaustusLeftover rule;
} FaustusLeftoverRule;

/*
Summary: the budget's rules, as stored or as a preview or draft has them.
Fields:
  periods  the budget period rules, as faustus_period_containing takes them;
    needed for a dated target and a bucket with its own period
*/
typedef struct FaustusRules {
  const FaustusLayer        *layers;
  const FaustusBucket       *buckets;
  const FaustusTarget       *targets;
  const FaustusLeftoverRule *leftovers;
  const FaustusPeriodRule   *periods;

  uint32 layer_count;
  uint32 bucket_count;
  uint32 target_count;
  uint32 leftover_count;
  uint32 period_count;

  FaustusCurrency currency; /* the primary one */
} FaustusRules;

/*
Summary: faustus_waterfall_rules_check says what does not fit: an unknown layer
  or virtual account, a bucket feeding Unassigned or a closed virtual account, an
  amount below zero, a cover-the-bills limit both fixed and in percent, over 100
  percent, below the bucket's minimum or in percent beside one, a layer over 100 percent, a missing target, an own period
  on a bucket that is not fixed, leftovers moved to nowhere or to an account that
  does not keep its own.
Params: out_index  out, may be NULL; the bucket at fault
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_RULE_REFERENCE, FF_RULE_AMOUNT, FF_PERCENTAGE_OVER,
  FF_SAME_PLACE, FF_VIRTUAL_ACCOUNT_UNKNOWN, FF_ACCOUNT_CLOSED,
  FF_TARGET_MISSING, FF_RHYTHM_INVALID or FF_LEFTOVER_CHAIN.
*/
extern FaustusFault faustus_waterfall_rules_check(const FaustusRules *rules, const FaustusChart *chart, uint32 *out_index);

/*
Summary: a period's figures for one virtual account.
Fields:
  before_spending  what it holds at the period's end without this period's
    spending, what the waterfall moved for the period included
  divided          what the waterfall has already moved to it for this period
  spent            what left it this period for spending or investing, refunds
    taken off
  since            the day its leftovers were last due: the period's first day,
    or that of the latest of its own periods that began within it
  unspent          what its leftover rule is to take out: what it held when
    `since` began, less what is reserved for the own periods still to start; 0
    when it keeps its own, the period is not the current one, or an own period
    longer than the budget's has not ended in it yet
  carried          what the leftover moves recorded since then have moved to it,
    below zero when out of it
  moved            what the owner's own moves of this period moved to it, which
    no rule counts before the next period
*/
typedef struct FaustusFigure {
  NexusUUID     virtual_account;
  FaustusAmount before_spending;
  FaustusAmount divided;
  FaustusAmount spent;
  FaustusDay    since;
  FaustusAmount unspent;
  FaustusAmount carried;
  FaustusAmount moved;
} FaustusFigure;

/*
Summary: a bill the period must cover.
Fields:
  amount   all of it, what of it was paid this period included
  due      the earliest bill takes the money already set aside first
  periods  over how many budget periods, this one included, what the money does
    not cover is spread; 0 is 1
*/
typedef struct FaustusBill {
  NexusUUID     virtual_account;
  FaustusAmount amount;
  FaustusDay    due;
  uint32        periods;
} FaustusBill;

/*
Summary: what the waterfall divides, and what it looks at. A preview may fill it
  by hand, with a typed income.
*/
typedef struct FaustusPeriodFigures {
  FaustusPeriod        period;
  FaustusAmount        income;
  FaustusAmount        returned;
  const FaustusFigure *accounts;
  const FaustusBill   *bills;
  uint32               account_count;
  uint32               bill_count;
} FaustusPeriodFigures;

/* Summary: the accumulator of a period's figures, from the ledger. */
typedef struct FaustusFigures FaustusFigures;

/*
Summary: faustus_figures_create starts the figures of a period.
Description:
  A transaction counts in the period of its `period` day, or of its day when it
  has none. The income is the arrived money on Unassigned of the transactions
  with FAUSTUS_TRANSACTION_DIVIDE, returned money that of those with
  FAUSTUS_TRANSACTION_RETURN. Only rules->currency counts.
Params:
  rules   kept by the accumulator: they must outlive it
  period  a budget period
  today   leftovers are only due in the period that holds it
*/
extern FaustusFigures *faustus_figures_create(NexusDataArena *arena, const FaustusRules *rules, FaustusPeriod period, FaustusDay today);

/*
Summary: faustus_figures_add counts a transaction in the figures.
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_OVERFLOW, with the figures unchanged.
*/
extern FaustusFault faustus_figures_add(FaustusFigures *figures, const FaustusTransaction *transaction);

/* Summary: an upcoming bill the period must cover. */
extern void faustus_figures_bill_add(FaustusFigures *figures, const FaustusBill *bill);

/*
Summary: faustus_figures_get gives the figures so far.
Returns: the figures; the accumulator's, until the next add.
*/
extern const FaustusPeriodFigures *faustus_figures_get(const FaustusFigures *figures);

/* No limit on a share: what FaustusBucketShare.limit holds for a bucket without one. */
#define FAUSTUS_UNCAPPED (-1)

/* Summary: what is so of a bucket's share. */
typedef enum FaustusShareFlag {
  FAUSTUS_SHARE_DATE_UNMET = 1 /* the target's date can no longer be met */
} FaustusShareFlag;

/*
Summary: what one bucket asked and got.
Fields:
  limit   what a FBK_BILLS bucket's limit comes to this period, else
    FAUSTUS_UNCAPPED
  needed  FBK_BILLS: what the bills of its account ask, before the limit and
    whatever its other buckets give, else 0
  over    FBK_BILLS with a limit: what of needed neither the limit nor what the
    account's other buckets were given covers, else 0
*/
typedef struct FaustusBucketShare {
  NexusUUID     bucket;
  NexusUUID     virtual_account; /* the bucket's */
  FaustusAmount asked;
  FaustusAmount given;
  FaustusAmount limit;
  FaustusAmount needed;
  FaustusAmount over;
  uint32        flags;
} FaustusBucketShare;

/*
Summary: faustus_waterfall_leftover gives what happens to a virtual account's
  unspent money: the owner's rule, or by default FL_RETURN for an account a
  bucket feeds that has no target and no cover-the-bills bucket, else FL_KEEP.
Params: out_to  out, may be NULL; FL_MOVE: where to, else nil
Returns: FL_RETURN, FL_KEEP or FL_MOVE.
*/
extern FaustusLeftover faustus_waterfall_leftover(const FaustusRules *rules, NexusUUID virtual_account, NexusUUID *out_to);

/*
Summary: faustus_waterfall_divide divides a period's money over the buckets.
Description:
  Every minimum is reserved first: when they are more than the money, the higher
  layer's is filled first, then the higher priority's. Then each layer, the
  lowest rank first, takes from what those above left. In a layer the higher
  priority is filled first and equal priorities share in proportion to what they
  still ask; what is left goes to its remainder buckets by weight. A percentage
  rounds down and is of the money its layer has, which is without what is
  reserved for lower layers, or of the income. A remainder's minimum is reserved
  like any other, and its share comes on top.
    The same result whatever order the rules are listed in; never more than
  income plus returned, and nothing when that is below zero; what no bucket
  takes stays undivided.
    Leftover moves not yet recorded count as made: what returns is part of the
  money divided. A target and cover the bills measure what an account held before
  this period's spending, division and own moves; a later bucket on the account
  asks only for what the others did not give, and none reserves a minimum beyond
  that. A dated target asks for what is missing divided by the budget periods
  from this one through the one holding the date, rounded up, and is flagged
  FAUSTUS_SHARE_DATE_UNMET when the last of them gets less.
    Cover the bills with a limit never asks or gets more than it, its minimum
  included; the rest passes down. A limit in percent rounds down and is of what
  a percentage of its layer would be of. It reserves nothing, does not count
  towards the layer's 100 percent and goes with no minimum.
    A fixed bucket with its own period asks once for every own period starting
  in the budget period when that is the shorter one, and else its share by
  length, rounded up.
Params: out_shares  out; rules->bucket_count of them, in the order of the
  buckets. asked is what the rule asks, at least the minimum; of a remainder, what
  it is given when that is more.
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_OVERFLOW, or what rules_check would say without a chart.
*/
extern FaustusFault faustus_waterfall_divide(const FaustusRules *rules, const FaustusPeriodFigures *figures, FaustusBucketShare *out_shares);

/* Summary: an amount to move between virtual accounts. */
typedef struct FaustusMove {
  NexusUUID     from;
  NexusUUID     to;
  FaustusAmount amount;
} FaustusMove;

/*
Summary: faustus_waterfall_difference gives the moves that make what was already
  divided match the shares.
Description:
  One move for each virtual account whose shares add up to other than its
  divided: from Unassigned, or back to it, in the order of the virtual accounts'
  IDs.
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_OVERFLOW, or FF_CAPACITY with out_moves then holding the
  first `capacity` of them and out_count all.
*/
extern FaustusFault faustus_waterfall_difference(const FaustusPeriodFigures *figures, const FaustusBucketShare *shares, uint32 share_count,
                                                 FaustusMove *out_moves, uint32 capacity, uint32 *out_count);

/*
Summary: the leftover moves still to make for what was unspent when the period,
  or an account's own period, began: back to Unassigned, or to the account its
  rule names, in the order of the IDs of the accounts they are taken from.
Description: the caller records them with FAUSTUS_TRANSACTION_RETURN and
  `period` set to the `since` of the figure they are taken from.
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_OVERFLOW, or FF_CAPACITY as faustus_waterfall_difference.
*/
extern FaustusFault faustus_waterfall_leftovers(const FaustusRules *rules, const FaustusPeriodFigures *figures, FaustusMove *out_moves,
                                                uint32 capacity, uint32 *out_count);

/*
Summary: faustus_waterfall_returned gives what returns to Unassigned to be
  divided: what is recorded as returned, and the leftover moves still to record.
Params: moves  those faustus_waterfall_leftovers gave of the figures
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_OVERFLOW.
*/
extern FaustusFault faustus_waterfall_returned(const FaustusPeriodFigures *figures, const FaustusMove *moves, uint32 move_count,
                                               FaustusAmount *out_returned);

/* ---------------------------------------------------------------------------- */
/* CLOSING A PERIOD                                                              */
/* ---------------------------------------------------------------------------- */

/*
A closed period is kept by the caller as its figures and shares were when it was
closed. Nothing divides it again; what reaches it afterwards counts in the open
period, or shows as an adjustment to it.
*/

/* Returns: whether a day is in one of the closed periods. */
extern boolean faustus_closing_is_closed(const FaustusPeriod *closed, uint32 closed_count, FaustusDay day);

/*
Summary: faustus_closing_check says whether a period may be closed today.
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_PERIOD_RUNNING for a period that is not over;
  FF_PERIOD_CLOSED for one that shares a day with a closed period.
*/
extern FaustusFault faustus_closing_check(const FaustusPeriod *closed, uint32 closed_count, FaustusPeriod period, FaustusDay today);

/*
Summary: faustus_closing_route sets the period money to divide counts in, so that
  a closed period receives none.
Description:
  Applies to a transaction with FAUSTUS_TRANSACTION_DIVIDE and arrived money on
  Unassigned. Late income counts in the period holding today. A rewrite or a
  correction of income that counted in a closed period keeps counting there, and
  the difference shows among faustus_closing_adjustments. A correction of income
  that counted in an open period stays in it when its day is in a closed one.
Params:
  before  the transaction as it was stored, or the one `entry` corrects; NULL for
          a new one
  entry   in and out; only its period is written
Returns: FF_NONE, or a fault (Errors).
Errors: returns what faustus_period_containing says.
*/
extern FaustusFault faustus_closing_route(const FaustusPeriodRule *rules, uint32 rule_count, const FaustusPeriod *closed, uint32 closed_count,
                                          const FaustusTransaction *before, FaustusTransaction *entry, FaustusDay today);

/*
Summary: what has happened to a closed period since it was closed: for a virtual
  account, what its balance got from it (below zero: more was spent); for
  Unassigned, how much more income it now has.
*/
typedef struct FaustusAdjustment {
  NexusUUID     virtual_account;
  FaustusAmount amount;
} FaustusAdjustment;

/*
Summary: faustus_closing_adjustments compares a closed period's figures as they
  were kept with those of the books now.
Params:
  kept  the figures when it was closed
  now   the figures of the same period from every transaction as stored now
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_OVERFLOW, or FF_CAPACITY with out_adjustments then holding
  the first `capacity` of them and out_count all; in the order of the IDs, those
  that changed nothing left out.
*/
extern FaustusFault faustus_closing_adjustments(const FaustusPeriodFigures *kept, const FaustusPeriodFigures *now, FaustusAdjustment *out_adjustments,
                                                uint32 capacity, uint32 *out_count);

/* ---------------------------------------------------------------------------- */
/* RULE CHANGES                                                                  */
/* ---------------------------------------------------------------------------- */

typedef enum FaustusRuleKind {
  FRK_LAYER,
  FRK_BUCKET,
  FRK_GOAL, /* a virtual account's target and leftover rule */

  FRK_COUNT
} FaustusRuleKind;

/*
Summary: one rule as it is on one side of a change.
Fields:
  id        the layer's or bucket's, or the goal's virtual account; set also when
            the rule is not there
  layer     FRK_LAYER
  bucket    FRK_BUCKET
  target    FRK_GOAL; an amount of 0 is no target
  leftover  FRK_GOAL; FL_DEFAULT is no choice
*/
typedef struct FaustusRuleState {
  NexusUUID           id;
  FaustusLayer        layer;
  FaustusBucket       bucket;
  FaustusTarget       target;
  FaustusLeftoverRule leftover;
  boolean             is_there;
} FaustusRuleState;

/*
Summary: a change of the rules that holds from a period on.
Fields:
  from     the first day of the first period it holds for
  order    among changes of the same `from`, the lower came first
  applied  the current rules have it already; else it is still to come
*/
typedef struct FaustusRuleChange {
  FaustusRuleState before;
  FaustusRuleState after;
  FaustusDay       from;
  uint32           order;
  FaustusRuleKind  kind;
  boolean          applied;
} FaustusRuleChange;

/*
Summary: faustus_rules_from gives the period a rule change made today applies from.
Params: day  any day of the period asked for; FAUSTUS_DAY_NONE: the current one
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_RULE_PAST for a period before the current one, or what
  faustus_period_containing says.
*/
extern FaustusFault faustus_rules_from(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay day, FaustusDay today, FaustusDay *out_from);

/*
Summary: faustus_rules_at gives the rules of the period that begins on a day.
Description:
  The current rules, with every applied change from a later day taken back, and
  every one still to come from that day or earlier made. Periods and currency are
  the current ones. Whether the result fits is faustus_waterfall_rules_check's to
  say.
Params:
  now         the current rules
  changes     in any order
  out_rules   out; its arrays are in the arena, those of `now` are not kept
*/
extern void faustus_rules_at(NexusDataArena *arena, const FaustusRules *now, const FaustusRuleChange *changes, uint32 change_count, FaustusDay first,
                             FaustusRules *out_rules);

/* ---------------------------------------------------------------------------- */
/* SCHEDULES                                                                     */
/* ---------------------------------------------------------------------------- */

typedef enum FaustusWeekendShift {
  FWS_NONE,
  FWS_BEFORE, /* the Friday before */
  FWS_AFTER,  /* the Monday after */

  FWS_COUNT
} FaustusWeekendShift;

/*
As a schedule's end: it was cancelled before its first payment, so the rhythm
names none. No date has this number.
*/
#define FAUSTUS_DAY_NEVER ((FaustusDay)(INT64_MIN_VAL + 1))

/*
Summary: something that repeats.
Fields:
  to_account       a transfer's receiving account; else nil
  virtual_account  whose money it is, on a counted account; nil: Unassigned
  category         nil for none; unused by a transfer
  rhythm           its occurrences are numbered from rhythm.start, the first; every
                   one or more
  amount           above zero; from account to to_account or the outside
  income           money comes in to account instead; with a to_account only when it repays
  end              the last day the rhythm may name, FAUSTUS_DAY_NONE or FAUSTUS_DAY_NEVER
  count            how many times, or 0 for no limit
  estimated        the amount is a guess: a payment of another amount settles it too
*/
typedef struct FaustusSchedule {
  NexusUUID id;
  NexusUUID party;
  NexusUUID account;
  NexusUUID to_account;
  NexusUUID virtual_account;
  NexusUUID category;

  FaustusRhythm   rhythm;
  FaustusAmount   amount;
  FaustusCurrency currency;

  FaustusDay          end;
  uint32              count;
  FaustusWeekendShift shift;
  boolean             estimated;
  boolean             income;
  boolean             repays; /* to_account is a debt: its payment repays it and is a bill; with income, a claim that pays back into account */
} FaustusSchedule;

/* Summary: a schedule's amount from a day on. It may be ahead. */
typedef struct FaustusPrice {
  FaustusDay    from;
  FaustusAmount amount;
} FaustusPrice;

/*
Summary: one occurrence: an expected payment.
Description:
  Open while something of it is still to pay (faustus_schedule_lacking).
  As an entry of FaustusCommitment.kept it is what the caller stores of an
  occurrence: there a day of FAUSTUS_DAY_NONE and an amount of 0 say "as the
  schedule has it", so that a later price or weekend rule still reaches it.
Fields:
  due      the rhythm's day, which names the occurrence
  day      when it is expected: due after the weekend shift, or as changed
  amount   what is expected
  settled  how much of it has been paid
  skipped  it will not be paid
  closed   nothing more is due, however much was settled: the owner paid another
           amount once, or an estimate came to less
*/
typedef struct FaustusExpected {
  NexusUUID     schedule;
  FaustusDay    due;
  FaustusDay    day;
  FaustusAmount amount;
  FaustusAmount settled;
  boolean       skipped;
  boolean       closed;
} FaustusExpected;

/* Summary: what is still to pay of an occurrence; 0 when it is settled or skipped. */
static NEXUS_MAYBE_UNUSED FaustusAmount faustus_schedule_lacking(const FaustusExpected *expected) {
  if (expected->skipped || expected->closed || expected->settled >= expected->amount) {
    return 0;
  }

  return expected->amount - expected->settled;
}

/* Summary: how much of a transaction of a day settles an occurrence. */
typedef struct FaustusPayment {
  NexusUUID     schedule;
  FaustusDay    due;
  FaustusDay    day;
  FaustusAmount amount;
} FaustusPayment;

/*
Summary: a schedule with what has happened to it.
Fields:
  prices  in any order; before the first one the schedule's own amount holds
  kept    the occurrences the caller stores: changed, skipped or settled, in part
          or whole; each replaces the one with its `due`
*/
typedef struct FaustusCommitment {
  const FaustusSchedule *schedule;
  const FaustusPrice    *prices;
  const FaustusExpected *kept;
  uint32                 price_count;
  uint32                 kept_count;
  FaustusDay             since; /* cover the bills asks for no occurrence before it */
} FaustusCommitment;

/*
Summary: faustus_schedule_check says whether a schedule can be followed.
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_RHYTHM_INVALID for every 0, a start outside the years 0000 to
  9999 or an end before it; FF_AMOUNT_ZERO for an amount of 0 or less;
  FF_SAME_PLACE for a transfer to its own account or one that is income.
*/
extern FaustusFault faustus_schedule_check(const FaustusSchedule *schedule);

/*
Summary: faustus_schedule_expected lists the occurrences due within from..through,
  earliest first.
Description:
  A day the rhythm names, not the shifted one, decides what is within, and what
  `end` allows. A kept occurrence within is listed even when the rhythm no longer
  names its due, since it happened.
Returns: FF_NONE, or a fault (Errors).
Errors: returns what faustus_schedule_check says, FF_OVERFLOW for a from or
  through outside the calendar, or FF_CAPACITY with out_count saying how many
  there are.
*/
extern FaustusFault faustus_schedule_expected(const FaustusCommitment *commitment, FaustusDay from, FaustusDay through, FaustusExpected *out_expected,
                                              uint32 capacity, uint32 *out_count);

/*
Summary: faustus_schedule_expected into a list of the arena's, as long as it has to be.
Params:
  with_overdue  also lists the kept occurrences due before commitment->since,
                which the schedule expected before its days changed
  out_expected  NULL when nothing could be listed
Returns: FF_NONE, or what faustus_schedule_expected says.
*/
extern FaustusFault faustus_schedule_expected_list(NexusDataArena *arena, const FaustusCommitment *commitment, FaustusDay from, FaustusDay through,
                                                   boolean with_overdue, FaustusExpected **out_expected, uint32 *out_count);

/* The lines of a schedule's payment. */
#define FAUSTUS_SCHEDULE_LINES 2u

/*
Summary: faustus_schedule_lines gives the lines of paying (or receiving) a
  schedule's amount on a day, for the one action that settles.
Description:
  A counted account's line takes the schedule's virtual account, or Unassigned
  when it names none. The money has moved on that day.
Returns: FF_NONE, or a fault (Errors).
Errors: an amount of zero or less is a programmer error (asserts). Returns
  FF_ACCOUNT_UNKNOWN when the chart lacks an account. The ledger's own checks
  still apply to the transaction made of them.
*/
extern FaustusFault faustus_schedule_lines(const FaustusSchedule *schedule, const FaustusChart *chart, FaustusAmount amount, FaustusDay day,
                                           FaustusLine out_lines[FAUSTUS_SCHEDULE_LINES]);

/*
Summary: faustus_schedule_paid gives how much a transaction pays of a schedule:
  what its money lines on the schedule's account say, in its currency and
  direction (and into to_account for a transfer); 0 when it does not fit, a void
  one among them. A line of another currency counts with its billed_amount when
  that is in the schedule's.
*/
extern FaustusAmount faustus_schedule_paid(const FaustusSchedule *schedule, const FaustusTransaction *transaction);

/*
Summary: faustus_schedule_settle_check says whether `amount` of a transaction may
  settle an occurrence.
Params: linked  how much of the transaction already settles other occurrences
Returns: FF_NONE, or a fault (Errors).
Errors: an amount of zero or less, or a linked one below zero, is a programmer
  error (asserts). Returns FF_NOT_OPEN when nothing is still to pay;
  FF_SETTLE_UNFIT when the transaction does not pay this schedule;
  FF_SETTLE_OVER when it does not hold that amount beside what is linked.
*/
extern FaustusFault faustus_schedule_settle_check(const FaustusSchedule *schedule, const FaustusExpected *expected,
                                                  const FaustusTransaction *transaction, FaustusAmount linked, FaustusAmount amount);

/* How far from its day a transaction may be to look like an occurrence's payment. */
#define FAUSTUS_SCHEDULE_MATCH_DAYS 5

/*
Summary: faustus_schedule_match says whether a transaction looks like it settles
  an open occurrence, for a proposed link.
Description:
  It pays the schedule (faustus_schedule_paid), is within
  FAUSTUS_SCHEDULE_MATCH_DAYS of the expected day, names no other party, and is
  what is still to pay; or within a quarter of it when the amount is estimated or
  both name the same party.
*/
extern boolean faustus_schedule_match(const FaustusSchedule *schedule, const FaustusExpected *expected, const FaustusTransaction *transaction);

/*
Summary: faustus_schedule_bills lists what cover the bills must cover in a budget
  period.
Description:
  A bill belongs to the period it was paid in, or else to the one it is due in,
  an overdue one to the current period, one expected before `since` among them.
  It is asked for in full. For a schedule that repeats less often than both the
  budget period and a month, and has no bill in this one,
  the next open occurrence is spread over the periods from this one through the
  one holding its day. Income, transfers and schedules that name no virtual
  account are no bills.
Params: payments  what settled occurrences, in any order
Returns: FF_NONE, or a fault (Errors).
Errors: no period rule is a programmer error (asserts). Returns what
  faustus_schedule_expected or faustus_period_containing says, or FF_CAPACITY
  with out_bills then holding the first `capacity` of them and out_count all.
*/
extern FaustusFault faustus_schedule_bills(const FaustusCommitment *commitments, uint32 commitment_count, const FaustusPayment *payments,
                                           uint32 payment_count, const FaustusPeriodRule *rules, uint32 rule_count, FaustusPeriod period,
                                           FaustusBill *out_bills, uint32 capacity, uint32 *out_count);

/* Summary: what one virtual account gets and keeps in one period of a forecast. */
typedef struct FaustusForecast {
  NexusUUID     virtual_account;
  FaustusAmount given;
  /* Of period 0, after the moves still to make; of a coming one, at its end. */
  FaustusAmount balance;
  FaustusAmount missing; /* below zero, or short of a target whose date is in the period */
  uint32        period;  /* 0 is `now`'s, 1 the one after it */
} FaustusForecast;

/*
Summary: faustus_waterfall_forecast gives the running period and the coming ones
  under some rules and changes to them, for the preview of a rule change or a
  draft.
Description:
  Each period divides under its own rules (faustus_rules_at). Period 0 divides
  `now`, and its balance is what the account holds once those moves are made. A
  coming period divides `income` and the amounts on its days; a virtual account
  whose money returns is taken as fully spent, leftovers that move are moved, and
  the others pay only their schedules' occurrences, the ones of `now` still open
  included.
Params:
  rules        the current rules; their periods say which periods come
  changes      as faustus_rules_at takes them
  now          the running period's figures; a preview may put a typed income in
  payments     what settled occurrences, as faustus_schedule_bills takes them
  amounts      assumed single incomes (above zero) and costs of the income; may
               be NULL when its count is 0
  income       what each coming period receives
  periods      how many coming periods follow period 0
  out_forecast out; by period, then in the order of the virtual accounts' IDs
Returns: FF_NONE, or a fault (Errors).
Errors: returns what faustus_waterfall_divide or the schedules say, or
  FF_CAPACITY with out_count saying how many there are.
*/
extern FaustusFault faustus_waterfall_forecast(const FaustusRules *rules, const FaustusRuleChange *changes, uint32 change_count,
                                               const FaustusPeriodFigures *now, const FaustusCommitment *commitments, uint32 commitment_count,
                                               const FaustusPayment *payments, uint32 payment_count, const FaustusSingle *amounts,
                                               uint32 amount_count, FaustusAmount income, uint32 periods, FaustusForecast *out_forecast,
                                               uint32 capacity, uint32 *out_count);

/* ---------------------------------------------------------------------------- */
/* SUBSCRIPTIONS                                                                 */
/* ---------------------------------------------------------------------------- */

/*
Summary: a subscription's terms. The subscription itself is a schedule.
Fields:
  notice    how long before a renewal it must be cancelled; every and unit,
            start unused; every 0: no notice period
  renewal   how often it renews again after term_end; every and unit, start
            unused; every 0: once, after which it can be ended at any time
  term_end  the day the trial or minimum term is over, or it next renews: the
            first day of the term that is to be stopped; FAUSTUS_DAY_NONE: none
*/
typedef struct FaustusSubscription {
  FaustusRhythm notice;
  FaustusRhythm renewal;
  FaustusDay    term_end;
} FaustusSubscription;

/*
Summary: faustus_subscription_cancel_by gives the next renewal that can still be
  stopped and the last day to cancel it.
Description:
  That day is the notice period before the renewal, less one day; where a month
  is shorter it comes out early, never late. Renewals are counted from term_end,
  so a month end does not drift.
Params:
  today         the first renewal with a last day on or after it is given
  out_renews    out; FAUSTUS_DAY_NONE when no date binds any more
  out_cancel_by out; as out_renews
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_RHYTHM_INVALID for a period in month ends or an unknown unit;
  FF_OVERFLOW outside the calendar.
*/
extern FaustusFault faustus_subscription_cancel_by(const FaustusSubscription *subscription, FaustusDay today, FaustusDay *out_renews,
                                                   FaustusDay *out_cancel_by);

/* Summary: what something that repeats costs. */
typedef struct FaustusCost {
  FaustusDay    next; /* the next day that is still to be paid; FAUSTUS_DAY_NONE: no more */
  FaustusAmount amount;
  FaustusAmount per_month;
  FaustusAmount per_year;
} FaustusCost;

/*
Summary: faustus_subscription_cost gives the next payment of a commitment from a
  day on and what its amount comes to per month and year, by year average
  (faustus_period_view_amount).
Description: money in, a transfer and a schedule with nothing more to pay cost
  nothing: next is FAUSTUS_DAY_NONE and every amount 0.
Returns: FF_NONE, or a fault (Errors).
Errors: returns what faustus_schedule_check says, or FF_OVERFLOW.
*/
extern FaustusFault faustus_subscription_cost(const FaustusCommitment *commitment, FaustusDay today, FaustusCost *out_cost);

/*
Summary: faustus_subscription_later_charge says whether a transaction looks like
  a charge for something that was cancelled.
Description:
  It pays the schedule (faustus_schedule_paid) after the last payment, or, when
  none was to follow, on or after the day it was cancelled. Where the schedule
  names a party the transaction names it too and is within a quarter of the
  amount; else it is the amount exactly. A day within
  FAUSTUS_SCHEDULE_MATCH_DAYS of the last payment is that payment. A charge the
  caller has linked to a payment is the caller's to leave out.
Params:
  last       the last payment's day, or FAUSTUS_DAY_NONE
  cancelled  the day it was cancelled
  amount     what it asked then
*/
extern boolean faustus_subscription_later_charge(const FaustusSchedule *schedule, FaustusDay last, FaustusDay cancelled, FaustusAmount amount,
                                                 const FaustusTransaction *transaction);

/*
Summary: faustus_subscription_freed gives how much of the money set aside a
  cancelled schedule no longer needs, to offer a move of it. It moves nothing.
Description:
  What the schedule's virtual account holds beyond what the other payments from
  it due around now (31 days either side of today, none after the first payment
  that will not come) still lack, and no more than that first payment. 0 for Unassigned money and for money in or a transfer.
Params:
  commitments  all of them, the cancelled one as it was before it ended
  cancelled    its index
  last         the rhythm's day of its last payment, or FAUSTUS_DAY_NONE
  held         what its virtual account holds in its currency
Returns: FF_NONE, or a fault (Errors).
Errors: a cancelled that is none of the commitments is a programmer error
  (asserts). Returns what faustus_schedule_check says, or FF_OVERFLOW.
*/
extern FaustusFault faustus_subscription_freed(const FaustusCommitment *commitments, uint32 commitment_count, uint32 cancelled, FaustusDay last,
                                               FaustusDay today, FaustusAmount held, FaustusAmount *out_amount);

/* ---------------------------------------------------------------------------- */
/* CARDS AND PAY-LATER                                                           */
/* ---------------------------------------------------------------------------- */

/*
Summary: a card or pay-later account's rule for being paid off, in one currency.
Description:
  Both accounts are counted money accounts, so a purchase on the card sets its
  money aside at once and a collection takes it from the virtual accounts that
  were spent from.
Fields:
  collection  the days it is collected, or filled, on; counted from start
  level       0: collected afterwards; else filled to this much in advance
  closing     a day a statement closed on, the others at the collection's
    rhythm before and after it: a collection takes what was owed at the end of
    the last one before it. With FRU_MONTH_END only a closing on a month's last
    day follows the month's end; another keeps its day. FAUSTUS_DAY_NONE: it
    takes what is owed when it is made. Not read when the card is filled in advance.
*/
typedef struct FaustusCardRule {
  NexusUUID       card;
  NexusUUID       paying_account;
  FaustusRhythm   collection;
  FaustusDay      closing;
  FaustusAmount   level;
  FaustusCurrency currency;
} FaustusCardRule;

/*
Summary: faustus_card_check says whether a rule can be followed.
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_RHYTHM_INVALID, also for a closing day outside the calendar,
  FF_RULE_AMOUNT for a level below zero,
  FF_SAME_PLACE, FF_ACCOUNT_UNKNOWN, FF_ACCOUNT_CLOSED, FF_NOT_COUNTED or
  FF_CURRENCY_NOT_HELD.
*/
extern FaustusFault faustus_card_check(const FaustusCardRule *rule, const FaustusChart *chart);

/*
Summary: faustus_card_day gives the first day of the rule's collection after a
  day, none before the rhythm's start.
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_RHYTHM_INVALID, or FF_OVERFLOW outside the calendar.
*/
extern FaustusFault faustus_card_day(const FaustusCardRule *rule, FaustusDay after, FaustusDay *out_day);

/*
Summary: faustus_card_closing gives the day the statement closed that the
  collection due on a day takes: the last closing before it.
Params:
  due      a day of faustus_card_day
  out_day  out; FAUSTUS_DAY_NONE when the rule has no statement: without a
    closing day, or filled in advance
Returns: FF_NONE, FF_RHYTHM_INVALID or FF_OVERFLOW outside the calendar.
*/
extern FaustusFault faustus_card_closing(const FaustusCardRule *rule, FaustusDay due, FaustusDay *out_day);

/*
Summary: faustus_card_owed gives what the expected transfer to the card is: what
  brings its balance up to the level, or 0 when it is there already.
Params:
  balances   as of the day of the transfer, or of the statement's closing when
    faustus_card_closing names an earlier one; what has moved on the card
    counts, so money put on it after a closing is for new spending
  collected  what collections of earlier statements have moved onto the card
    after the balances' day, which the statement no longer holds; else 0
*/
extern FaustusAmount faustus_card_owed(const FaustusCardRule *rule, const FaustusBalances *balances, FaustusAmount collected);

/*
Summary: faustus_card_lines gives the lines of the transfer that pays or fills a
  card, once it is confirmed.
Description:
  It takes from the virtual accounts whose share of the card is below zero, each
  no more than that; a smaller amount is split over them in proportion, and what
  is beyond them all (filling in advance) comes from Unassigned. What stands on
  Due later is not taken: only orders move it. Two lines per
  virtual account, the paying account's first, so no virtual account's total
  changes.
Params:
  amount     above zero, usually faustus_card_owed
  day        the day the money moved, on both accounts
  out_lines  out; up to capacity lines
  out_count  out; how many there are, or are needed
Returns: FF_NONE, or a fault (Errors).
Errors: an amount of zero or less is a programmer error (asserts). Returns
  FF_CAPACITY.
*/
extern FaustusFault faustus_card_lines(const FaustusCardRule *rule, const FaustusBalances *balances, FaustusAmount amount, FaustusDay day,
                                       FaustusLine *out_lines, uint32 capacity, uint32 *out_count);

/*
Summary: faustus_card_over gives how far a card is past its limit on a day; 0
  within it or without one. It warns and never blocks.
Params:
  limits   dated facts, in any order: each amount holds from its day on. May be
    NULL when count is 0.
  balance  what the card stands at, purchases not yet debited included
*/
extern FaustusAmount faustus_card_over(const FaustusSingle *limits, uint32 count, FaustusDay day, FaustusAmount balance);

/* ---------------------------------------------------------------------------- */
/* ORDERS PAID IN PARTS                                                          */
/* ---------------------------------------------------------------------------- */

/*
Summary: a purchase on a pay-later account that is paid in parts.
Description:
  Its money is set aside at once, on its virtual account, or part by part: until
  then it stands below zero on Due later (faustus_ledger_due_later_id).
Fields:
  account          the pay-later account, a counted money account
  virtual_account  whose money it is
*/
typedef struct FaustusOrder {
  NexusUUID       id;
  NexusUUID       account;
  NexusUUID       virtual_account;
  FaustusCurrency currency;
} FaustusOrder;

/* Summary: one part of an order as agreed: an amount above zero and the day it is due. */
typedef struct FaustusOrderPart {
  FaustusDay    due;
  FaustusAmount amount;
} FaustusOrderPart;

/* Summary: what a transaction is to its order. */
typedef enum FaustusOrderEntryKind {
  FOE_PURCHASE,
  FOE_SET_ASIDE,
  FOE_PAYMENT,
  FOE_FEE,                /* a late fee: an expense on the pay-later account, owed as a part of its own */
  FOE_RETURN,             /* a refund of the purchase; it takes off the agreed parts, never a late fee */
  FOE_RETURN_COVERS_FEES, /* a refund of the purchase that takes off the parts due last first, late fees among them */

  FOE_COUNT
} FaustusOrderEntryKind;

/* Summary: one transaction of an order. The transaction is the caller's, read during a call. */
typedef struct FaustusOrderEntry {
  const FaustusTransaction *transaction;
  FaustusOrderEntryKind     kind;
} FaustusOrderEntry;

/*
Summary: where one part stands.
Fields:
  amount     paid + returned + owed
  set_aside  how much of owed has its money set aside
  fee        a late fee, not an agreed part
*/
typedef struct FaustusOrderPartState {
  FaustusDay    due;
  FaustusAmount amount;
  FaustusAmount paid;
  FaustusAmount returned;
  FaustusAmount owed;
  FaustusAmount set_aside;
  boolean       fee;
} FaustusOrderPartState;

/*
Summary: where an order stands.
Fields:
  total     the price
  fees      late fees on top of it
  paid      what payments have paid
  returned  what returns have taken off what is owed; money paid back to another
    account is not in it
  covering  how much of returned is of returns that cover late fees
  owed      total + fees - paid - returned
  unset     how much of owed has no money set aside: what stands on Due later
*/
typedef struct FaustusOrderState {
  FaustusAmount total;
  FaustusAmount fees;
  FaustusAmount paid;
  FaustusAmount returned;
  FaustusAmount covering;
  FaustusAmount owed;
  FaustusAmount unset;
} FaustusOrderState;

/*
Summary: faustus_order_parts_check says whether parts can be those of a price.
Params: day  the day it was bought
Returns: FF_NONE, or FF_ORDER_PARTS: no part, one of zero or less or due before
  `day`, or a sum that is not `amount`.
*/
extern FaustusFault faustus_order_parts_check(const FaustusOrderPart *parts, uint32 part_count, FaustusAmount amount, FaustusDay day);

/*
Summary: faustus_order_state derives where an order and its parts stand from its
  transactions.
Description:
  Void transactions and lines of other currencies count for nothing. Each late
  fee is a part of its own, due on its day. FOE_RETURN_COVERS_FEES returns take
  the parts due last first, fees among them, and are dealt before the others.
  FOE_RETURN ones take the agreed parts, the last due first, and only what is
  left of them takes the fees, the last due first. Payments fill the earliest
  first, and what is set aside goes to the earliest parts still owed. Without a purchase that counts the order is empty:
  all zero and no part.
Params:
  parts      as agreed, in any order; they add up to the purchase
  entries    every transaction of the order, its returns included
  out_state  out
  out_parts  out; by due day, a fee after an agreed part of the same day; up to
    capacity of them
  out_count  out; how many there are, or are needed
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_ORDER_PARTS when the parts do not add up to the purchase,
  FF_ORDER_OVER when more is paid or returned than was owed, more was paid back
  to other accounts than is paid, or what is unset is below zero or above what
  is owed (the gate of voiding one of its transactions), FF_OVERFLOW, or FF_CAPACITY with out_state filled.
*/
extern FaustusFault faustus_order_state(const FaustusOrder *order, const FaustusOrderPart *parts, uint32 part_count, const FaustusOrderEntry *entries,
                                        uint32 entry_count, FaustusOrderState *out_state, FaustusOrderPartState *out_parts, uint32 capacity,
                                        uint32 *out_count);

/*
Summary: faustus_order_purchase_lines gives the lines of the purchase, and of a
  late fee, which is one too.
Description:
  The money line on the pay-later account comes first, on the order's virtual
  account or, not set aside, on Due later; then the outside one.
Params:
  set_aside  TRUE: the money is set aside now; FALSE: part by part
  category   nil for none
  out_lines  out; 2 lines
Errors: an amount of zero or less is a programmer error (asserts).
*/
extern void faustus_order_purchase_lines(const FaustusOrder *order, FaustusAmount amount, boolean set_aside, NexusUUID category, FaustusDay day,
                                         FaustusLine *out_lines);

/*
Summary: faustus_order_set_aside_lines gives the lines that set money aside for
  what is unset: from the order's virtual account to Due later, both on the
  pay-later account.
Params:
  state      the order's, before this
  out_lines  out; 2 lines
Errors: an amount of zero or less is a programmer error (asserts). Returns
  FF_NONE, or FF_ORDER_OVER for more than is unset.
*/
extern FaustusFault faustus_order_set_aside_lines(const FaustusOrder *order, const FaustusOrderState *state, FaustusAmount amount, FaustusDay day,
                                                  FaustusLine *out_lines);

/*
Summary: faustus_order_pay_lines gives the lines of a payment to the pay-later
  account.
Description:
  The money leaves the paying account from the order's virtual account. What was
  set aside for it goes back to that virtual account, and the rest takes what is
  unset off Due later. A line of zero is left out. A paying account that is not
  counted has no virtual account.
Params:
  paying     the account the money leaves
  state      the order's, before this
  day        the day the money moved
  out_lines  out; up to 3 lines
  out_count  out
Errors: an amount of zero or less is a programmer error (asserts). Returns
  FF_NONE, FF_SAME_PLACE when the pay-later account would pay itself, or
  FF_ORDER_OVER for more than is owed.
*/
extern FaustusFault faustus_order_pay_lines(const FaustusOrder *order, const FaustusAccount *paying, const FaustusOrderState *state,
                                            FaustusAmount amount, FaustusDay day, FaustusLine *out_lines, uint32 *out_count);

/*
Summary: faustus_order_return_lines gives the lines of any refund of an order's
  purchase, instead of faustus_ledger_refund_lines.
Description:
  The categories get back what faustus_ledger_refund_lines says. Onto the
  pay-later account the money first takes off what is unset (Due later), the
  rest goes to the order's virtual account, and it is at most what is owed. Paid
  back to another account it all goes to the order's virtual account, none when
  that account is not counted, and it is at most what payments have paid less
  what was paid back before. Money lines come first.
Params:
  purchase   the order's purchase
  linked     the refunds already made of it, as faustus_ledger_refund_lines
  account    the account the money comes back to
  state      the order's, before this
  moved      the day it arrived; FAUSTUS_DAY_NONE while it has not
  out_lines  out; up to capacity lines, at most 2 + purchase->line_count
  out_count  out; how many there are, or are needed
Returns: FF_NONE, or a fault (Errors).
Errors: an amount of zero or less is a programmer error (asserts). Returns
  FF_ORDER_OVER, FF_CAPACITY or what faustus_ledger_refund_lines says.
*/
extern FaustusFault faustus_order_return_lines(const FaustusOrder *order, const FaustusTransaction *purchase, const FaustusTransaction *linked,
                                               uint32 linked_count, const FaustusAccount *account, const FaustusOrderState *state,
                                               FaustusAmount amount, FaustusDay moved, FaustusLine *out_lines, uint32 capacity, uint32 *out_count);

/*
Summary: faustus_order_commitments gives what is owed and not set aside as
  one-off schedules, for faustus_schedule_bills and what else takes commitments.
Description:
  One for each due day with such money: from the pay-later account and the
  order's virtual account, its ID the order's, once, on that day, which is also
  the commitment's since. What is set aside has its money and is no bill.
Params:
  parts            of faustus_order_state
  out_schedules    out; up to capacity of them
  out_commitments  out; as many, each pointing at its schedule
  out_count        out; how many there are, or are needed
Returns: FF_NONE or FF_CAPACITY.
*/
extern FaustusFault faustus_order_commitments(const FaustusOrder *order, const FaustusOrderPartState *parts, uint32 part_count,
                                              FaustusSchedule *out_schedules, FaustusCommitment *out_commitments, uint32 capacity, uint32 *out_count);

/* ---------------------------------------------------------------------------- */
/* WEALTH AND DEBTS (outline)                                                    */
/* ---------------------------------------------------------------------------- */

/*
Summary: what one unit of a holding was worth on a day. A listed thing is a
  holding of quantity 1.
Description: the caller keeps every valuation; a later one never replaces an
  earlier one, and of two of one day the later in the array counts.
Fields:
  price  of one unit, in whole units of `currency` with FAUSTUS_PRICE_SCALE
    decimals, as a rate is: 12345 says 0.00012345
*/
typedef struct FaustusValuation {
  NexusUUID       account;
  int64           price;
  FaustusCurrency currency;
  FaustusDay      day;
} FaustusValuation;

/* Summary: what is held of one holding, and what it counts for. */
typedef struct FaustusHoldingValue {
  int64         quantity;  /* with FAUSTUS_QUANTITY_SCALE decimals */
  FaustusAmount paid;      /* what was paid for it less what sales brought; below zero when they brought more */
  FaustusAmount value;     /* 0 when none is held */
  FaustusDay    valued_on; /* the day of the valuation used; FAUSTUS_DAY_NONE when there is none */
} FaustusHoldingValue;

/*
Summary: faustus_wealth_holding_value gives a holding on the balances' day, at
  its latest valuation on or before `day`.
Description:
  The value is the quantity times that unit's price, rounded half away from
  zero to the currency's smallest unit. A holding never valued by then counts at what was paid, and at nothing
  when sales brought more.
Params:
  currency  the holding's; valuations and lines of another are passed over
  day       the day the balances were made for
Returns: FF_NONE or FF_OVERFLOW.
*/
extern FaustusFault faustus_wealth_holding_value(const FaustusBalances *balances, NexusUUID holding, FaustusCurrency currency, FaustusDay day,
                                                 const FaustusValuation *valuations, uint32 valuation_count, FaustusHoldingValue *out_value);

/*
Summary: faustus_wealth_held_check says whether every holding has no fewer
  units than none: more cannot be sold than is held.
Returns: FF_NONE or FF_HOLDING_SHORT.
*/
extern FaustusFault faustus_wealth_held_check(const FaustusBalances *balances);

/* A share of a value is in percent. */
#define FAUSTUS_SHARE_WHOLE 100u

/*
Summary: faustus_wealth_emergency gives what of a holding's value counts when
  the owner has to live on it: the share of it they would get by selling, 0
  when they would not sell.
Description: rounded toward zero, so that it never counts more than there is.
Params: share  at most FAUSTUS_SHARE_WHOLE
Errors: a share of more than the whole is a programmer error (asserts).
*/
extern FaustusAmount faustus_wealth_emergency(FaustusAmount value, uint32 share);

/* Summary: net worth on the balances' day, in one currency. */
typedef struct FaustusWorth {
  FaustusAmount money;            /* money accounts, with what is in transit and less what is still to leave */
  FaustusAmount assets;           /* holdings, at their values */
  FaustusAmount debts;            /* owed by the owner, below zero */
  FaustusAmount claims;           /* owed to the owner */
  FaustusAmount total;            /* the four together */
  FaustusDay    oldest_valuation; /* FAUSTUS_DAY_NONE when none was used */
} FaustusWorth;

/*
Summary: faustus_wealth_worth gives net worth at face value, without tax or
  forgiveness deductions: each holding as faustus_wealth_holding_value gives
  it, other currencies at the rates given, each currency's sum converted
  once.
Params:
  day    the day the balances were made for
  rates  from a currency into `currency`; of two of one currency the later in
    the array counts
Returns: FF_NONE, FF_OVERFLOW, or FF_CURRENCY_UNKNOWN for a missing rate.
*/
extern FaustusFault faustus_wealth_worth(const FaustusBalances *balances, FaustusDay day, const FaustusValuation *valuations, uint32 valuation_count,
                                         const FaustusRate *rates, uint32 rate_count, FaustusCurrency currency, FaustusWorth *out_worth);

/* ---------------------------------------------------------------------------- */
/* STATEMENTS                                                                    */
/* ---------------------------------------------------------------------------- */

/*
Summary: what one transaction did to a money account on one day.
Fields:
  transaction  its index in the transactions given
  day          the day the account changed; of a pending one, the day it happened
  amount       above zero when the account got more
  balance      what the account held after it; of a pending one, 0
  checked      a balance check covers every line of it
*/
typedef struct FaustusStatementEntry {
  FaustusAmount amount;
  FaustusAmount balance;
  FaustusDay    day;
  uint32        transaction;
  boolean       checked;
} FaustusStatementEntry;

/*
Summary: what the entries of a statement came to for one purpose.
Fields:
  kind      what the other side is: FAK_OUTSIDE spending and income, FAK_MONEY
            a transfer between own accounts, any other the ledger's line of it
  category  FAK_OUTSIDE only; nil for none
*/
typedef struct FaustusStatementTotal {
  NexusUUID          category;
  FaustusAmount      amount;
  FaustusAccountKind kind;
} FaustusStatementTotal;

/*
Summary: one money account in one currency over a stretch of days.
Fields:
  opening      what it held at the end of the day before the stretch
  closing      opening and the entries together
  received     the entries above zero, summed
  paid         the entries below zero, summed
  entries      by day, those of one day in the order of the transactions
  pending      dated on or before the last day, and not on the account by then
  totals       the entries by purpose, which add up to closing less opening
  unchecked    how many entries no balance check covers
*/
typedef struct FaustusStatement {
  const FaustusStatementEntry *entries;
  const FaustusStatementEntry *pending;
  const FaustusStatementTotal *totals;

  FaustusAmount opening;
  FaustusAmount closing;
  FaustusAmount received;
  FaustusAmount paid;

  uint32 entry_count;
  uint32 pending_count;
  uint32 total_count;
  uint32 unchecked;
} FaustusStatement;

/*
Summary: faustus_statement_account draws up the statement of a money account.
Description:
  Every transaction that changes what the account holds in that currency is an
  entry, on the day its money moved: no entry can be left out. One that leaves it
  as it was, such as a move between virtual accounts, and a void one are none.
  A purchase paid from several accounts splits its categories between them in
  proportion (faustus_money_apportion). What a transfer with a fee moved to
  another account is counted as moved, the fee under its category.
Params:
  transactions   all of the owner's, in the order they were entered
  stretch        both ends included
  out_statement  out; its arrays are in the arena; only on FF_NONE
Returns: FF_NONE or FF_OVERFLOW.
*/
extern FaustusFault faustus_statement_account(NexusDataArena *arena, const FaustusTransaction *transactions, uint32 transaction_count,
                                              NexusUUID account, FaustusCurrency currency, FaustusPeriod stretch, FaustusStatement *out_statement);

/*
Summary: a debt's terms from a day on, as the lender states them. Faustus never
  works out what the lender will charge; it projects from what is typed.
Fields:
  rhythm   the payment days; its start is the first of them
  payment  what is required each time
  pause    no payments are expected until later terms; interest runs
  extra_lowers_payment  extra repayment lowers the later payments instead of
    ending the debt sooner
*/
typedef struct FaustusDebtTerms {
  NexusUUID     debt;
  FaustusRhythm rhythm;
  FaustusAmount payment;
  FaustusDay    from;
  uint32        rate_millionths; /* yearly */
  boolean       pause;
  boolean       extra_lowers_payment;
} FaustusDebtTerms;

/*
Summary: money paid on top, once (rhythm.every 0) or again and again.
Fields:
  with_payments  paid on each day the terms ask a payment, so not in a pause;
    rhythm is not read
*/
typedef struct FaustusExtra {
  NexusUUID     debt;
  FaustusRhythm rhythm;
  FaustusAmount amount;
  boolean       with_payments;
} FaustusExtra;

typedef struct FaustusDebtOutlook {
  FaustusDay    free_on;  /* FAUSTUS_DAY_NONE: not within a hundred years */
  FaustusAmount interest; /* until free_on */
} FaustusDebtOutlook;

/*
Summary: faustus_debt_project gives when a debt is repaid and what interest it
  costs on the way.
Description:
  Payments fall on the days of the terms in force that are after today. Interest
  runs by the day (a year of 365) on what is owed, each day at the rate of the
  terms in force on it, and is added, rounded half away from zero, at each payment. Extras of another debt
  are passed over, and so are those of today or before. Nothing is ever assumed
  forgiven.
Params:
  terms  of one debt, in any order; each holds from its `from` to the next
  owed   above zero
Returns: FF_NONE; a debt that outgrows the numbers reads as never repaid.
Errors: no terms, or nothing owed, is a programmer error (asserts).
*/
extern FaustusFault faustus_debt_project(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay today,
                                         const FaustusExtra *extras, uint32 extra_count, FaustusDebtOutlook *out_outlook);

/*
Summary: faustus_debt_payment_by gives the smallest payment that, in place of
  every payment of the terms, repays the debt on or before `by`.
Returns: FF_NONE, FF_OVERFLOW, or FF_DEBT_UNPAYABLE when no payment day comes
  in time.
Errors: no terms, or nothing owed, is a programmer error (asserts).
*/
extern FaustusFault faustus_debt_payment_by(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay today, FaustusDay by,
                                            FaustusAmount *out_payment);

/*
Summary: the proposed interest and repayment of a payment: the interest of the
  days since last_paid, each at the rate of the terms in force on it, and never
  more than the payment. The owner may change it.
*/
extern FaustusFault faustus_debt_split(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay last_paid, FaustusDay paid,
                                       FaustusAmount payment, FaustusAmount *out_interest, FaustusAmount *out_repaid);

typedef enum FaustusDebtOrder {
  FDO_HIGHEST_INTEREST,
  FDO_SMALLEST_FIRST,
  FDO_OWN, /* as listed */

  FDO_COUNT
} FaustusDebtOrder;

/* Summary: one debt among several to order. */
typedef struct FaustusDebtOwed {
  const FaustusDebtTerms *terms;
  NexusUUID               debt;
  FaustusAmount           owed;
  FaustusAmount           overdue; /* required payments missed; always first */
  uint32                  term_count;
} FaustusDebtOwed;

/*
Summary: the outlook of every debt when `extra` per budget period goes to them
  in an order.
Description:
  The extra goes out on the first day of each period after today, to what is
  overdue first, and what a repaid debt leaves of it goes to the next. A repaid
  debt's own payment is not added to the extra.
Params: out_outlooks  out; debt_count, in the order of debts
Errors: an order that is none of FaustusDebtOrder is a programmer error (asserts).
*/
extern FaustusFault faustus_debt_order(const FaustusDebtOwed *debts, uint32 debt_count, FaustusDebtOrder order, FaustusAmount extra,
                                       const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay today, FaustusDebtOutlook *out_outlooks);

/* Summary: what happens to a debt. */
typedef enum FaustusDebtEventKind {
  FDV_OPENING,   /* what was owed before the books began */
  FDV_ADVANCE,   /* the money changes hands: borrowing, or lending */
  FDV_PAYMENT,   /* paying back, or being paid back, with its interest share */
  FDV_CHARGE,    /* interest or a fee added to what is owed; below zero takes off */
  FDV_WRITE_OFF, /* it will not be repaid */

  FDV_COUNT
} FaustusDebtEventKind;

/*
Summary: one thing that happens to a debt.
Fields:
  account          the money account; nil but for FDV_ADVANCE and FDV_PAYMENT
  virtual_account  what the money comes from or goes to; nil: Unassigned
  category         of the interest or fee; may be nil
  amount           what is borrowed, lent, paid (interest included) or charged
  interest         FDV_PAYMENT: how much of amount is interest; else 0
  is_claim         the debt is owed to the owner
*/
typedef struct FaustusDebtEvent {
  NexusUUID debt;
  NexusUUID account;
  NexusUUID virtual_account;
  NexusUUID category;

  FaustusAmount        amount;
  FaustusAmount        interest;
  FaustusDay           day;
  FaustusCurrency      currency;
  FaustusDebtEventKind kind;
  boolean              is_claim;
} FaustusDebtEvent;

/* The most lines of an event, and those an interest share adds. */
#define FAUSTUS_DEBT_LINES          4u
#define FAUSTUS_DEBT_INTEREST_LINES 2u

/*
Summary: faustus_debt_lines gives the ledger lines of an event. Only interest
  and fees reach the outside world: nothing else is spending or income.
Returns: FF_NONE, FF_ACCOUNT_UNKNOWN, FF_AMOUNT_ZERO, or FF_DEBT_OVERPAID when
  the interest is more than the payment.
Errors: an event of no FaustusDebtEventKind is a programmer error (panics).
*/
extern FaustusFault faustus_debt_lines(const FaustusDebtEvent *event, const FaustusChart *chart, FaustusLine out_lines[FAUSTUS_DEBT_LINES],
                                       uint32 *out_count);

/*
Summary: the two lines that book a payment's interest beside the lines that pay
  it, such as those of faustus_schedule_lines: the debt takes it on and the world
  gets it.
Returns: FF_NONE or FF_AMOUNT_ZERO.
*/
extern FaustusFault faustus_debt_interest_lines(const NexusUUID *debt, boolean is_claim, NexusUUID category, FaustusCurrency currency,
                                                FaustusAmount interest, FaustusLine out_lines[FAUSTUS_DEBT_INTEREST_LINES]);

/* Summary: FF_DEBT_OVERPAID when what is owed has fallen below nothing. */
static NEXUS_MAYBE_UNUSED FaustusFault faustus_debt_check(FaustusAmount owed) {
  return owed < 0 ? FF_DEBT_OVERPAID : FF_NONE;
}

/* ---------------------------------------------------------------------------- */
/* THE NEXT BILL                                                                 */
/* ---------------------------------------------------------------------------- */

/* The fewest bills a forecast is made from, and the most it looks at: the latest ones. */
#define FAUSTUS_FORECAST_LEAST 3u
#define FAUSTUS_FORECAST_MOST  36u
/* The largest bill, in the smallest unit of its currency, that a forecast takes. */
#define FAUSTUS_FORECAST_AMOUNT_MOST ((FaustusAmount)1000000 * 1000000)

/* Summary: how the next bill is read from the earlier ones. */
typedef enum FaustusNextMethod {
  FNM_MEDIAN_THREE, /* the middle of the last three; the one used until another does better */
  FNM_LAST,         /* the last one */
  FNM_MEDIAN_SIX,   /* the middle of the last six */
  FNM_TREND         /* the Theil-Sen line through the last twelve, carried one bill on */
} FaustusNextMethod;

/*
Summary: what the next bill is expected to be.
Fields:
  amount         at least one unit
  typical_error  the median of how far the method was off on the bills it was
                 tried on, so half of them were off by no more; it says something
                 only when scored is above 0, which takes four bills
  scored         how many bills the methods were tried on, at most twelve
*/
typedef struct FaustusNext {
  FaustusAmount     amount;
  FaustusAmount     typical_error;
  uint32            scored;
  FaustusNextMethod method;
} FaustusNext;

/*
Summary: faustus_forecast_next forecasts the typical next bill from earlier ones.
Description:
  Each method predicts each of the latest twelve bills from the bills before it
  (those with at least FAUSTUS_FORECAST_LEAST before them). The middle of the last
  three stands unless there are six or more such bills and another method's errors
  add up to at least 10 percent less. A method that looks back further than there
  are bills uses what there is. Halves round away from zero. It does not look for
  seasons or one-off bills. A maximum, and which bills count after the caller
  changed its own estimate, are the caller's to apply.
Params:
  bills  what was billed, in the smallest unit of one currency, each above zero,
         the oldest first; only the last FAUSTUS_FORECAST_MOST count
Errors: a bill of zero or less is a programmer error (asserts).
Returns: FALSE, leaving out_next alone, with fewer than FAUSTUS_FORECAST_LEAST
  bills or with one above FAUSTUS_FORECAST_AMOUNT_MOST among those that count.
*/
extern boolean faustus_forecast_next(const FaustusAmount *bills, uint32 bill_count, FaustusNext *out_next);

/* ---------------------------------------------------------------------------- */
/* RUNWAY AND SUGGESTIONS (suggestions are outlined)                             */
/* ---------------------------------------------------------------------------- */

/* Summary: what a scenario spends from one virtual account each budget period. */
typedef struct FaustusSpending {
  NexusUUID     virtual_account;
  FaustusAmount amount;
} FaustusSpending;

/*
Summary: what a scenario sets a virtual account's spending per budget period, or
  a schedule's amount, to. An amount of 0 drops it.
*/
typedef struct FaustusRunwayChoice {
  NexusUUID     subject; /* a virtual account or a schedule */
  FaustusAmount amount;  /* 0 or above */
} FaustusRunwayChoice;

/* Summary: a debt with a plan: its required payments follow its terms. */
typedef struct FaustusRunwayDebt {
  const FaustusDebtTerms *terms;
  FaustusAmount           owed; /* as of the start; 0 or below: repaid */
  FaustusCurrency         currency;
  uint32                  term_count;
  boolean                 is_claim; /* owed to the owner: the payments come in */
} FaustusRunwayDebt;

/*
Summary: a scenario, filled in by the caller.
Fields:
  money        what can be lived on at the start: counted money, what of
    holdings and assets counts in an emergency, debts without a plan taken off
  spending     per virtual account and budget period; bills excluded
  commitments  costs and, when the scenario counts on them, incomes. A transfer
    between own accounts is passed over, and so is a schedule that repays: the
    debts give the required payments
  amounts      single amounts in (above zero) or out, from the start on
  choices      override spending, by virtual account, and schedules' amounts
  rates        into currency, for schedules and debts in another one
  target_months  0: no target
  paused_until   no debt asks a payment on or before it, while interest runs;
    FAUSTUS_DAY_NONE: no pause
*/
typedef struct FaustusScenario {
  FaustusAmount              money;
  const FaustusSpending     *spending;
  const FaustusCommitment   *commitments;
  const FaustusSingle       *amounts;
  const FaustusRunwayChoice *choices;
  const FaustusRunwayDebt   *debts;
  const FaustusRate         *rates;
  const FaustusPeriodRule   *rules;

  uint32 spending_count;
  uint32 commitment_count;
  uint32 amount_count;
  uint32 choice_count;
  uint32 debt_count;
  uint32 rate_count;
  uint32 rule_count;
  uint32 target_months;

  FaustusDay      start;
  FaustusDay      paused_until;
  FaustusCurrency currency;
} FaustusScenario;

/* How far a runway looks. */
#define FAUSTUS_RUNWAY_YEARS 50

/*
Fields:
  end     the first day the money does not cover; FAUSTUS_DAY_NONE: does not run
    out
  gap     the money missing to last target_months, or 0
  months  whole months from the start to end
*/
typedef struct FaustusRunway {
  FaustusDay    end;
  FaustusAmount gap;
  uint32        months;
} FaustusRunway;

/* Summary: the money left at the end of one budget period; the first starts on the scenario's start. */
typedef struct FaustusRunwayStep {
  FaustusPeriod period;
  FaustusAmount left;
} FaustusRunwayStep;

/*
Summary: how long the money lasts, period by period, at today's prices and
  without returns.
Description:
  Spending is spread evenly over the days of its period, and a period the start
  falls in counts only its days from the start. A schedule's payment falls on its
  day, a debt's on its terms' days until it is repaid. A payment still open from
  before the start is paid at once, an income still open is not counted on.
  Extra debt payments are no part of it.
Params:
  arena      for the working memory
  out_steps  out, may be NULL when capacity is 0: the periods in order, for the
    graph, ending with the one the money runs out in
Returns: FF_NONE, what the periods or schedules say, FF_CURRENCY_UNKNOWN for a
  missing rate, or FF_OVERFLOW.
Errors: a scenario without budget periods is a programmer error (asserts).
*/
extern FaustusFault faustus_runway_project(NexusDataArena *arena, const FaustusScenario *scenario, FaustusRunway *out_runway,
                                           FaustusRunwayStep *out_steps, uint32 capacity, uint32 *out_count);

/* With fewer whole budget periods of history than this, spending comes from the budget rules. */
#define FAUSTUS_RUNWAY_HISTORY_LEAST 3u

/*
Summary: the past a runway averages spending over: the whole budget periods
  before today's that start within the 12 months before it and on or after the
  first day with books.
Params:
  first_day    of the books; FAUSTUS_DAY_NONE: none
  out_periods  out, may be NULL when capacity is 0; oldest first
  out_count    out; at most capacity is written, all are counted
*/
extern FaustusFault faustus_runway_history(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay first_day, FaustusDay today,
                                           FaustusPeriod *out_periods, uint32 capacity, uint32 *out_count);

/* Summary: the average per period of a total over some, to the nearest unit; 0 when refunds exceed spending. */
static NEXUS_MAYBE_UNUSED FaustusAmount faustus_runway_average(FaustusAmount total, uint32 periods) {
  if (total <= 0 || periods == 0u) {
    return 0;
  }

  return (total / (FaustusAmount)periods) + (((total % (FaustusAmount)periods) * 2) >= (FaustusAmount)periods ? 1 : 0);
}

/*
Summary: what each virtual account spends per budget period by the rules alone,
  for books without history: its fixed buckets, an own period's by year average.
  Other buckets save, follow income or cover bills the schedules give.
Returns: FF_NONE, FF_CAPACITY or FF_OVERFLOW.
Errors: rules without budget periods are a programmer error (asserts).
*/
extern FaustusFault faustus_runway_budgeted(const FaustusRules *rules, FaustusSpending *out_spending, uint32 capacity, uint32 *out_count);

/* Summary: what a scenario would have spent of what was spent: no more than its choice. */
static NEXUS_MAYBE_UNUSED FaustusAmount faustus_runway_would(const FaustusRunwayChoice *choices, uint32 choice_count, NexusUUID subject,
                                                             FaustusAmount spent) {
  uint32 index;

  for (index = 0u; index < choice_count; index++) {
    if (nexus_uint128_compare(choices[index].subject, subject)) {
      return choices[index].amount < spent ? choices[index].amount : spent;
    }
  }

  return spent;
}

typedef enum FaustusSuggestionKind {
  FSK_OVERSPENT,
  FSK_IDLE_MONEY,
  FSK_REPEATED_MOVE,
  FSK_SHORTFALL,
  FSK_DEBT_ORDER,
  FSK_SCHEDULE_SPOTTED,
  FSK_ESTIMATE_CHANGED,
  FSK_BUFFER_TARGET,

  FSK_COUNT
} FaustusSuggestionKind;

/*
Summary: one suggestion's figures.
Fields:
  subject  what it is about: a virtual account, schedule, party or debt
  other    the other side, or nil; a move is of `amount` from other to subject
  amount   what it offers
  gain     what acting saves; only a debt's interest, else 0
  state    changes when something new happens (faustus_suggestion_state); a
           dismissed suggestion stays hidden while it is the same
*/
typedef struct FaustusSuggestion {
  NexusUUID             subject;
  NexusUUID             other;
  FaustusAmount         amount;
  FaustusAmount         gain;
  uint64                state;
  FaustusSuggestionKind kind;
} FaustusSuggestion;

/* Summary: the state of a suggestion that rests on these two figures. */
static NEXUS_MAYBE_UNUSED uint64 faustus_suggestion_state(int64 first, int64 second) {
  int64 figures[2];

  figures[0] = first;
  figures[1] = second;

  return nexus_hash_fnv1a64(figures, NEXUS_SIZEOF(figures));
}

/*
Summary: what the suggestions about virtual accounts look at.
Fields:
  chart        its virtual accounts
  figures      the running period's, with its bills
  commitments  the schedules, for what is overdue and whose money bills take
  unexpected   per virtual account, what purchases marked unexpected took from
               it in the running period
  buffer       the virtual account for unexpected payments; nil for none
  waiting      what the period's division has still to take from Unassigned,
               which is not offered
*/
typedef struct FaustusSuggestionBooks {
  const FaustusChart         *chart;
  const FaustusRules         *rules;
  const FaustusBalances      *balances;
  const FaustusPeriodFigures *figures;
  const FaustusCommitment    *commitments;
  const FaustusSpending      *unexpected;

  uint32        commitment_count;
  uint32        unexpected_count;
  NexusUUID     buffer;
  FaustusDay    today;
  FaustusAmount waiting;
} FaustusSuggestionBooks;

/*
Summary: the moves that cover overspent virtual accounts (FSK_OVERSPENT), then
  those that place what is left in Unassigned (FSK_IDLE_MONEY).
Description:
  Overspent: from Unassigned, then the Buffer as far as `unexpected` says, then
  returning accounts, then others without a target. Money for bills or for a
  dated target is never offered. Idle: overdue bills, then dated targets, then
  the Buffer up to its target; with nowhere to go it is one suggestion of the
  amount alone, subject and other nil.
  Only the primary currency, rules->currency, counts.
Returns: FF_NONE, what the schedules say, or FF_CAPACITY with out_count saying
  how many there are.
*/
extern FaustusFault faustus_suggestion_moves(const FaustusSuggestionBooks *books, FaustusSuggestion *out_suggestions, uint32 capacity,
                                             uint32 *out_count);

/*
Summary: the past the suggestions and the Buffer look at, fed one transaction at
  a time.
Description: of one currency, the primary one; lines in another count for nothing.
*/
typedef struct FaustusHistory FaustusHistory;

/*
Summary: an empty history in the caller's arena.
Params:
  chart   its categories say what money in is income
  rules   the budget periods, as faustus_period_containing takes them
Ownership: chart and rules are read during later calls and must outlive it.
*/
extern FaustusHistory *faustus_history_create(NexusDataArena *arena, const FaustusChart *chart, const FaustusPeriodRule *rules, uint32 rule_count,
                                              FaustusCurrency currency, FaustusDay today);

/*
Summary: faustus_history_add adds a transaction to the history.
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_OVERFLOW, with the history unchanged.
*/
extern FaustusFault faustus_history_add(FaustusHistory *history, const FaustusTransaction *transaction);

/*
Summary: the average net income of a month.
Description:
  The income of the complete budget periods of the last 12 months, from the one of
  the first income on, over their number: a period without income counts. Before
  one is complete, the running period's income. Only money that has arrived under
  an income category is income. Shown per month (faustus_period_view_amount).
  0 with no income.
Returns: FF_NONE, or a fault (Errors).
Errors: returns what faustus_period_containing says, or FF_OVERFLOW.
*/
extern FaustusFault faustus_history_income_monthly(const FaustusHistory *history, FaustusAmount *out_amount);

/*
Summary: the most paid in any twelve months for what was marked unexpected, less
  what of it was refunded.
*/
extern FaustusAmount faustus_history_worst_unexpected(const FaustusHistory *history);

/*
Summary: whether a transaction may be marked unexpected: only a purchase may.
Returns: FF_NONE, or a fault (Errors).
Errors: returns FF_VOID_FINAL or FF_NOT_PURCHASE.
*/
extern FaustusFault faustus_history_mark_check(const FaustusChart *chart, const FaustusTransaction *transaction);

/*
Summary: what left a virtual account through a transaction that is not marked
  unexpected: spent from it or moved out. 0 for a marked or void one, an exchange,
  and one that leaves as much in it as it took.
*/
extern FaustusAmount faustus_history_unmarked(const FaustusTransaction *transaction, NexusUUID virtual_account, FaustusCurrency currency);

/*
Summary: what purchases marked unexpected took from a virtual account since a
  day, less what of them was refunded. One paid from several counts for each
  with its share of the money, and its refunds with the same share.
*/
extern FaustusAmount faustus_history_unexpected_spent(const FaustusHistory *history, NexusUUID virtual_account, FaustusDay since);

/*
Summary: the moves the owner makes again and again: between the same two virtual
  accounts in 3 of the last 4 periods, the running one among them.
Description:
  A period counts with its net between the two; the waterfall's moves are not the
  owner's. Money set aside for an order is no move here, and nothing is suggested
  for Unassigned. `subject` receives, `other` gives, `amount` is the middle one of the
  periods' amounts, the mean of the two middle ones of four.
Returns: FF_NONE, what faustus_period_containing says, or FF_CAPACITY with
  out_count saying how many there are.
*/
extern FaustusFault faustus_suggestion_repeated_moves(const FaustusHistory *history, FaustusSuggestion *out_suggestions, uint32 capacity,
                                                      uint32 *out_count);

/*
Summary: the extra needed per period where a forecast misses a bill or a dated
  target: the smallest amount that, added each period from the running one,
  leaves nothing missing.
Params:
  books     says which virtual accounts have bills or a dated target
  forecast  as faustus_waterfall_forecast gives it
Returns: FF_NONE, or FF_CAPACITY with out_count saying how many there are.
*/
extern FaustusFault faustus_suggestion_shortfalls(const FaustusSuggestionBooks *books, const FaustusForecast *forecast, uint32 forecast_count,
                                                  FaustusSuggestion *out_suggestions, uint32 capacity, uint32 *out_count);

/* Summary: one debt the owner owes, as the order of extra repayment sees it. */
typedef struct FaustusSuggestionDebt {
  FaustusDebtOwed owed;
  NexusUUID       extra_account; /* the virtual account extra repayment comes from; nil for none */
  uint32          rank;          /* place in the owner's order, from 1; 0: none */
} FaustusSuggestionDebt;

/*
Summary: what to pay with the money that waits for extra repayment.
Description:
  For each extra account that holds money: what is overdue first, then the
  debts in the owner's order when one has a place in it, else the highest rate
  first. Each gets at most what is owed. `subject` is the debt's account, `other`
  the virtual account, and `gain` the interest paying it now saves.
Returns: FF_NONE, what faustus_debt_project says, or FF_CAPACITY with
  out_count saying how many there are.
*/
extern FaustusFault faustus_suggestion_debts(const FaustusSuggestionDebt *debts, uint32 debt_count, const FaustusBalances *balances,
                                             FaustusCurrency currency, FaustusDay today, FaustusSuggestion *out_suggestions, uint32 capacity,
                                             uint32 *out_count);

/*
Summary: the next schedule that three similar payments to one party at a regular
  interval make, one that no schedule given covers.
Description:
  The last three payments of a party from an account, weekly, every two weeks,
  monthly, quarterly or yearly, each within a quarter of the middle amount, the
  last not longer ago than one and a half intervals. The schedule starts one
  interval after the last one, asks the middle amount and is estimated unless all
  three are equal. Its id is nil.
Params:
  cursor  0 at first; keeps the place
Returns: FALSE when there is no further one.
*/
extern boolean faustus_suggestion_schedule(const FaustusHistory *history, const FaustusSchedule *kept, uint32 kept_count, uint32 *cursor,
                                           FaustusSchedule *out_schedule, FaustusDay *out_last_paid);

/*
Summary: the new estimate when a schedule's settled amounts drift: the last three
  settled occurrences all above or all below schedule->amount, and what
  faustus_forecast_next makes of all of them on that side too, at least 2 percent
  from it. Only for an estimated schedule.
Params:
  schedule  with the amount it expects now
  settled   its occurrences, in any order
*/
extern boolean faustus_suggestion_estimate(const FaustusSchedule *schedule, const FaustusExpected *settled, uint32 settled_count,
                                           FaustusAmount *out_amount);

/*
Summary: whether the Buffer's target falls short of the suggested size, so that a
  new one is suggested.
Params: target  0 for none
*/
static NEXUS_MAYBE_UNUSED boolean faustus_suggestion_buffer_target(FaustusAmount suggested, FaustusAmount target) {
  return suggested > 0 && target < suggested;
}

/* The buckets a suggestion's draft changes. */
#define FAUSTUS_SUGGESTION_BUCKETS 2u

/*
Summary: the fixed amounts a draft changes for a repeated move or a shortfall.
Description:
  The fixed bucket without an own period that feeds `subject` asks `amount`
  more; without one, a new bucket (id nil) in the last layer that has a bucket,
  or the last of all while none has one. Then the one that feeds `other`, when
  there is one, asks `amount` less, not below zero.
Returns: how many buckets out_buckets holds; 0 when the rules have no layer to
  add one to.
*/
extern uint32 faustus_suggestion_buckets(const FaustusRules *rules, const FaustusSuggestion *suggestion,
                                         FaustusBucket out_buckets[FAUSTUS_SUGGESTION_BUCKETS]);

/*
Summary: the Buffer's suggested size: a month of average net income, or the worst
  twelve months of unexpected payments when more. 0 with no income.
*/
extern FaustusAmount faustus_suggestion_buffer_size(FaustusAmount monthly_income, FaustusAmount worst_year_unexpected);

/*
Summary: how long it takes to add what the Buffer lacks, an amount each budget
  period, the running one first.
Params:
  lacking      what is still to add; 0 or less takes no period
  each         what is added per period
  out_periods  out; how many periods it takes
  out_by       out; the last day of the last of them, FAUSTUS_DAY_NONE for none
Errors: each of 0 or less is a programmer error (asserts). Returns FF_NONE, what
  faustus_period_containing says, or FF_OVERFLOW past 1200 periods.
*/
extern FaustusFault faustus_suggestion_buffer_fill(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay today, FaustusAmount lacking,
                                                   FaustusAmount each, uint32 *out_periods, FaustusDay *out_by);

/* ---------------------------------------------------------------------------- */
/* DRAFTS                                                                        */
/* ---------------------------------------------------------------------------- */

/*
Summary: one rule a draft changes. A draft keeps only these, and is laid over
  the rules as they are when it is looked at.
Fields:
  before  the rule as it was when the draft changed it; not there: the draft adds it
  after   as the draft wants it; not there: the draft removes it
*/
typedef struct FaustusDraftEdit {
  FaustusRuleState before;
  FaustusRuleState after;
  FaustusRuleKind  kind;
} FaustusDraftEdit;

/*
Summary: faustus_draft_lay lays a draft's edits over the rules of the period it
  would apply from, and says which no longer fit.
Description:
  Only what an edit changed is laid: each value of `after` that differs from
  `before`, over the rule as it is then. An edit does not fit when its rule is
  gone, when the rule it adds is there already, or when the rules would not pass
  faustus_waterfall_rules_check with it, in that period or one a change still to
  come begins. Edits that only fit together do.
Params:
  now         the current rules
  changes     the stored rule changes, as faustus_rules_at takes them
  from        the first day of the first period the draft would hold for
  out_laid    out, room for edit_count: the edits that fit as changes from `from`,
              still to come, in an order in which they can be made one by one
  out_edits   out, room for edit_count: the edit each of out_laid was made of
  out_faults  out, room for edit_count: FF_NONE, or why the edit does not fit
*/
extern void faustus_draft_lay(NexusDataArena *arena, const FaustusRules *now, const FaustusRuleChange *changes, uint32 change_count,
                              const FaustusChart *chart, FaustusDay from, const FaustusDraftEdit *edits, uint32 edit_count,
                              FaustusRuleChange *out_laid, uint32 *out_edits, uint32 *out_count, FaustusFault *out_faults);

/* Summary: another amount a draft assumes for a schedule; 0: as if it had ended. */
typedef struct FaustusDraftSchedule {
  NexusUUID     schedule;
  FaustusAmount amount;
} FaustusDraftSchedule;

/*
Summary: a debt as a draft looks ahead at it.
Fields:
  terms          of this debt
  owed           what is owed today; 0 or less: repaid, nothing is projected
  planned        what the owner means to pay on top with each required payment: it
                 moves the debt-free date and takes no money in the forecast
  each           assumed on top of each required payment, in place of `planned`;
                 0: none
  once           assumed once, tomorrow; 0: none
  extra_account  the virtual account assumed extras come from; nil: that of the
                 required payment
*/
typedef struct FaustusDraftDebt {
  const FaustusDebtTerms *terms;
  uint32                  term_count;
  NexusUUID               debt;
  NexusUUID               extra_account;

  FaustusAmount   owed;
  FaustusAmount   planned;
  FaustusAmount   each;
  FaustusAmount   once;
  FaustusCurrency currency;
} FaustusDraftDebt;

/*
Summary: the books a draft is looked at over.
Fields:
  income_monthly  faustus_history_income_monthly's: what a period is taken to
                  receive when no income is typed and no schedule brings any;
                  0: not known
*/
typedef struct FaustusDraftBooks {
  const FaustusRules         *rules; /* the current ones */
  const FaustusPeriodFigures *now;   /* the running period's */
  const FaustusCommitment    *commitments;
  const FaustusPayment       *payments;
  uint32                      commitment_count;
  uint32                      payment_count;
  FaustusDay                  today;
  FaustusAmount               income_monthly;
} FaustusDraftBooks;

/*
Summary: what a look ahead assumes.
Fields:
  changes  the stored rule changes, with those of faustus_draft_lay after them
  income   what every period receives, when income_typed
*/
typedef struct FaustusDraftCase {
  const FaustusRuleChange    *changes;
  const FaustusDraftSchedule *schedules;
  const FaustusDraftDebt     *debts;
  uint32                      change_count;
  uint32                      schedule_count;
  uint32                      debt_count;
  FaustusAmount               income;
  boolean                     income_typed;
} FaustusDraftCase;

#define FAUSTUS_DRAFT_NEVER UINT32_MAX_VAL

/* reached: the first period at whose end the account holds the target; FAUSTUS_DRAFT_NEVER: none shown. */
typedef struct FaustusDraftTarget {
  FaustusTarget target;
  uint32        reached;
} FaustusDraftTarget;

/*
Summary: what a look ahead shows. The arrays are in the arena given.
Fields:
  rows             as faustus_waterfall_forecast gives them
  incomes          what each period divides, periods + 1 of them
  debts            when each debt of the case is repaid, in its order
  targets          those of the last period's rules
  income_expected  the incomes come from the schedules; else they are typed, or,
                   with no income schedule, the average of the history, and for
                   the running period what has arrived when that is more
  income_unknown   there is no income to go by: none typed, scheduled or in the
                   history. No row lacks anything then: a shortfall cannot be told
*/
typedef struct FaustusDraftView {
  const FaustusForecast    *rows;
  const FaustusAmount      *incomes;
  const FaustusDebtOutlook *debts;
  const FaustusDraftTarget *targets;
  uint32                    row_count;
  uint32                    target_count;
  boolean                   income_expected;
  boolean                   income_unknown;
} FaustusDraftView;

/*
Summary: faustus_draft_forecast looks ahead under a draft's rules and assumptions.
Description:
  faustus_waterfall_forecast, with the assumptions in place: assumed schedule
  amounts; unless an income is typed, the expected income of the income schedules
  that go to Unassigned, in the running period with what was due since it started
  and is neither received nor skipped, or without such a schedule the history's
  average; a debt's required payments ending once it is repaid, and
  the assumed extra payments taken from their virtual account.
Params: periods  how many coming periods follow the running one
Returns: what faustus_waterfall_forecast, the schedules or the projection say.
*/
extern FaustusFault faustus_draft_forecast(NexusDataArena *arena, const FaustusDraftBooks *books, const FaustusDraftCase *tried, uint32 periods,
                                           FaustusDraftView *out_view);

/* ---------------------------------------------------------------------------- */
/* REPORTS                                                                       */
/* ---------------------------------------------------------------------------- */

/*
Summary: faustus_report_periods lists the budget periods of a stretch, the first
  and the last cut to it, which is what a month means to a report.
Params:
  rules      as faustus_period_containing takes them
  out_count  out; how many there are
Returns: FF_NONE, what faustus_period_containing says, or FF_CAPACITY, with
  out_periods then holding the first `capacity` of them and out_count all.
*/
extern FaustusFault faustus_report_periods(const FaustusPeriodRule *rules, uint32 rule_count, FaustusPeriod stretch, FaustusPeriod *out_periods,
                                           uint32 capacity, uint32 *out_count);

/*
Summary: the year of a report: the budget periods that start within the 12 months
  ending with the one that holds the day.
Returns: FF_NONE or what faustus_period_containing says.
*/
extern FaustusFault faustus_report_year(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay day, FaustusPeriod *out_stretch);

/*
Summary: the same days a year earlier, which a report compares a stretch with.
Params: stretch  in the years 0001 to 9999
*/
extern FaustusPeriod faustus_report_year_before(FaustusPeriod stretch);

/* Summary: whether money of a total was spent or received. */
typedef enum FaustusFlowKind {
  FFK_SPENDING,
  FFK_INCOME,

  FFK_COUNT
} FaustusFlowKind;

/*
Summary: what was spent or received in one period on one category, from one
  virtual account and money account, with one party. Each ID may be nil.
Fields:
  amount  in the report's currency: what was spent, refunds taken off, or what
          was received
  period  the index of the period
*/
typedef struct FaustusTotal {
  NexusUUID       category;
  NexusUUID       virtual_account;
  NexusUUID       account;
  NexusUUID       party;
  FaustusAmount   amount;
  uint32          period;
  FaustusFlowKind kind;
} FaustusTotal;

typedef struct FaustusReport FaustusReport;

/*
Summary: faustus_report_create starts the totals of some periods.
Description:
  What counts is what the outside world's lines say: money under an income
  category, or coming in under none and refunding nothing, is income; all else
  is spending, a refund below zero. Transfers, moves, exchanges, investing,
  borrowing and repaying are neither. A transaction counts by its day. Where
  several money accounts paid, or received, each category is split between them
  by faustus_money_apportion. A foreign amount is converted at the rate given.
Params:
  chart    its categories say which are income; kept: it must outlive the report
  periods  apart and in order; copied
  rates    from a currency into `currency`; of two of one currency the later in
           the array counts; kept
*/
extern FaustusReport *faustus_report_create(NexusDataArena *arena, const FaustusChart *chart, const FaustusPeriod *periods, uint32 period_count,
                                            const FaustusRate *rates, uint32 rate_count, FaustusCurrency currency);

/*
Summary: faustus_report_add counts a transaction into the totals.
Returns: FF_NONE, FF_CURRENCY_UNKNOWN for a missing rate, or FF_OVERFLOW; the
  report is unchanged unless FF_NONE.
*/
extern FaustusFault faustus_report_add(FaustusReport *report, const FaustusTransaction *transaction);

/*
Summary: the next total, by period, then spending before income, then by
  category, virtual account, account and party.
Params: cursor  in and out; 0 to begin. Add nothing while walking.
*/
extern boolean faustus_report_next(FaustusReport *report, uint32 *cursor, FaustusTotal *out_total);

/*
Summary: what a virtual account holds at its period's end, by its figures; below
  zero the budget did not hold.
*/
static NEXUS_MAYBE_UNUSED FaustusAmount faustus_report_held(const FaustusFigure *figure) {
  return figure->before_spending - figure->spent;
}
