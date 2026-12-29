#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

/* ---------------------------------------------------------------------------- */
/* WHAT THE CHECKS SHARE                                                         */
/* ---------------------------------------------------------------------------- */

const FaustusAccount *f_ledger_account_find(const FaustusChart *chart, NexusUUID id) {
  uint32 index;

  for (index = 0u; index < chart->account_count; index++) {
    if (nexus_uint128_compare(chart->accounts[index].id, id)) {
      return &chart->accounts[index];
    }
  }

  return NULL;
}

const FaustusVirtualAccount *f_ledger_virtual_find(const FaustusChart *chart, NexusUUID id) {
  uint32 index;

  for (index = 0u; index < chart->virtual_account_count; index++) {
    if (nexus_uint128_compare(chart->virtual_accounts[index].id, id)) {
      return &chart->virtual_accounts[index];
    }
  }

  return NULL;
}

static const FaustusCategory *f_ledger_category_find(const FaustusChart *chart, NexusUUID id) {
  uint32 index;

  for (index = 0u; index < chart->category_count; index++) {
    if (nexus_uint128_compare(chart->categories[index].id, id)) {
      return &chart->categories[index];
    }
  }

  return NULL;
}

boolean f_ledger_account_holds(const FaustusAccount *account, FaustusCurrency currency) {
  uint32 index;

  for (index = 0u; index < account->currency_count; index++) {
    if (account->currencies[index] == currency) {
      return TRUE;
    }
  }

  return account->currency_count == 0u;
}

/* Summary: a sum of one transaction's 64-bit amounts, or of its refunds', which 128 bits hold. */
static void f_ledger_total_add(NexusInt128 *total, int64 amount) {
  boolean is_exact = nexus_int128_add(*total, nexus_int128_from_int64(amount), total);

  NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a sum of lines left 128 bits");
}

/* An amount under each of some virtual accounts or categories, one part for each: what is left of a purchase, or what a transfer was for. */
typedef struct FaustusLeft {
  FaustusPart   *parts;
  FaustusAmount *amounts;
  uint32         count;
} FaustusLeft;

static void f_ledger_left_add(FaustusLeft *left, NexusUUID name, FaustusAmount amount) {
  uint32 index;

  for (index = 0u; index < left->count; index++) {
    if (nexus_uint128_compare(left->parts[index].id, name)) {
      break;
    }
  }

  if (index == left->count) {
    left->parts[index].id = name;
    left->amounts[index]  = 0;
    left->count++;
  }

  left->amounts[index] += amount;
}

/* Summary: TRUE for a line of money on this account in this currency. */
static boolean f_ledger_line_is_money(const FaustusLine *line, NexusUUID account, FaustusCurrency currency) {
  return line->account_kind == FAK_MONEY && line->currency == currency && nexus_uint128_compare(line->account, account);
}

/* Summary: the rules one line keeps on its own. */
static FaustusFault f_ledger_line_check(const FaustusChart *chart, const FaustusLine *line) {
  const FaustusAccount *account    = NULL;
  boolean               is_own     = f_ledger_kind_is_own(line->account_kind);
  boolean               is_counted = FALSE;
  boolean               has_virtual;
  uint32                digits;

  if ((uint32)line->account_kind >= (uint32)FAK_COUNT) {
    return FF_ACCOUNT_UNKNOWN;
  }

  if (!f_money_digits_find(line->currency, &digits)) {
    return FF_CURRENCY_UNKNOWN;
  }

  if (line->amount == 0 && line->quantity == 0) {
    return FF_AMOUNT_ZERO;
  }

  if (line->quantity != 0 && line->account_kind != FAK_HOLDING) {
    return FF_QUANTITY_MISPLACED;
  }

  if (is_own) {
    account = f_ledger_account_find(chart, line->account);

    if (account == NULL || account->kind != line->account_kind) {
      return FF_ACCOUNT_UNKNOWN;
    }

    if (!f_ledger_account_holds(account, line->currency)) {
      return FF_CURRENCY_NOT_HELD;
    }

    is_counted = account->kind == FAK_MONEY && account->counted;
  } else if (!nexus_identity_uuid_is_nil(line->account)) {
    return FF_ACCOUNT_UNKNOWN;
  }

  has_virtual = !nexus_identity_uuid_is_nil(line->virtual_account);

  if (is_counted && !has_virtual) {
    return FF_VIRTUAL_ACCOUNT_MISSING;
  }

  if (!is_counted && has_virtual) {
    return FF_VIRTUAL_ACCOUNT_MISPLACED;
  }

  if (has_virtual && f_ledger_virtual_find(chart, line->virtual_account) == NULL) {
    return FF_VIRTUAL_ACCOUNT_UNKNOWN;
  }

  if (!nexus_identity_uuid_is_nil(line->category)) {
    if (line->account_kind != FAK_OUTSIDE) {
      return FF_CATEGORY_MISPLACED;
    }

    if (f_ledger_category_find(chart, line->category) == NULL) {
      return FF_CATEGORY_UNKNOWN;
    }
  }

  if (line->moved != FAUSTUS_DAY_NONE && line->account_kind != FAK_MONEY) {
    return FF_DAY_MISPLACED;
  }

  if ((line->flags & FAUSTUS_LINE_ESTIMATED) != 0u && (line->account_kind != FAK_MONEY || line->moved != FAUSTUS_DAY_NONE)) {
    return FF_ESTIMATE_MISPLACED;
  }

  if (line->billed_amount != 0 || line->billed_currency != FAUSTUS_CURRENCY_NONE) {
    boolean is_money_of_another =
        line->account_kind == FAK_MONEY && line->billed_currency != FAUSTUS_CURRENCY_NONE && line->billed_currency != line->currency;
    boolean is_same_way = line->billed_amount != 0 && (line->billed_amount < 0) == (line->amount < 0);

    if (!is_money_of_another || !is_same_way) {
      return FF_BILLED_MISPLACED;
    }

    if (!f_money_digits_find(line->billed_currency, &digits)) {
      return FF_CURRENCY_UNKNOWN;
    }
  }

  return FF_NONE;
}

/*
Summary: TRUE when the lines of every currency add up to zero. The sums are exact: no
count of 64-bit amounts that fits memory overflows 128 bits.
*/
static boolean f_ledger_is_balanced(const FaustusTransaction *transaction) {
  uint32 first;
  uint32 index;

  for (first = 0u; first < transaction->line_count; first++) {
    FaustusCurrency currency = transaction->lines[first].currency;
    NexusInt128     sum      = nexus_int128_from_int64(0);

    /* A currency is summed once, from its first line. */
    for (index = 0u; index < first; index++) {
      if (transaction->lines[index].currency == currency) {
        break;
      }
    }

    if (index < first) {
      continue;
    }

    for (index = first; index < transaction->line_count; index++) {
      if (transaction->lines[index].currency == currency) {
        f_ledger_total_add(&sum, transaction->lines[index].amount);
      }
    }

    if (nexus_int128_compare(sum, nexus_int128_from_int64(0)) != 0) {
      return FALSE;
    }
  }

  return TRUE;
}

