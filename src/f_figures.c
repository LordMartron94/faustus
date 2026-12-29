/*
The figures of a period, gathered from the ledger: what there is to divide, and
per virtual account what the waterfall has moved to it, what was spent from it
and what it holds without that spending.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

#define FAUSTUS_FIGURE_CAPACITY 64u

/* What is kept of an account beside its figure, at the same place in its list. */
typedef struct FaustusFigureState {
  FaustusAmount opening; /* what it held when its figure's `since` began */
  boolean       is_fed;  /* the waterfall has moved money to it before then */
} FaustusFigureState;

struct FaustusFigures {
  FaustusPeriodFigures figures;
  const FaustusRules  *rules;
  NexusDataList       *accounts;
  NexusDataList       *states;
  NexusDataList       *bills;
  FaustusDay           today;
  uint64               amounts; /* the sizes of everything counted: while they fit 64 bits, every sum does */
};

FaustusFigures *faustus_figures_create(NexusDataArena *arena, const FaustusRules *rules, FaustusPeriod period, FaustusDay today) {
  FaustusFigures *figures = (FaustusFigures *)nexus_data_arena_allocate(arena, NEXUS_SIZEOF(*figures));

  nexus_memory_object_clear(*figures);
  figures->figures.period = period;
  figures->rules          = rules;
  figures->today          = today;
  figures->accounts       = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusFigure), FAUSTUS_FIGURE_CAPACITY);
  figures->states         = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusFigureState), FAUSTUS_FIGURE_CAPACITY);
  figures->bills          = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusBill), FAUSTUS_FIGURE_CAPACITY);

  return figures;
}

/* TRUE when the bucket feeds the account with an own period, and that is the longer or the shorter one as asked. */
static boolean f_figures_is_own(const FaustusRules *rules, const FaustusBucket *bucket, NexusUUID virtual_account, boolean is_longer) {
  return rules->period_count > 0u && bucket->own_period.every > 0u && bucket->own_period.unit < FRU_COUNT &&
         nexus_uint128_compare(bucket->virtual_account, virtual_account) &&
         f_period_is_longer(&bucket->own_period, &rules->periods[rules->period_count - 1u].rhythm) == is_longer;
}

/* The first day of the rhythm's own period that holds the day; FALSE when none has begun by then. */
static boolean f_figures_start(const FaustusRhythm *rhythm, FaustusDay day, FaustusDay *out_start) {
  int64 number = 0;

  return f_period_number(rhythm, day, &number) && number >= 0 && f_period_occurrence(rhythm, number, out_start);
}

/* The period's first day, or that of the latest own period that began within it. */
static FaustusDay f_figures_since(const FaustusFigures *figures, NexusUUID virtual_account) {
  const FaustusPeriod period = figures->figures.period;
  const FaustusRules *rules  = figures->rules;
  FaustusDay          until  = figures->today < period.last ? figures->today : period.last;
  FaustusDay          since  = period.first;
  uint32              index;

  for (index = 0u; index < rules->bucket_count; index++) {
    const FaustusBucket *bucket = &rules->buckets[index];
    FaustusDay           start  = 0;

    if ((f_figures_is_own(rules, bucket, virtual_account, FALSE) || f_figures_is_own(rules, bucket, virtual_account, TRUE)) &&
        f_figures_start(&bucket->own_period, until, &start) && start > since) {
      since = start;
    }
  }

  return since;
}

/* Where the account's figure stands in the list, which it is added to. */
static uint_large f_figures_account_get(FaustusFigures *figures, NexusUUID virtual_account) {
  FaustusFigureState state;
  FaustusFigure      made;
  uint_large         index = f_list_find(figures->accounts, NEXUS_OFFSETOF(FaustusFigure, virtual_account), virtual_account);

  if (index < nexus_data_list_length_get(figures->accounts)) {
    return index;
  }

  nexus_memory_object_clear(made);
  nexus_memory_object_clear(state);
  made.virtual_account = virtual_account;
  made.since           = f_figures_since(figures, virtual_account);
  (void)nexus_data_list_append(figures->accounts, &made);
  (void)nexus_data_list_append(figures->states, &state);

  return index;
}

