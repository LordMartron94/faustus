/*
Closing a budget period: which periods may be closed, where money counts once one
is, and what has changed of it since.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

#define FAUSTUS_ADJUSTMENT_CAPACITY 64u

boolean faustus_closing_is_closed(const FaustusPeriod *closed, uint32 closed_count, FaustusDay day) {
  uint32 index;

  for (index = 0u; index < closed_count; index++) {
    if (day >= closed[index].first && day <= closed[index].last) {
      return TRUE;
    }
  }

  return FALSE;
}

FaustusFault faustus_closing_check(const FaustusPeriod *closed, uint32 closed_count, FaustusPeriod period, FaustusDay today) {
  uint32 index;

  for (index = 0u; index < closed_count; index++) {
    if (period.first <= closed[index].last && period.last >= closed[index].first) {
      return FF_PERIOD_CLOSED;
    }
  }

  return period.last < today ? FF_NONE : FF_PERIOD_RUNNING;
}

/* TRUE when the transaction brings money the waterfall counts as income, or did before it was voided. */
static boolean f_closing_is_income(const FaustusTransaction *transaction) {
  NexusUUID unassigned = faustus_ledger_unassigned_id();
  uint32    index;

  if ((transaction->flags & FAUSTUS_TRANSACTION_DIVIDE) == 0u) {
    return FALSE;
  }

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];

    if (line->account_kind == FAK_MONEY && line->moved != FAUSTUS_DAY_NONE && nexus_uint128_compare(line->virtual_account, unassigned)) {
      return TRUE;
    }
  }

  return FALSE;
}

FaustusFault faustus_closing_route(const FaustusPeriodRule *rules, uint32 rule_count, const FaustusPeriod *closed, uint32 closed_count,
                                   const FaustusTransaction *before, FaustusTransaction *entry, FaustusDay today) {
  FaustusDay    counted = entry->period != FAUSTUS_DAY_NONE ? entry->period : entry->day;
  FaustusDay    kept    = FAUSTUS_DAY_NONE;
  FaustusDay    into;
  FaustusPeriod period;
  FaustusFault  fault;

  if ((entry->flags & FAUSTUS_TRANSACTION_VOID) != 0u || !f_closing_is_income(entry)) {
    return FF_NONE;
  }

  if (before != NULL && f_closing_is_income(before)) {
    kept = before->period != FAUSTUS_DAY_NONE ? before->period : before->day;
  }

  if (kept != FAUSTUS_DAY_NONE && faustus_closing_is_closed(closed, closed_count, kept)) {
    into = kept;
  } else if (faustus_closing_is_closed(closed, closed_count, counted)) {
    into = kept != FAUSTUS_DAY_NONE ? kept : today;
  } else {
    return FF_NONE;
  }

  fault = faustus_period_containing(rules, rule_count, into, &period);

  if (fault == FF_NONE) {
    entry->period = period.first;
  }

  return fault;
}

static int32 f_closing_adjustment_compare(const void *left, const void *right, void *user_data) {
  const FaustusAdjustment *first  = (const FaustusAdjustment *)left;
  const FaustusAdjustment *second = (const FaustusAdjustment *)right;

  (void)user_data;

  if (nexus_uint128_compare(first->virtual_account, second->virtual_account)) {
    return 0;
  }

  return f_id_precedes(first->virtual_account, second->virtual_account) ? -1 : 1;
}

/* Adds to the account's adjustment, which starts at nothing; FALSE when it does not fit 64 bits. */
static boolean f_closing_add(NexusDataList *adjustments, NexusUUID virtual_account, FaustusAmount amount) {
  FaustusAdjustment made;
  NexusInt128       sum;
  uint_large        index;

  for (index = 0u; index < nexus_data_list_length_get(adjustments); index++) {
    FaustusAdjustment *each = (FaustusAdjustment *)nexus_data_list_at(adjustments, index);

    if (nexus_uint128_compare(each->virtual_account, virtual_account)) {
      return nexus_int128_add(nexus_int128_from_int64(each->amount), nexus_int128_from_int64(amount), &sum) &&
             nexus_int128_to_int64(sum, &each->amount);
    }
  }

  made.virtual_account = virtual_account;
  made.amount          = amount;
  (void)nexus_data_list_append(adjustments, &made);

  return TRUE;
}

FaustusFault faustus_closing_adjustments(const FaustusPeriodFigures *kept, const FaustusPeriodFigures *now, FaustusAdjustment *out_adjustments,
                                         uint32 capacity, uint32 *out_count) {
  NexusDataArena arena;
  NexusDataList *adjustments;
  boolean        is_exact = TRUE;
  uint32         count    = 0u;
  uint_large     index;

  nexus_data_arena_initialize(&arena);
  adjustments = nexus_data_list_create_in_arena(&arena, NEXUS_SIZEOF(FaustusAdjustment), FAUSTUS_ADJUSTMENT_CAPACITY);

  /* Spending is above zero in the figures: what was kept, less what is spent now, is what the account got. */
  for (index = 0u; is_exact && index < kept->account_count; index++) {
    is_exact = f_closing_add(adjustments, kept->accounts[index].virtual_account, kept->accounts[index].spent);
  }

  for (index = 0u; is_exact && index < now->account_count; index++) {
    is_exact =
        now->accounts[index].spent != INT64_MIN_VAL && f_closing_add(adjustments, now->accounts[index].virtual_account, -now->accounts[index].spent);
  }

  is_exact = is_exact && kept->income != INT64_MIN_VAL && f_closing_add(adjustments, faustus_ledger_unassigned_id(), now->income) &&
             f_closing_add(adjustments, faustus_ledger_unassigned_id(), -kept->income);

  if (is_exact && nexus_data_list_length_get(adjustments) > 1u) {
    NexusDataArray order =
        nexus_data_array_view_create(nexus_data_list_at(adjustments, 0u), NEXUS_SIZEOF(FaustusAdjustment), nexus_data_list_length_get(adjustments));

    nexus_data_array_sort(&order, f_closing_adjustment_compare, NULL);
  }

  for (index = 0u; is_exact && index < nexus_data_list_length_get(adjustments); index++) {
    const FaustusAdjustment *each = (const FaustusAdjustment *)nexus_data_list_at_const(adjustments, index);

    if (each->amount != 0) {
      if (count < capacity) {
        out_adjustments[count] = *each;
      }

      count++;
    }
  }

  nexus_data_arena_release(&arena);

  if (!is_exact) {
    return FF_OVERFLOW;
  }

  *out_count = count;

  return count > capacity ? FF_CAPACITY : FF_NONE;
}