/* ---------------------------------------------------------------------------- */
/* THE LEDGER'S RULES                                                            */
/* ---------------------------------------------------------------------------- */

FaustusFault faustus_ledger_category_check(const FaustusChart *chart, NexusUUID category) {
  const FaustusCategory *at = f_ledger_category_find(chart, category);
  uint32                 step;

  if (at == NULL) {
    return FF_CATEGORY_UNKNOWN;
  }

  /* A way up that is longer than the chart goes round. */
  for (step = 0u; !nexus_identity_uuid_is_nil(at->parent); step++) {
    const FaustusCategory *above = f_ledger_category_find(chart, at->parent);

    if (above == NULL) {
      return FF_CATEGORY_UNKNOWN;
    }

    if (step >= chart->category_count) {
      return FF_CATEGORY_LOOP;
    }

    if (above->income != at->income) {
      return FF_CATEGORY_INCOME;
    }

    at = above;
  }

  return FF_NONE;
}

/* Summary: the account a purchase went through is a money account that pays none of it. */
static FaustusFault f_ledger_via_check(const FaustusChart *chart, const FaustusTransaction *transaction, uint32 *out_index) {
  const FaustusAccount *via;
  uint32                index;

  if (nexus_identity_uuid_is_nil(transaction->via)) {
    return FF_NONE;
  }

  via = f_ledger_account_find(chart, transaction->via);

  if (via == NULL || via->kind != FAK_MONEY) {
    return FF_ACCOUNT_UNKNOWN;
  }

  for (index = 0u; index < transaction->line_count; index++) {
    if (nexus_uint128_compare(transaction->lines[index].account, transaction->via)) {
      *out_index = index;

      return FF_VIA_PAYS;
    }
  }

  return FF_NONE;
}

FaustusFault faustus_ledger_transaction_check(const FaustusChart *chart, const FaustusTransaction *transaction, uint32 *out_line) {
  FaustusFault fault = FF_NONE;
  uint32       index = transaction->line_count;
  boolean      is_correction;

  /* A quantity correction, such as a split, moves no money and stands alone. */
  is_correction = transaction->line_count == 1u && transaction->lines[0].account_kind == FAK_HOLDING && transaction->lines[0].amount == 0;

  if (transaction->line_count < 2u && !is_correction) {
    fault = FF_LINES_TOO_FEW;
  } else if (transaction->day == FAUSTUS_DAY_NONE) {
    fault = FF_DAY_MISSING;
  }

  if (fault == FF_NONE) {
    for (index = 0u; index < transaction->line_count; index++) {
      fault = f_ledger_line_check(chart, &transaction->lines[index]);

      if (fault != FF_NONE) {
        break;
      }
    }
  }

  /* Every line is sound; what is left is what they say together. */
  if (fault == FF_NONE) {
    fault = f_ledger_via_check(chart, transaction, &index);
  }

  if (fault == FF_NONE && !f_ledger_is_balanced(transaction)) {
    fault = FF_UNBALANCED;
    index = transaction->line_count;
  }

  if (out_line != NULL && fault != FF_NONE) {
    *out_line = index;
  }

  return fault;
}

/*
Summary: TRUE when `after` says what `before` says. With is_ticking, what a checked
transaction still allows is left out of the comparison: the void mark and line
check marks put on, the day of an unchecked line that had none and the late
mark that day may bring.
*/
static boolean f_ledger_is_unchanged(const FaustusTransaction *before, const FaustusTransaction *after, boolean is_ticking) {
  uint32  marks         = is_ticking ? ((FAUSTUS_TRANSACTION_VOID | FAUSTUS_TRANSACTION_LATE) & ~before->flags) : 0u;
  boolean is_same_links = nexus_uint128_compare(before->party, after->party) && nexus_uint128_compare(before->via, after->via) &&
                          nexus_uint128_compare(before->refunds, after->refunds) && nexus_uint128_compare(before->corrects, after->corrects);
  boolean is_same_head  = before->day == after->day && before->period == after->period && before->line_count == after->line_count &&
                          (after->flags & ~marks) == before->flags;
  uint32  index;

  if (!is_same_links || !is_same_head) {
    return FALSE;
  }

  for (index = 0u; index < before->line_count; index++) {
    const FaustusLine *old  = &before->lines[index];
    const FaustusLine *line = &after->lines[index];

    boolean is_unchecked = (old->flags & FAUSTUS_LINE_CHECKED) == 0u;
    boolean is_ticked    = is_ticking && is_unchecked && old->moved == FAUSTUS_DAY_NONE;
    uint32  line_marks   = is_ticking ? (FAUSTUS_LINE_CHECKED & ~old->flags) : 0u;
    /* Money that has moved is no estimate any more. */
    uint32 line_flags = is_ticked && line->moved != FAUSTUS_DAY_NONE ? old->flags & ~FAUSTUS_LINE_ESTIMATED : old->flags;

    boolean is_same_names = nexus_uint128_compare(old->account, line->account) &&
                            nexus_uint128_compare(old->virtual_account, line->virtual_account) &&
                            nexus_uint128_compare(old->category, line->category);
    boolean is_same_figures =
        old->amount == line->amount && old->quantity == line->quantity && old->currency == line->currency && old->account_kind == line->account_kind;
    boolean is_same_bill = old->billed_amount == line->billed_amount && old->billed_currency == line->billed_currency;

    if (!is_same_names || !is_same_figures || !is_same_bill || (line->flags & ~line_marks) != line_flags ||
        (!is_ticked && old->moved != line->moved)) {
      return FALSE;
    }
  }

  return TRUE;
}

/*
Summary: how many lines of a transaction are the same entry as `like`: the same money on
the same accounts. An estimate is the same entry whatever it turns out to be.
*/
static uint32 f_ledger_entry_count(const FaustusTransaction *transaction, const FaustusLine *like) {
  uint32 count = 0u;
  uint32 index;

  for (index = 0u; transaction != NULL && index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];

    if (nexus_uint128_compare(line->account, like->account) && nexus_uint128_compare(line->virtual_account, like->virtual_account) &&
        (line->amount == like->amount || (line->flags & FAUSTUS_LINE_ESTIMATED) != 0u) && line->quantity == like->quantity &&
        line->currency == like->currency) {
      count++;
    }
  }

  return count;
}

