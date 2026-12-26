/*
The figures of a period, gathered from the ledger: what there is to divide, and
per virtual account what the waterfall has moved to it, what was spent from it
and what it holds without that spending.
*/
#include <nexus.h>

#include <faustus.h>

#define FAUSTUS_FIGURE_CAPACITY 64u

struct FaustusFigures {
  FaustusPeriodFigures figures;
  NexusDataList       *accounts;
  uint64               amounts; /* the sizes of everything counted: while they fit 64 bits, every sum does */
  FaustusCurrency      currency;
};

FaustusFigures *faustus_figures_create(NexusDataArena *arena, const FaustusRules *rules, FaustusPeriod period) {
  FaustusFigures *figures = (FaustusFigures *)nexus_data_arena_allocate(arena, NEXUS_SIZEOF(*figures));

  nexus_memory_object_clear(*figures);
  figures->figures.period = period;
  figures->accounts       = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusFigure), FAUSTUS_FIGURE_CAPACITY);
  figures->currency       = rules->currency;

  return figures;
}

static FaustusFigure *f_figures_account_get(FaustusFigures *figures, NexusUUID virtual_account) {
  FaustusFigure made;
  uint_large    index;

  for (index = 0u; index < nexus_data_list_length_get(figures->accounts); index++) {
    FaustusFigure *each = (FaustusFigure *)nexus_data_list_at(figures->accounts, index);

    if (nexus_uint128_compare(each->virtual_account, virtual_account)) {
      return each;
    }
  }

  nexus_memory_object_clear(made);
  made.virtual_account = virtual_account;

  return (FaustusFigure *)nexus_data_list_append(figures->accounts, &made);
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

FaustusFault faustus_figures_add(FaustusFigures *figures, const FaustusTransaction *transaction) {
  const FaustusPeriod period      = figures->figures.period;
  NexusUUID           unassigned  = faustus_ledger_unassigned_id();
  uint32              flags       = transaction->flags;
  FaustusDay          counted     = transaction->period != FAUSTUS_DAY_NONE ? transaction->period : transaction->day;
  boolean             is_within   = counted >= period.first && counted <= period.last;
  boolean             is_held     = transaction->day <= period.last || counted <= period.last;
  boolean             is_division = (flags & FAUSTUS_TRANSACTION_DIVISION) != 0u;
  boolean             is_return   = (flags & FAUSTUS_TRANSACTION_RETURN) != 0u;
  boolean             is_income   = (flags & FAUSTUS_TRANSACTION_DIVIDE) != 0u && !is_division && !is_return;
  boolean             is_refund   = !nexus_identity_uuid_is_nil(transaction->refunds);
  boolean             is_spending = f_figures_is_spending(transaction);
  uint64              amounts     = figures->amounts;
  uint32              index;

  if ((flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
    return FF_NONE;
  }

  /* All of it is measured before any of it is counted, so that a refusal changes nothing. */
  for (index = 0u; index < transaction->line_count; index++) {
    FaustusAmount amount = transaction->lines[index].amount;
    uint64        size   = amount < 0 ? (uint64)0u - (uint64)amount : (uint64)amount;

    if (size > (uint64)INT64_MAX_VAL - amounts) {
      return FF_OVERFLOW;
    }

    amounts += size;
  }

  figures->amounts = amounts;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];
    FaustusFigure     *account;

    if (line->account_kind != FAK_MONEY || line->currency != figures->currency || nexus_identity_uuid_is_nil(line->virtual_account)) {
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

    account = f_figures_account_get(figures, line->virtual_account);

    if (is_within && is_division) {
      account->divided += line->amount;
    }

    /* What was spent this period is left out of what the account holds; a refund takes spending back. */
    if (is_within && is_spending && (line->amount < 0 || is_refund)) {
      account->spent -= line->amount;
    } else if (is_held) {
      account->before_spending += line->amount;
    }
  }

  return FF_NONE;
}

const FaustusPeriodFigures *faustus_figures_get(const FaustusFigures *figures) {
  FaustusFigures *own = (FaustusFigures *)figures;
  uint_large      count;

  count                      = nexus_data_list_length_get(own->accounts);
  own->figures.accounts      = count == 0u ? NULL : (const FaustusFigure *)nexus_data_list_at(own->accounts, 0u);
  own->figures.account_count = (uint32)count;

  return &own->figures;
}