/* TRUE when a line's other side is what money is spent on or put into. */
static boolean f_figures_is_spending(const FaustusTransaction *transaction) {
  uint32 index;

  for (index = 0u; index < transaction->line_count; index++) {
    FaustusAccountKind kind = transaction->lines[index].account_kind;

    if (kind == FAK_OUTSIDE || kind == FAK_HOLDING || kind == FAK_DEBT || kind == FAK_WRITE_OFF) {
      return TRUE;
    }
  }

  return FALSE;
}

/* TRUE when the money only changes what it is for: each account's lines add up to nothing. */
static boolean f_figures_is_move(const FaustusTransaction *transaction) {
  uint32 index;
  uint32 other;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];
    FaustusAmount      sum  = 0;

    if (line->account_kind != FAK_MONEY) {
      return FALSE;
    }

    for (other = 0u; other < transaction->line_count; other++) {
      const FaustusLine *each = &transaction->lines[other];

      if (each->currency == line->currency && nexus_uint128_compare(each->account, line->account)) {
        sum += each->amount;
      }
    }

    if (sum != 0) {
      return FALSE;
    }
  }

  return TRUE;
}

FaustusFault faustus_figures_add(FaustusFigures *figures, const FaustusTransaction *transaction) {
  const FaustusPeriod period     = figures->figures.period;
  NexusUUID           unassigned = faustus_ledger_unassigned_id();
  uint32              flags      = transaction->flags;
  FaustusDay          counted    = faustus_transaction_counted_day(transaction);

  boolean is_within   = counted >= period.first && counted <= period.last;
  boolean is_held     = transaction->day <= period.last || counted <= period.last;
  boolean is_division = (flags & FAUSTUS_TRANSACTION_DIVISION) != 0u;
  boolean is_return   = (flags & FAUSTUS_TRANSACTION_RETURN) != 0u;
  boolean is_income   = faustus_transaction_is_divided_income(transaction);
  boolean is_refund   = !nexus_identity_uuid_is_nil(transaction->refunds);
  boolean is_spending = f_figures_is_spending(transaction);
  boolean is_move     = !is_division && !is_return;
  boolean is_order    = FALSE; /* it has a line on Due later */
  uint64  amounts     = figures->amounts;
  uint32  index;

  if ((flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
    return FF_NONE;
  }

  /* All of it is measured before any of it is counted, so that a refusal changes nothing. */
  for (index = 0u; index < transaction->line_count; index++) {
    FaustusAmount amount = transaction->lines[index].amount;
    uint64        size   = nexus_int64_magnitude(amount);

    if (size > (uint64)INT64_MAX_VAL - amounts) {
      return FF_OVERFLOW;
    }

    amounts += size;
    is_order = is_order || nexus_uint128_compare(transaction->lines[index].virtual_account, faustus_ledger_due_later_id());
  }

  figures->amounts = amounts;
  is_move          = is_move && !is_order && f_figures_is_move(transaction);

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine  *line = &transaction->lines[index];
    FaustusFigureState *state;
    FaustusFigure      *account;
    uint_large          at;

    if (line->account_kind != FAK_MONEY || line->currency != figures->rules->currency || nexus_identity_uuid_is_nil(line->virtual_account)) {
      continue;
    }

    if (nexus_uint128_compare(line->virtual_account, unassigned)) {
      /* Only money that has arrived is income. */
      if (is_within && is_income && line->moved != FAUSTUS_DAY_NONE) {
        figures->figures.income += line->amount;
      } else if (is_within && is_return) {
        figures->figures.returned += line->amount;
      }

      continue;
    }

    /* Due later is no budget. */
    if (nexus_uint128_compare(line->virtual_account, faustus_ledger_due_later_id())) {
      continue;
    }

    at      = f_figures_account_get(figures, line->virtual_account);
    account = (FaustusFigure *)nexus_data_list_at(figures->accounts, at);
    state   = (FaustusFigureState *)nexus_data_list_at(figures->states, at);

    if (counted < account->since) {
      state->opening += line->amount;
      state->is_fed = state->is_fed || is_division;
    } else if (is_return && counted <= period.last) {
      account->carried += line->amount;
    }

    if (is_within && is_move) {
      account->moved += line->amount;
    }

    if (is_within && is_division) {
      account->divided += line->amount;
    }

    /*
    What was spent this period is left out of what the account holds; a refund takes spending back. What
    an order sets aside, pays or gets back is spending both ways, so that it nets to what it cost.
    */
    if (is_within && (is_order || (is_spending && (line->amount < 0 || is_refund)))) {
      account->spent -= line->amount;
    } else if (is_held) {
      account->before_spending += line->amount;
    }
  }

  return FF_NONE;
}