FaustusFault faustus_ledger_change_check(const FaustusChart *chart, const FaustusTransaction *before, const FaustusTransaction *after,
                                         FaustusDay today, uint32 *out_line) {
  FaustusFault fault;
  uint32       index;
  boolean      is_checked = FALSE;

  NEXUS_PROGRAM_PRECONDITION(before == NULL || nexus_uint128_compare(before->id, after->id), "faustus: two transactions, not one change");

  fault = faustus_ledger_transaction_check(chart, after, out_line);

  if (fault != FF_NONE) {
    return fault;
  }

  for (index = 0u; index < after->line_count; index++) {
    if (after->day > today || after->lines[index].moved > today) {
      fault = FF_DAY_FUTURE;

      break;
    }
  }

  for (index = 0u; before != NULL && index < before->line_count; index++) {
    is_checked = is_checked || (before->lines[index].flags & FAUSTUS_LINE_CHECKED) != 0u;
  }

  if (fault == FF_NONE && before != NULL && (before->flags & FAUSTUS_TRANSACTION_VOID) != 0u && !f_ledger_is_unchanged(before, after, FALSE)) {
    fault = FF_VOID_FINAL;
  }

  if (fault == FF_NONE && is_checked && !f_ledger_is_unchanged(before, after, TRUE)) {
    fault = FF_CHECKED;
  }

  index = after->line_count;

  if (fault == FF_NONE && (before == NULL || !nexus_uint128_compare(before->via, after->via))) {
    const FaustusAccount *via = f_ledger_account_find(chart, after->via);

    fault = via != NULL && via->closed ? FF_ACCOUNT_CLOSED : FF_NONE;
  }

  if (fault == FF_NONE) {
    for (index = 0u; index < after->line_count; index++) {
      const FaustusLine           *line            = &after->lines[index];
      const FaustusAccount        *account         = f_ledger_account_find(chart, line->account);
      const FaustusVirtualAccount *virtual_account = f_ledger_virtual_find(chart, line->virtual_account);

      boolean is_closed = (account != NULL && account->closed) || (virtual_account != NULL && virtual_account->closed);

      if (is_closed && f_ledger_entry_count(after, line) > f_ledger_entry_count(before, line)) {
        fault = FF_ACCOUNT_CLOSED;

        break;
      }
    }
  }

  if (out_line != NULL && fault != FF_NONE) {
    *out_line = index;
  }

  return fault;
}

/* ---------------------------------------------------------------------------- */
/* MOVES, TRANSFERS AND EXCHANGES                                                */
/* ---------------------------------------------------------------------------- */

/* Summary: TRUE when an amount of this ID is taken after the bound's: the larger amount first, then the smaller ID. */
static boolean f_ledger_share_follows(FaustusAmount amount, NexusUUID id, FaustusAmount bound, NexusUUID bound_id) {
  return amount < bound || (amount == bound && nexus_identity_uuid_precedes(bound_id, id));
}

/* Summary: an account whose money may be divided anew in this currency: counted, open and holding it. */
static boolean f_ledger_account_stands(const FaustusAccount *account, FaustusCurrency currency) {
  return account->kind == FAK_MONEY && account->counted && !account->closed && f_ledger_account_holds(account, currency);
}

/* Summary: one side of a transfer or exchange, when there is room. */
static void f_ledger_side(NexusUUID account, NexusUUID virtual_account, FaustusCurrency currency, FaustusAmount amount, FaustusDay moved,
                          FaustusLine *out_lines, uint32 capacity, uint32 at) {
  if (at < capacity) {
    out_lines[at] = faustus_ledger_line_money(account, virtual_account, currency, amount, moved);
  }
}

/* Summary: the two lines that move an amount between two virtual accounts on one money account, when there is room. */
static void f_ledger_move_pair(NexusUUID account, NexusUUID from, NexusUUID into, FaustusCurrency currency, FaustusAmount amount, FaustusDay day,
                               FaustusLine *out_lines, uint32 capacity, uint32 at) {
  if (at + 2u > capacity) {
    return;
  }

  f_ledger_side(account, from, currency, -amount, day, out_lines, capacity, at);
  f_ledger_side(account, into, currency, amount, day, out_lines, capacity, at + 1u);
}

FaustusFault faustus_ledger_move_lines(const FaustusChart *chart, const FaustusBalances *balances, NexusUUID from, NexusUUID into,
                                       FaustusAmount amount, FaustusCurrency currency, FaustusDay day, FaustusLine *out_lines, uint32 capacity,
                                       uint32 *out_count) {
  const FaustusAccount *fullest       = NULL;
  FaustusAmount         fullest_total = 0;
  FaustusAmount         left          = amount;
  FaustusAmount         last_share    = INT64_MAX_VAL;
  NexusUUID             last_id       = nexus_identity_uuid_nil();
  uint32                count         = 0u;
  uint32                index;
  uint32                other;

  NEXUS_PROGRAM_PRECONDITION(amount > 0, "faustus: a move is of an amount above zero");

  if (nexus_uint128_compare(from, into)) {
    return FF_SAME_PLACE;
  }

  /* The account with the most money, for what the source does not cover. */
  for (index = 0u; index < chart->account_count; index++) {
    const FaustusAccount *account = &chart->accounts[index];
    FaustusAmount         total   = 0;

    if (!f_ledger_account_stands(account, currency)) {
      continue;
    }

    for (other = 0u; other < chart->virtual_account_count; other++) {
      total += faustus_balances_share(balances, account->id, chart->virtual_accounts[other].id, currency);
    }

    if (fullest == NULL || f_ledger_share_follows(fullest_total, fullest->id, total, account->id)) {
      fullest       = account;
      fullest_total = total;
    }
  }

  if (fullest == NULL) {
    return FF_NO_MONEY_ACCOUNT;
  }

  /* The accounts that hold some of the source, the most first. */
  for (;;) {
    const FaustusAccount *next       = NULL;
    FaustusAmount         next_share = 0;
    FaustusAmount         taken;

    if (left <= 0) {
      break;
    }

    for (index = 0u; index < chart->account_count; index++) {
      const FaustusAccount *account = &chart->accounts[index];
      FaustusAmount         share;

      if (!f_ledger_account_stands(account, currency)) {
        continue;
      }

      share = faustus_balances_share(balances, account->id, from, currency);

      if (share > 0 && f_ledger_share_follows(share, account->id, last_share, last_id) &&
          (next == NULL || f_ledger_share_follows(next_share, next->id, share, account->id))) {
        next       = account;
        next_share = share;
      }
    }

    if (next == NULL) {
      break;
    }

    taken = next_share < left ? next_share : left;
    f_ledger_move_pair(next->id, from, into, currency, taken, day, out_lines, capacity, count);
    count += 2u;
    left -= taken;
    last_share = next_share;
    last_id    = next->id;
  }

  if (left > 0) {
    /* Every account with some of the source has a pair by now, the fullest one too if it is among them. */
    if (faustus_balances_share(balances, fullest->id, from, currency) > 0) {
      for (index = 0u; index + 1u < count && index + 1u < capacity; index += 2u) {
        if (nexus_uint128_compare(out_lines[index].account, fullest->id)) {
          out_lines[index].amount -= left;
          out_lines[index + 1u].amount += left;
        }
      }
    } else {
      f_ledger_move_pair(fullest->id, from, into, currency, left, day, out_lines, capacity, count);
      count += 2u;
    }
  }

  *out_count = count;

  return count > capacity ? FF_CAPACITY : FF_NONE;
}

FaustusFault faustus_ledger_transfer_lines(const FaustusChart *chart, const FaustusBalances *balances, NexusUUID from, NexusUUID into,
                                           NexusUUID virtual_account, FaustusAmount amount, FaustusCurrency currency, FaustusDay left,
                                           FaustusDay arrived, FaustusLine *out_lines, uint32 capacity, uint32 *out_count) {
  const FaustusAccount *source      = f_ledger_account_find(chart, from);
  const FaustusAccount *destination = f_ledger_account_find(chart, into);
  NexusUUID             none        = nexus_identity_uuid_nil();
  NexusUUID             unassigned  = faustus_ledger_unassigned_id();
  NexusUUID             named       = virtual_account;
  NexusUUID             last_id     = nexus_identity_uuid_nil();
  FaustusAmount         last_share  = INT64_MAX_VAL;
  FaustusAmount         remaining   = amount;
  FaustusAmount         unclaimed   = 0;
  uint32                count       = 0u;
  uint32                index;

  NEXUS_PROGRAM_PRECONDITION(amount > 0, "faustus: a transfer is of an amount above zero");

  if (source == NULL || source->kind != FAK_MONEY || destination == NULL || destination->kind != FAK_MONEY) {
    return FF_ACCOUNT_UNKNOWN;
  }

  if (nexus_uint128_compare(from, into)) {
    return FF_SAME_PLACE;
  }

  if (!source->counted) {
    /* Nothing of it is for anything yet. */
    if (!destination->counted) {
      named = none;
    } else if (nexus_identity_uuid_is_nil(named)) {
      named = unassigned;
    }

    f_ledger_side(from, none, currency, -amount, left, out_lines, capacity, 0u);
    f_ledger_side(into, named, currency, amount, arrived, out_lines, capacity, 1u);
    *out_count = 2u;

    return capacity < 2u ? FF_CAPACITY : FF_NONE;
  }

  for (;;) {
    NexusUUID     chosen = named;
    FaustusAmount taken  = remaining;

    if (remaining <= 0) {
      break;
    }

    if (nexus_identity_uuid_is_nil(named)) {
      /* The next largest share of the source that an open virtual account has there. */
      boolean       is_found   = FALSE;
      FaustusAmount next_share = 0;

      for (index = 0u; index < chart->virtual_account_count; index++) {
        const FaustusVirtualAccount *each  = &chart->virtual_accounts[index];
        FaustusAmount                share = each->closed ? 0 : faustus_balances_share(balances, from, each->id, currency);

        if (share > 0 && f_ledger_share_follows(share, each->id, last_share, last_id) &&
            (!is_found || f_ledger_share_follows(next_share, chosen, share, each->id))) {
          is_found   = TRUE;
          chosen     = each->id;
          next_share = share;
        }
      }

      if (!is_found) {
        unclaimed = remaining;

        break;
      }

      taken      = next_share < remaining ? next_share : remaining;
      last_share = next_share;
      last_id    = chosen;
    }

    f_ledger_side(from, chosen, currency, -taken, left, out_lines, capacity, count);
    count += 1u;

    if (destination->counted) {
      f_ledger_side(into, chosen, currency, taken, arrived, out_lines, capacity, count);
      count += 1u;
    }

    remaining -= taken;
  }

  if (unclaimed > 0) {
    /* What no share covers is Unassigned's, in the lines it has when it was among them. */
    boolean is_among = faustus_balances_share(balances, from, unassigned, currency) > 0;

    for (index = 0u; is_among && index < count && index < capacity; index++) {
      if (nexus_uint128_compare(out_lines[index].virtual_account, unassigned)) {
        out_lines[index].amount += out_lines[index].amount < 0 ? -unclaimed : unclaimed;
      }
    }

    if (!is_among) {
      f_ledger_side(from, unassigned, currency, -unclaimed, left, out_lines, capacity, count);
      count += 1u;

      if (destination->counted) {
        f_ledger_side(into, unassigned, currency, unclaimed, arrived, out_lines, capacity, count);
        count += 1u;
      }
    }
  }

  /* An account that is not counted gets it in one line. */
  if (!destination->counted) {
    f_ledger_side(into, none, currency, amount, arrived, out_lines, capacity, count);
    count += 1u;
  }

  *out_count = count;

  return count > capacity ? FF_CAPACITY : FF_NONE;
}

/*
Summary: what a transfer's money on one account was for: a part for each virtual account
of its lines there, `way` -1 for what left and 1 for what arrived.
*/
static void f_ledger_kept_read(const FaustusTransaction *before, NexusUUID account, FaustusCurrency currency, int32 way, FaustusLeft *out_kept) {
  uint32 index;

  for (index = 0u; index < before->line_count; index++) {
    const FaustusLine *line = &before->lines[index];

    boolean is_that_way = way < 0 ? line->amount < 0 : line->amount > 0;

    if (is_that_way && !nexus_identity_uuid_is_nil(line->virtual_account) && f_ledger_line_is_money(line, account, currency)) {
      f_ledger_left_add(out_kept, line->virtual_account, line->amount);
    }
  }
}

FaustusFault faustus_ledger_transfer_again(const FaustusChart *chart, const FaustusTransaction *before, NexusUUID from, NexusUUID into,
                                           FaustusAmount amount, FaustusCurrency currency, FaustusDay left, FaustusDay arrived,
                                           FaustusLine *out_lines, uint32 capacity, uint32 *out_count) {
  const FaustusAccount *source      = f_ledger_account_find(chart, from);
  const FaustusAccount *destination = f_ledger_account_find(chart, into);
  NexusUUID             none        = nexus_identity_uuid_nil();
  NexusDataArena        arena;
  FaustusLeft           kept;
  FaustusFault          fault = FF_NONE;
  uint32                count = 0u;
  uint32                index;

  NEXUS_PROGRAM_PRECONDITION(amount > 0, "faustus: a transfer is of an amount above zero");

  if (source == NULL || source->kind != FAK_MONEY || destination == NULL || destination->kind != FAK_MONEY) {
    return FF_ACCOUNT_UNKNOWN;
  }

  if (nexus_uint128_compare(from, into)) {
    return FF_SAME_PLACE;
  }

  nexus_data_arena_initialize(&arena);
  kept.parts   = (FaustusPart *)nexus_data_arena_allocate(&arena, ((uint_large)before->line_count + 1u) * NEXUS_SIZEOF(FaustusPart));
  kept.amounts = (FaustusAmount *)nexus_data_arena_allocate(&arena, ((uint_large)before->line_count + 1u) * NEXUS_SIZEOF(FaustusAmount));
  kept.count   = 0u;

  /* The side that says what the money is for: the source when it is counted. */
  if (source->counted) {
    f_ledger_kept_read(before, from, currency, -1, &kept);
  } else if (destination->counted) {
    f_ledger_kept_read(before, into, currency, 1, &kept);
  }

  if (kept.count > 0u) {
    for (index = 0u; index < kept.count; index++) {
      kept.parts[index].weight = nexus_int64_magnitude(kept.amounts[index]);
    }

    fault = faustus_money_apportion(amount, kept.parts, kept.count, kept.amounts);
  }

  for (index = 0u; fault == FF_NONE && index < kept.count; index++) {
    NexusUUID     holder = kept.parts[index].id;
    FaustusAmount share  = kept.amounts[index];

    if (share == 0) {
      continue;
    }

    if (source->counted) {
      f_ledger_side(from, holder, currency, -share, left, out_lines, capacity, count);
      count++;
    }

    if (destination->counted) {
      f_ledger_side(into, holder, currency, share, arrived, out_lines, capacity, count);
      count++;
    }
  }

  /* A side that is not counted has one line for the whole. */
  if (fault == FF_NONE && kept.count > 0u && !source->counted) {
    f_ledger_side(from, none, currency, -amount, left, out_lines, capacity, count);
    count++;
  }

  if (fault == FF_NONE && kept.count > 0u && !destination->counted) {
    f_ledger_side(into, none, currency, amount, arrived, out_lines, capacity, count);
    count++;
  }

  nexus_data_arena_release(&arena);

  if (fault == FF_NONE) {
    *out_count = count;
    fault      = count > capacity ? FF_CAPACITY : FF_NONE;
  }

  return fault;
}