void faustus_figures_bill_add(FaustusFigures *figures, const FaustusBill *bill) {
  (void)nexus_data_list_append(figures->bills, bill);
}

/* What the account's shorter own periods still to start within the period reserve. */
static FaustusAmount f_figures_reserved(const FaustusFigures *figures, const FaustusFigure *account) {
  const FaustusRules *rules    = figures->rules;
  FaustusAmount       reserved = 0;
  FaustusPeriod       rest;
  uint32              index;

  rest.first = account->since;
  rest.last  = figures->figures.period.last;

  for (index = 0u; index < rules->bucket_count; index++) {
    const FaustusBucket *bucket = &rules->buckets[index];
    FaustusAmount        starts;

    if (!f_figures_is_own(rules, bucket, account->virtual_account, FALSE)) {
      continue;
    }

    starts = (FaustusAmount)faustus_period_starts(&bucket->own_period, rest);

    if (starts > 0 && bucket->amount > (INT64_MAX_VAL - reserved) / starts) {
      return INT64_MAX_VAL;
    }

    reserved += bucket->amount * starts;
  }

  return reserved;
}

/* What the account's leftover rule is to take out of what it held when `since` began. */
static void f_figures_unspent_set(const FaustusFigures *figures, FaustusFigure *account, const FaustusFigureState *state) {
  const FaustusPeriod period      = figures->figures.period;
  const FaustusRules *rules       = figures->rules;
  boolean             is_current  = figures->today >= period.first && figures->today <= period.last;
  boolean             is_chosen   = FALSE;
  boolean             is_midcycle = FALSE;
  FaustusAmount       reserved;
  uint32              index;

  account->unspent = 0;

  for (index = 0u; index < rules->leftover_count; index++) {
    is_chosen = is_chosen || (rules->leftovers[index].rule != FL_DEFAULT &&
                              nexus_uint128_compare(rules->leftovers[index].virtual_account, account->virtual_account));
  }

  /* An own period longer than the budget's ends only where its next one starts: held until that day is reached. */
  for (index = 0u; is_current && index < rules->bucket_count; index++) {
    const FaustusBucket *bucket = &rules->buckets[index];
    FaustusDay           start  = 0;

    is_midcycle = is_midcycle || (f_figures_is_own(rules, bucket, account->virtual_account, TRUE) &&
                                  (!f_figures_start(&bucket->own_period, figures->today, &start) || start < period.first));
  }

  if (!is_current || is_midcycle) {
    account->carried = 0;

    return;
  }

  if (faustus_waterfall_leftover(rules, account->virtual_account, NULL) == FL_KEEP || (!is_chosen && !state->is_fed)) {
    return;
  }

  reserved         = f_figures_reserved(figures, account);
  account->unspent = state->opening > reserved ? state->opening - reserved : 0;
}

const FaustusPeriodFigures *faustus_figures_get(const FaustusFigures *figures) {
  FaustusFigures *own   = (FaustusFigures *)figures;
  uint_large      count = nexus_data_list_length_get(own->accounts);
  uint_large      bills = nexus_data_list_length_get(own->bills);
  uint_large      index;

  for (index = 0u; index < count; index++) {
    f_figures_unspent_set(own, (FaustusFigure *)nexus_data_list_at(own->accounts, index),
                          (const FaustusFigureState *)nexus_data_list_at(own->states, index));
  }

  own->figures.accounts      = count == 0u ? NULL : (const FaustusFigure *)nexus_data_list_at(own->accounts, 0u);
  own->figures.account_count = (uint32)count;
  own->figures.bills         = bills == 0u ? NULL : (const FaustusBill *)nexus_data_list_at(own->bills, 0u);
  own->figures.bill_count    = (uint32)bills;

  return &own->figures;
}