FaustusFault faustus_ledger_exchange_lines(const FaustusChart *chart, NexusUUID from, NexusUUID into, NexusUUID virtual_account, FaustusAmount sent,
                                           FaustusCurrency currency, FaustusAmount received, FaustusCurrency received_currency, FaustusDay left,
                                           FaustusDay arrived, FaustusLine out_lines[FAUSTUS_EXCHANGE_LINES]) {
  const FaustusAccount *source      = f_ledger_account_find(chart, from);
  const FaustusAccount *destination = f_ledger_account_find(chart, into);
  NexusUUID             none        = nexus_identity_uuid_nil();
  NexusUUID             named;

  NEXUS_PROGRAM_PRECONDITION(sent > 0 && received > 0, "faustus: an exchange is of amounts above zero");
  NEXUS_PROGRAM_PRECONDITION(currency != received_currency, "faustus: an exchange is of two currencies");

  if (source == NULL || source->kind != FAK_MONEY || destination == NULL || destination->kind != FAK_MONEY) {
    return FF_ACCOUNT_UNKNOWN;
  }

  named = nexus_identity_uuid_is_nil(virtual_account) ? faustus_ledger_unassigned_id() : virtual_account;

  out_lines[0] = faustus_ledger_line_money(from, source->counted ? named : none, currency, -sent, left);
  out_lines[1] = faustus_ledger_line_money(into, destination->counted ? named : none, received_currency, received, arrived);
  out_lines[2] = faustus_ledger_line_other(FAK_EXCHANGE, none, none, currency, sent);
  out_lines[3] = faustus_ledger_line_other(FAK_EXCHANGE, none, none, received_currency, -received);

  return FF_NONE;
}

/* ---------------------------------------------------------------------------- */
/* TICKING OFF AND DUPLICATES                                                    */
/* ---------------------------------------------------------------------------- */

uint32 faustus_ledger_moved_mark(const FaustusTransaction *transaction, NexusUUID account, FaustusDay day, FaustusLine *out_lines) {
  boolean is_any = nexus_identity_uuid_is_nil(account);
  uint32  marked = 0u;
  uint32  index;

  for (index = 0u; index < transaction->line_count; index++) {
    FaustusLine *line = &out_lines[index];

    *line = transaction->lines[index];

    if ((transaction->flags & FAUSTUS_TRANSACTION_VOID) == 0u && line->account_kind == FAK_MONEY && line->moved == FAUSTUS_DAY_NONE &&
        (is_any || nexus_uint128_compare(line->account, account))) {
      line->moved = day;
      line->flags &= ~FAUSTUS_LINE_ESTIMATED;
      marked++;
    }
  }

  return marked;
}

/* Summary: what a transaction does to the balance of one account in one currency. */
static NexusInt128 f_ledger_account_change(const FaustusTransaction *transaction, NexusUUID account, FaustusCurrency currency) {
  NexusInt128 sum = nexus_int128_from_int64(0);
  uint32      index;

  for (index = 0u; index < transaction->line_count; index++) {
    if (f_ledger_line_is_money(&transaction->lines[index], account, currency)) {
      f_ledger_total_add(&sum, transaction->lines[index].amount);
    }
  }

  return sum;
}

boolean faustus_ledger_duplicate_check(const FaustusTransaction *first, const FaustusTransaction *second) {
  boolean is_void = ((first->flags | second->flags) & FAUSTUS_TRANSACTION_VOID) != 0u;
  boolean is_near = first->day <= second->day + FAUSTUS_DUPLICATE_DAYS && second->day <= first->day + FAUSTUS_DUPLICATE_DAYS;
  uint32  index;

  if (is_void || !is_near || nexus_uint128_compare(first->id, second->id)) {
    return FALSE;
  }

  for (index = 0u; index < first->line_count; index++) {
    const FaustusLine *line = &first->lines[index];
    NexusInt128        change;

    if (line->account_kind != FAK_MONEY) {
      continue;
    }

    change = f_ledger_account_change(first, line->account, line->currency);

    if (nexus_int128_compare(change, nexus_int128_from_int64(0)) != 0 &&
        nexus_int128_compare(change, f_ledger_account_change(second, line->account, line->currency)) == 0) {
      return TRUE;
    }
  }

  return FALSE;
}

/* ---------------------------------------------------------------------------- */
/* VOIDING, REFUNDS AND CORRECTIONS                                              */
/* ---------------------------------------------------------------------------- */

FaustusFault faustus_ledger_void_check(const FaustusTransaction *transaction, const FaustusTransaction *linked, uint32 linked_count) {
  uint32 index;

  if ((transaction->flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
    return FF_VOID_FINAL;
  }

  for (index = 0u; index < linked_count; index++) {
    if ((linked[index].flags & FAUSTUS_TRANSACTION_VOID) == 0u && nexus_uint128_compare(linked[index].refunds, transaction->id)) {
      return FF_REFUNDED;
    }
  }

  return FF_NONE;
}

FaustusFault faustus_ledger_edit_check(const FaustusTransaction *transaction, const FaustusTransaction *linked, uint32 linked_count) {
  FaustusFault fault = faustus_ledger_void_check(transaction, linked, linked_count);

  if (fault == FF_NONE && !nexus_identity_uuid_is_nil(transaction->refunds)) {
    fault = FF_REFUND_FIXED;
  }

  return fault;
}

/* Summary: splits an amount in proportion to what is left of each, which it does not pass. */
static FaustusFault f_ledger_left_split(FaustusLeft *left, FaustusAmount amount) {
  uint32 index;

  for (index = 0u; index < left->count; index++) {
    left->parts[index].weight = left->amounts[index] > 0 ? (uint64)left->amounts[index] : 0u;
  }

  return faustus_money_apportion(amount, left->parts, left->count, left->amounts);
}

FaustusFault faustus_ledger_refund_lines(const FaustusTransaction *purchase, const FaustusTransaction *linked, uint32 linked_count,
                                         const FaustusAccount *account, FaustusAmount amount, FaustusDay moved, FaustusLine *out_lines,
                                         uint32 capacity, uint32 *out_count) {
  NexusDataArena  arena;
  FaustusLeft     spent_on;
  FaustusLeft     paid_from;
  FaustusCurrency currency = purchase->line_count > 0u ? purchase->lines[0].currency : FAUSTUS_CURRENCY_NONE;
  NexusUUID       none     = nexus_identity_uuid_nil();
  NexusInt128     spent    = nexus_int128_from_int64(0);
  NexusInt128     paid     = nexus_int128_from_int64(0); /* below zero: it left */
  FaustusFault    fault    = FF_NONE;
  uint32          count    = 0u;
  uint32          index;
  uint32          other;

  NEXUS_PROGRAM_PRECONDITION(amount > 0, "faustus: a refund is of an amount above zero");

  if ((purchase->flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
    return FF_VOID_FINAL;
  }

  if (!nexus_identity_uuid_is_nil(purchase->refunds)) {
    return FF_NOT_PURCHASE;
  }

  /* What is corrected when it is debited could then be less than was returned. */
  for (index = 0u; index < purchase->line_count; index++) {
    if ((purchase->lines[index].flags & FAUSTUS_LINE_ESTIMATED) != 0u) {
      return FF_STILL_ESTIMATED;
    }
  }

  nexus_data_arena_initialize(&arena);
  spent_on.parts    = (FaustusPart *)nexus_data_arena_allocate(&arena, ((uint_large)purchase->line_count + 1u) * NEXUS_SIZEOF(FaustusPart));
  spent_on.amounts  = (FaustusAmount *)nexus_data_arena_allocate(&arena, ((uint_large)purchase->line_count + 1u) * NEXUS_SIZEOF(FaustusAmount));
  spent_on.count    = 0u;
  paid_from.parts   = (FaustusPart *)nexus_data_arena_allocate(&arena, ((uint_large)purchase->line_count + 1u) * NEXUS_SIZEOF(FaustusPart));
  paid_from.amounts = (FaustusAmount *)nexus_data_arena_allocate(&arena, ((uint_large)purchase->line_count + 1u) * NEXUS_SIZEOF(FaustusAmount));
  paid_from.count   = 0u;

  /*
  What was paid: money out, to the outside world, all in one currency. The
  totals are kept within 64 bits, so that no part of them leaves it either.
  */
  for (index = 0u; fault == FF_NONE && index < purchase->line_count; index++) {
    const FaustusLine *line     = &purchase->lines[index];
    boolean            is_world = line->account_kind == FAK_OUTSIDE;

    if (line->currency != currency || (!is_world && line->account_kind != FAK_MONEY) || (is_world && line->amount < 0) ||
        (!is_world && line->amount > 0)) {
      fault = FF_NOT_PURCHASE;
    } else if (is_world) {
      f_ledger_total_add(&spent, line->amount);
    } else {
      f_ledger_total_add(&paid, line->amount);
    }

    if (nexus_int128_compare(spent, nexus_int128_from_int64(INT64_MAX_VAL)) > 0 ||
        nexus_int128_compare(paid, nexus_int128_from_int64(-INT64_MAX_VAL)) < 0) {
      fault = FF_OVERFLOW;
    }

    if (fault == FF_NONE && is_world) {
      f_ledger_left_add(&spent_on, line->category, line->amount);
    } else if (fault == FF_NONE) {
      NexusUUID holder = nexus_identity_uuid_is_nil(line->virtual_account) ? faustus_ledger_unassigned_id() : line->virtual_account;

      f_ledger_left_add(&paid_from, holder, -line->amount);
    }
  }

  if (fault == FF_NONE && (spent_on.count == 0u || paid_from.count == 0u || nexus_int128_compare(spent, nexus_int128_from_int64(0)) == 0)) {
    fault = FF_NOT_PURCHASE;
  }

  /* Less what the refunds before this one returned: `spent` is then what is left. */
  for (other = 0u; fault == FF_NONE && other < linked_count; other++) {
    const FaustusTransaction *earlier = &linked[other];

    if ((earlier->flags & FAUSTUS_TRANSACTION_VOID) != 0u || !nexus_uint128_compare(earlier->refunds, purchase->id)) {
      continue;
    }

    for (index = 0u; fault == FF_NONE && index < earlier->line_count; index++) {
      const FaustusLine *line = &earlier->lines[index];

      if (line->account_kind == FAK_OUTSIDE) {
        f_ledger_total_add(&spent, line->amount);
      }

      if (line->amount == INT64_MIN_VAL || nexus_int128_compare(spent, nexus_int128_from_int64(0)) < 0) {
        fault = FF_REFUND_OVER;
      } else if (line->account_kind == FAK_OUTSIDE) {
        f_ledger_left_add(&spent_on, line->category, line->amount);
      } else if (line->amount > 0 && !nexus_identity_uuid_is_nil(line->virtual_account)) {
        f_ledger_left_add(&paid_from, line->virtual_account, -line->amount);
      }
    }
  }

  if (fault == FF_NONE && nexus_int128_compare(nexus_int128_from_int64(amount), spent) > 0) {
    fault = FF_REFUND_OVER;
  }

  if (fault == FF_NONE && !account->counted) {
    /* It is for nothing there: one line. */
    paid_from.parts[0].id = none;
    paid_from.amounts[0]  = 1;
    paid_from.count       = 1u;
  }

  if (fault == FF_NONE) {
    fault = f_ledger_left_split(&paid_from, amount);
  }

  if (fault == FF_NONE) {
    fault = f_ledger_left_split(&spent_on, amount);
  }

  /* The lines are counted, and written only when all of them fit. */
  if (fault == FF_NONE) {
    for (index = 0u; index < paid_from.count; index++) {
      count += paid_from.amounts[index] != 0 ? 1u : 0u;
    }

    for (index = 0u; index < spent_on.count; index++) {
      count += spent_on.amounts[index] != 0 ? 1u : 0u;
    }

    *out_count = count;
    fault      = count > capacity ? FF_CAPACITY : FF_NONE;
  }

  if (fault == FF_NONE) {
    count = 0u;

    for (index = 0u; index < paid_from.count; index++) {
      if (paid_from.amounts[index] != 0) {
        out_lines[count] = faustus_ledger_line_money(account->id, paid_from.parts[index].id, currency, paid_from.amounts[index], moved);
        count++;
      }
    }

    for (index = 0u; index < spent_on.count; index++) {
      if (spent_on.amounts[index] != 0) {
        out_lines[count] = faustus_ledger_line_other(FAK_OUTSIDE, none, spent_on.parts[index].id, currency, -spent_on.amounts[index]);
        count++;
      }
    }
  }

  nexus_data_arena_release(&arena);

  return fault;
}

FaustusFault faustus_ledger_links_check(const FaustusTransaction *transaction, const FaustusTransaction *linked, uint32 linked_count) {
  const FaustusTransaction *corrected = NULL;
  const FaustusTransaction *purchase  = NULL;
  FaustusTransaction       *others;
  NexusDataArena            arena;
  FaustusAccount            account;
  NexusInt128               returned    = nexus_int128_from_int64(0);
  boolean                   is_replaced = FALSE;
  FaustusFault              fault;
  int64                     amount = 0;
  uint32                    count  = 0u;
  uint32                    needed = 0u;
  uint32                    index;

  if ((transaction->flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
    return FF_NONE;
  }

  for (index = 0u; index < linked_count; index++) {
    const FaustusTransaction *each    = &linked[index];
    boolean                   is_live = (each->flags & FAUSTUS_TRANSACTION_VOID) == 0u;

    if (nexus_uint128_compare(each->id, transaction->corrects)) {
      corrected = each;
    }

    if (nexus_uint128_compare(each->id, transaction->refunds)) {
      purchase = each;
    }

    is_replaced =
        is_replaced || (is_live && !nexus_uint128_compare(each->id, transaction->id) && nexus_uint128_compare(each->corrects, transaction->corrects));
  }

  if (!nexus_identity_uuid_is_nil(transaction->corrects) &&
      (corrected == NULL || (corrected->flags & FAUSTUS_TRANSACTION_VOID) == 0u || is_replaced)) {
    return FF_CORRECTS_LIVE;
  }

  if (nexus_identity_uuid_is_nil(transaction->refunds)) {
    return FF_NONE;
  }

  if (purchase == NULL) {
    return FF_NOT_PURCHASE;
  }

  if (transaction->day < purchase->day) {
    return FF_REFUND_EARLY;
  }

  for (index = 0u; index < transaction->line_count; index++) {
    if (transaction->lines[index].account_kind == FAK_OUTSIDE) {
      f_ledger_total_add(&returned, transaction->lines[index].amount);
    }
  }

  if (!nexus_int128_negate(returned, &returned) || !nexus_int128_to_int64(returned, &amount)) {
    return FF_OVERFLOW;
  }

  if (amount <= 0) {
    return FF_NOT_PURCHASE;
  }

  /* As if it were made now, after the others: only whether it may be is asked. */
  nexus_data_arena_initialize(&arena);
  others = (FaustusTransaction *)nexus_data_arena_allocate(&arena, ((uint_large)linked_count + 1u) * NEXUS_SIZEOF(*others));

  for (index = 0u; index < linked_count; index++) {
    if (!nexus_uint128_compare(linked[index].id, transaction->id)) {
      others[count] = linked[index];
      count++;
    }
  }

  nexus_memory_object_clear(account);
  fault = faustus_ledger_refund_lines(purchase, others, count, &account, amount, FAUSTUS_DAY_NONE, NULL, 0u, &needed);
  nexus_data_arena_release(&arena);

  return fault == FF_CAPACITY ? FF_NONE : fault;
}

FaustusFault faustus_ledger_estimate_correct(FaustusLine *lines, uint32 line_count, uint32 line_index, FaustusAmount amount) {
  NexusDataArena arena;
  NexusInt128    side;
  FaustusFault   fault;
  int64          other_amount = 0;

  FaustusLine   *line;
  FaustusPart   *parts;
  FaustusAmount *shares;
  uint32        *others;

  uint32  part_total = 0u;
  uint32  index;
  boolean is_out;
  boolean is_exact;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(line_index < line_count, "faustus: no such line");
  line = &lines[line_index];

  if ((line->flags & FAUSTUS_LINE_ESTIMATED) == 0u) {
    return FF_NOT_ESTIMATED;
  }

  if (amount == 0) {
    return FF_AMOUNT_ZERO;
  }

  is_out = line->amount < 0;
  NEXUS_PROGRAM_PRECONDITION((amount < 0) == is_out, "faustus: a correction turns no money round");

  nexus_data_arena_initialize(&arena);
  parts  = (FaustusPart *)nexus_data_arena_allocate(&arena, (uint_large)line_count * NEXUS_SIZEOF(*parts));
  shares = (FaustusAmount *)nexus_data_arena_allocate(&arena, (uint_large)line_count * NEXUS_SIZEOF(*shares));
  others = (uint32 *)nexus_data_arena_allocate(&arena, (uint_large)line_count * NEXUS_SIZEOF(*others));
  side   = nexus_int128_from_int64(amount);

  /* The other side is split anew over its lines, to add up to what this side now comes to. */
  for (index = 0u; index < line_count; index++) {
    const FaustusLine *each = &lines[index];

    if (index == line_index || each->currency != line->currency) {
      continue;
    }

    if ((each->amount < 0) == is_out) {
      f_ledger_total_add(&side, each->amount);
    } else {
      parts[part_total].id     = each->category;
      parts[part_total].weight = nexus_int64_magnitude(each->amount);
      others[part_total]       = index;
      part_total++;
    }
  }

  NEXUS_PROGRAM_PRECONDITION(part_total > 0u, "faustus: a transaction adds up before it is corrected");
  is_exact = nexus_int128_negate(side, &side);
  fault    = is_exact && nexus_int128_to_int64(side, &other_amount) ? faustus_money_apportion(other_amount, parts, part_total, shares) : FF_OVERFLOW;

  if (fault == FF_NONE) {
    line->amount = amount;
    line->flags &= ~FAUSTUS_LINE_ESTIMATED;

    for (index = 0u; index < part_total; index++) {
      lines[others[index]].amount = shares[index];
    }
  }

  nexus_data_arena_release(&arena);

  return fault;
}

FaustusFault faustus_ledger_paying_change(const FaustusChart *chart, const FaustusTransaction *purchase, NexusUUID from, NexusUUID into,
                                          FaustusTransaction *out_transaction, FaustusLine *out_lines) {
  const FaustusAccount *destination = f_ledger_account_find(chart, into);
  boolean               is_spent    = FALSE;
  boolean               is_payer    = FALSE;
  boolean               has_left    = FALSE;
  uint32                index;

  if (nexus_uint128_compare(from, into)) {
    return FF_SAME_PLACE;
  }

  if (destination == NULL || destination->kind != FAK_MONEY) {
    return FF_ACCOUNT_UNKNOWN;
  }

  for (index = 0u; index < purchase->line_count; index++) {
    const FaustusLine *line = &purchase->lines[index];

    is_spent = is_spent || (line->account_kind == FAK_OUTSIDE && line->amount > 0);

    if (line->account_kind == FAK_MONEY && nexus_uint128_compare(line->account, from)) {
      is_payer = TRUE;
      has_left = has_left || line->moved != FAUSTUS_DAY_NONE;
    }
  }

  if (!is_spent) {
    return FF_NOT_PURCHASE;
  }

  if (!is_payer) {
    return FF_ACCOUNT_UNKNOWN;
  }

  if (has_left) {
    return FF_MONEY_LEFT;
  }

  for (index = 0u; index < purchase->line_count; index++) {
    FaustusLine *line = &out_lines[index];

    *line = purchase->lines[index];

    if (line->account_kind != FAK_MONEY || !nexus_uint128_compare(line->account, from)) {
      continue;
    }

    line->account = into;

    if (!destination->counted) {
      line->virtual_account = nexus_identity_uuid_nil();
    } else if (nexus_identity_uuid_is_nil(line->virtual_account)) {
      line->virtual_account = faustus_ledger_unassigned_id();
    }
  }

  *out_transaction       = *purchase;
  out_transaction->lines = out_lines;

  if (nexus_uint128_compare(out_transaction->via, into)) {
    out_transaction->via = nexus_identity_uuid_nil();
  }

  return FF_NONE;
}

/* ---------------------------------------------------------------------------- */
/* WHAT A TRANSACTION IS                                                         */
/* ---------------------------------------------------------------------------- */

/* Summary: TRUE when the money lines leave each account with what it had. */
static boolean f_ledger_accounts_keep(const FaustusTransaction *transaction) {
  uint32 index;
  uint32 other;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];
    uint64             sum  = 0u; /* wraps, so that a transaction not yet checked cannot overflow */

    for (other = 0u; other < transaction->line_count; other++) {
      const FaustusLine *each = &transaction->lines[other];

      if (nexus_uint128_compare(each->account, line->account) && each->currency == line->currency) {
        sum += (uint64)each->amount;
      }
    }

    if (sum != 0u) {
      return FALSE;
    }
  }

  return TRUE;
}

FaustusTransactionKind faustus_ledger_transaction_kind(const FaustusChart *chart, const FaustusTransaction *transaction) {
  boolean is_income_category = FALSE;
  boolean has_outside        = FALSE;
  boolean has_other          = !nexus_identity_uuid_is_nil(transaction->refunds);
  uint64  outside            = 0u; /* wraps, as above */
  uint32  index;
  uint32  category;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];

    if (line->account_kind == FAK_OPENING) {
      return FTK_OPENING;
    }

    if (line->account_kind == FAK_EXCHANGE) {
      return FTK_EXCHANGE;
    }

    has_other = has_other || line->account_kind == FAK_HOLDING || line->account_kind == FAK_WRITE_OFF;

    if (line->account_kind == FAK_DEBT) {
      has_other = has_other || line->amount > 0;
    }

    if (line->account_kind != FAK_OUTSIDE) {
      continue;
    }

    has_outside = TRUE;
    outside += (uint64)line->amount;

    for (category = 0u; category < chart->category_count; category++) {
      if (nexus_uint128_compare(chart->categories[category].id, line->category)) {
        is_income_category = is_income_category || chart->categories[category].income;
      }
    }
  }

  if (has_other) {
    return FTK_OTHER;
  }

  if (has_outside) {
    if ((int64)outside > 0) {
      return FTK_EXPENSE;
    }

    return is_income_category ? FTK_INCOME : FTK_OTHER;
  }

  for (index = 0u; index < transaction->line_count; index++) {
    if (transaction->lines[index].account_kind != FAK_MONEY) {
      return FTK_OTHER;
    }
  }

  return f_ledger_accounts_keep(transaction) ? FTK_MOVE : FTK_TRANSFER;
}

/* ---------------------------------------------------------------------------- */
/* BALANCE CHECKS                                                                */
/* ---------------------------------------------------------------------------- */

FaustusFault faustus_ledger_balance_check(const FaustusChart *chart, const FaustusBalances *balances, const FaustusCheck *check, FaustusAmount bank,
                                          FaustusDay today, FaustusAmount *out_difference) {
  const FaustusAccount *account = f_ledger_account_find(chart, check->account);
  NexusInt128           difference;
  boolean               is_exact;
  int64                 value = 0;

  if (check->day > today) {
    return FF_DAY_FUTURE;
  }

  if (account == NULL || account->kind != FAK_MONEY) {
    return FF_ACCOUNT_UNKNOWN;
  }

  if (!f_ledger_account_holds(account, check->currency)) {
    return FF_CURRENCY_NOT_HELD;
  }

  is_exact = nexus_int128_subtract(nexus_int128_from_int64(bank),
                                   nexus_int128_from_int64(faustus_balances_account(balances, check->account, check->currency)), &difference);
  NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a difference of two amounts left 128 bits");

  /* Booked, it stands on two lines, one of them with its sign turned. */
  if (!nexus_int128_to_int64(difference, &value) || value == INT64_MIN_VAL) {
    return FF_OVERFLOW;
  }

  *out_difference = value;

  return FF_NONE;
}

void faustus_ledger_difference_lines(const FaustusChart *chart, const FaustusCheck *check, FaustusAmount difference, FaustusLine out_lines[2]) {
  const FaustusAccount *account = f_ledger_account_find(chart, check->account);
  NexusUUID             none    = nexus_identity_uuid_nil();

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(account != NULL && difference != 0 && difference != INT64_MIN_VAL, "faustus: no difference to book");

  out_lines[0] =
      faustus_ledger_line_money(check->account, account->counted ? faustus_ledger_unassigned_id() : none, check->currency, difference, check->day);
  out_lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, none, none, check->currency, -difference);
}

uint32 faustus_ledger_check_mark(const FaustusTransaction *transaction, NexusUUID account, FaustusCurrency currency, FaustusDay through,
                                 FaustusLine *out_lines) {
  NexusInt128 change   = f_ledger_account_change(transaction, account, currency);
  boolean     is_entry = (transaction->flags & FAUSTUS_TRANSACTION_VOID) == 0u && nexus_int128_compare(change, nexus_int128_from_int64(0)) != 0;
  uint32      marked   = 0u;
  uint32      index;

  for (index = 0u; index < transaction->line_count; index++) {
    FaustusLine *line = &out_lines[index];

    *line = transaction->lines[index];

    if (is_entry && f_ledger_line_is_money(line, account, currency) && line->moved != FAUSTUS_DAY_NONE && line->moved <= through &&
        (line->flags & FAUSTUS_LINE_CHECKED) == 0u) {
      line->flags |= FAUSTUS_LINE_CHECKED;
      marked++;
    }
  }

  return marked;
}

boolean faustus_ledger_entry_late(const FaustusTransaction *transaction, NexusUUID account, FaustusCurrency currency, FaustusDay last_checked) {
  NexusInt128 change = f_ledger_account_change(transaction, account, currency);
  uint32      index;

  if ((transaction->flags & FAUSTUS_TRANSACTION_VOID) != 0u || nexus_int128_compare(change, nexus_int128_from_int64(0)) == 0) {
    return FALSE;
  }

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];

    if (f_ledger_line_is_money(line, account, currency) && line->moved != FAUSTUS_DAY_NONE && line->moved < last_checked) {
      return TRUE;
    }
  }

  return FALSE;
}

boolean faustus_ledger_change_late(const FaustusTransaction *before, const FaustusTransaction *after, const FaustusCheck *checks,
                                   uint32 check_count) {
  uint32 index;

  for (index = 0u; index < check_count; index++) {
    const FaustusCheck *check = &checks[index];

    boolean was_late = before != NULL && faustus_ledger_entry_late(before, check->account, check->currency, check->day);

    if (!was_late && faustus_ledger_entry_late(after, check->account, check->currency, check->day)) {
      return TRUE;
    }
  }

  return FALSE;
}
