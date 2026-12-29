/*
The past the Buffer is judged by: income, and what was paid for that was marked
unexpected.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

#define FAUSTUS_HISTORY_CAPACITY 64u
#define FAUSTUS_HISTORY_MONTHS   12

FaustusHistory *faustus_history_create(NexusDataArena *arena, const FaustusChart *chart, const FaustusPeriodRule *rules, uint32 rule_count,
                                       FaustusCurrency currency, FaustusDay today) {
  FaustusHistory *history = (FaustusHistory *)nexus_data_arena_allocate(arena, NEXUS_SIZEOF(*history));

  nexus_memory_object_clear(*history);
  history->chart           = chart;
  history->rules           = rules;
  history->rule_count      = rule_count;
  history->currency        = currency;
  history->today           = today;
  history->income          = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryEntry), FAUSTUS_HISTORY_CAPACITY);
  history->unexpected      = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryEntry), FAUSTUS_HISTORY_CAPACITY);
  history->unexpected_from = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryEntry), FAUSTUS_HISTORY_CAPACITY);

  history->refunds  = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryEntry), FAUSTUS_HISTORY_CAPACITY);
  history->moves    = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryMove), FAUSTUS_HISTORY_CAPACITY);
  history->payments = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryPayment), FAUSTUS_HISTORY_CAPACITY);

  return history;
}

/* Counts an amount above zero among the history's; FALSE when the sizes no longer fit. */
static boolean f_history_amount_count(FaustusHistory *history, FaustusAmount amount) {
  if ((uint64)amount > (uint64)INT64_MAX_VAL - history->amounts) {
    return FALSE;
  }

  history->amounts += (uint64)amount;

  return TRUE;
}

/*
A move: what each virtual account it takes from lost, and where it went. Money set aside for an order, or given back
from it, is not one.
*/
static FaustusFault f_history_move_add(FaustusHistory *history, const FaustusTransaction *transaction) {
  FaustusHistoryMove move;
  uint64             moved = 0u;
  uint32             index;
  boolean            is_order;

  nexus_memory_object_clear(move);
  move.day = transaction->day;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];

    if (line->account_kind != FAK_MONEY || line->currency != history->currency) {
      continue;
    }

    if (line->amount > 0) {
      move.into = line->virtual_account;
      moved += (uint64)line->amount;
    } else {
      move.from = line->virtual_account;
    }
  }

  move.amount = (FaustusAmount)moved;

  is_order = nexus_uint128_compare(move.from, faustus_ledger_due_later_id()) || nexus_uint128_compare(move.into, faustus_ledger_due_later_id());

  if (is_order || move.amount <= 0 || nexus_uint128_compare(move.from, move.into)) {
    return FF_NONE;
  }

  if (!f_history_amount_count(history, move.amount)) {
    return FF_OVERFLOW;
  }

  (void)nexus_data_list_append(history->moves, &move);

  return FF_NONE;
}

/*
A purchase from a named party out of one money account, what it took from that account in all and the virtual account
of its largest line; FALSE when the sizes no longer fit.
*/
static boolean f_history_payment_add(FaustusHistory *history, const FaustusTransaction *transaction) {
  FaustusHistoryPayment payment;
  uint64                paid    = 0u; /* wraps, as the ledger's sums */
  FaustusAmount         largest = 0;
  uint32                index;

  if (nexus_identity_uuid_is_nil(transaction->party) || !nexus_identity_uuid_is_nil(transaction->refunds) ||
      faustus_ledger_transaction_kind(history->chart, transaction) != FTK_EXPENSE) {
    return TRUE;
  }

  nexus_memory_object_clear(payment);
  payment.party = transaction->party;
  payment.day   = transaction->day;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];

    if (line->currency != history->currency) {
      continue;
    }

    if (line->account_kind == FAK_MONEY && line->amount < 0 && line->amount > INT64_MIN_VAL) {
      if (paid != 0u && !nexus_uint128_compare(line->account, payment.account)) {
        return TRUE;
      }

      payment.account = line->account;
      paid += (uint64)-line->amount;

      if (-line->amount > largest) {
        largest                 = -line->amount;
        payment.virtual_account = line->virtual_account;
      }
    } else if (line->account_kind == FAK_OUTSIDE) {
      payment.category = line->category;
    }
  }

  payment.amount = (FaustusAmount)paid;

  if (payment.amount <= 0) {
    return TRUE;
  }

  if (!f_history_amount_count(history, payment.amount)) {
    return FALSE;
  }

  (void)nexus_data_list_append(history->payments, &payment);

  return TRUE;
}

/* What each money line of an unexpected purchase paid, for its share of it; FALSE when the sizes no longer fit. */
static boolean f_history_unexpected_from_add(FaustusHistory *history, const FaustusTransaction *transaction) {
  uint32 index;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine  *line = &transaction->lines[index];
    FaustusHistoryEntry from;

    if (line->account_kind != FAK_MONEY || line->currency != history->currency || line->amount >= 0 || line->amount == INT64_MIN_VAL) {
      continue;
    }

    nexus_memory_object_clear(from);
    from.id              = transaction->id;
    from.virtual_account = line->virtual_account;
    from.amount          = -line->amount;
    from.day             = transaction->day;

    if (!f_history_amount_count(history, from.amount)) {
      return FALSE;
    }

    (void)nexus_data_list_append(history->unexpected_from, &from);
  }

  return TRUE;
}

FaustusFault faustus_history_add(FaustusHistory *history, const FaustusTransaction *transaction) {
  FaustusHistoryEntry entry;
  NexusDataList      *list    = NULL;
  boolean             arrived = TRUE;
  uint64              spent   = 0u; /* of the outside lines; wraps, as the ledger's sums */
  uint32              index;

  if ((transaction->flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
    return FF_NONE;
  }

  if ((transaction->flags & (uint32)(FAUSTUS_TRANSACTION_DIVISION | FAUSTUS_TRANSACTION_RETURN)) == 0u &&
      faustus_ledger_transaction_kind(history->chart, transaction) == FTK_MOVE) {
    return f_history_move_add(history, transaction);
  }

  if (!f_history_payment_add(history, transaction)) {
    return FF_OVERFLOW;
  }

  nexus_memory_object_clear(entry);

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];

    if (line->account_kind == FAK_OUTSIDE && line->currency == history->currency) {
      spent += (uint64)line->amount;
    } else if (line->account_kind == FAK_MONEY) {
      arrived = arrived && line->moved != FAUSTUS_DAY_NONE;
    }
  }

  entry.id     = transaction->id;
  entry.amount = (FaustusAmount)spent;
  entry.day    = transaction->day;

  if (!nexus_identity_uuid_is_nil(transaction->refunds)) {
    list         = history->refunds;
    entry.id     = transaction->refunds;
    entry.amount = (FaustusAmount)((uint64)0u - spent);
  } else if ((transaction->flags & FAUSTUS_TRANSACTION_UNEXPECTED) != 0u) {
    list = history->unexpected;
  } else if (arrived && faustus_ledger_transaction_kind(history->chart, transaction) == FTK_INCOME) {
    list         = history->income;
    entry.amount = (FaustusAmount)((uint64)0u - spent);
    entry.day    = faustus_transaction_counted_day(transaction);
  }

  if (list == NULL || entry.amount <= 0) {
    return FF_NONE;
  }

  if (!f_history_amount_count(history, entry.amount) || (list == history->unexpected && !f_history_unexpected_from_add(history, transaction))) {
    return FF_OVERFLOW;
  }

  (void)nexus_data_list_append(list, &entry);

  return FF_NONE;
}

/* The first day of the period 12 months before the running one, or of the first income's when that is later. */
static FaustusFault f_history_window(const FaustusHistory *history, FaustusPeriod current, FaustusDay first_income, FaustusDay *out_first) {
  FaustusPeriod first;
  FaustusDay    earliest = 0;
  FaustusFault  fault;

  if (!f_period_months_on(current.first, -FAUSTUS_HISTORY_MONTHS, &earliest)) {
    return FF_OVERFLOW;
  }

  fault = faustus_period_containing(history->rules, history->rule_count, first_income > earliest ? first_income : earliest, &first);

  if (fault == FF_NONE) {
    *out_first = first.first;
  }

  return fault;
}

FaustusFault faustus_history_income_monthly(const FaustusHistory *history, FaustusAmount *out_amount) {
  uint_large    count        = nexus_data_list_length_get(history->income);
  FaustusDay    first_income = 0;
  FaustusDay    first        = 0;
  FaustusAmount complete     = 0; /* of the periods of the window before the running one */
  FaustusAmount running      = 0;

  int64         periods = 0;
  FaustusAmount average = 0;
  FaustusPeriod current;
  FaustusPeriod period;
  FaustusFault  fault;
  uint_large    index;

  if (count == 0u) {
    *out_amount = 0;

    return FF_NONE;
  }

  fault = faustus_period_containing(history->rules, history->rule_count, history->today, &current);

  if (fault != FF_NONE) {
    return fault;
  }

  for (index = 0u; index < count; index++) {
    const FaustusHistoryEntry *entry = (const FaustusHistoryEntry *)nexus_data_list_at(history->income, index);

    first_income = index == 0u || entry->day < first_income ? entry->day : first_income;
  }

  fault = f_history_window(history, current, first_income, &first);

  for (period.first = first; fault == FF_NONE && period.first < current.first; period.first = period.last + 1) {
    fault = faustus_period_containing(history->rules, history->rule_count, period.first, &period);
    periods++;
  }

  if (fault != FF_NONE) {
    return fault;
  }

  for (index = 0u; index < count; index++) {
    const FaustusHistoryEntry *entry = (const FaustusHistoryEntry *)nexus_data_list_at(history->income, index);

    if (entry->day >= current.first && entry->day <= current.last) {
      running += entry->amount;
    } else if (entry->day >= first && entry->day < current.first) {
      complete += entry->amount;
    }
  }

  if (periods == 0) {
    average = running;
  } else if (complete > 0) {
    fault = f_money_quotient_round(nexus_int128_from_int64(complete), nexus_int128_from_int64(periods), &average);
  }

  if (fault != FF_NONE) {
    return fault;
  }

  return faustus_period_view_amount(average, &history->rules[history->rule_count - 1u].rhythm, FV_MONTH, out_amount);
}

FaustusAmount faustus_history_worst_unexpected(const FaustusHistory *history) {
  uint_large    count = nexus_data_list_length_get(history->unexpected);
  FaustusAmount worst = 0;
  uint_large    start;
  uint_large    index;
  uint_large    refund;

  /* The worst twelve months start on a payment. */
  for (start = 0u; start < count; start++) {
    const FaustusHistoryEntry *from = (const FaustusHistoryEntry *)nexus_data_list_at(history->unexpected, start);
    FaustusDay                 end  = INT64_MAX_VAL;
    FaustusAmount              sum  = 0;

    /* Past the calendar's last day the window stays open. */
    (void)f_period_months_on(from->day, FAUSTUS_HISTORY_MONTHS, &end);

    for (index = 0u; index < count; index++) {
      const FaustusHistoryEntry *entry  = (const FaustusHistoryEntry *)nexus_data_list_at(history->unexpected, index);
      FaustusAmount              amount = entry->amount;

      if (entry->day < from->day || entry->day >= end) {
        continue;
      }

      for (refund = 0u; refund < nexus_data_list_length_get(history->refunds); refund++) {
        const FaustusHistoryEntry *given = (const FaustusHistoryEntry *)nexus_data_list_at(history->refunds, refund);

        if (nexus_uint128_compare(given->id, entry->id)) {
          amount -= given->amount;
        }
      }

      sum += amount > 0 ? amount : 0;
    }

    worst = sum > worst ? sum : worst;
  }

  return worst;
}

FaustusFault faustus_history_mark_check(const FaustusChart *chart, const FaustusTransaction *transaction) {
  if ((transaction->flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
    return FF_VOID_FINAL;
  }

  return faustus_ledger_transaction_kind(chart, transaction) == FTK_EXPENSE ? FF_NONE : FF_NOT_PURCHASE;
}

FaustusAmount faustus_history_unmarked(const FaustusTransaction *transaction, NexusUUID virtual_account, FaustusCurrency currency) {
  uint64        sum = 0u;
  FaustusAmount net;
  uint32        index;

  if ((transaction->flags & (uint32)(FAUSTUS_TRANSACTION_VOID | FAUSTUS_TRANSACTION_UNEXPECTED)) != 0u) {
    return 0;
  }

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];

    if (line->account_kind == FAK_EXCHANGE) {
      return 0;
    }

    if (line->account_kind == FAK_MONEY && line->currency == currency && nexus_uint128_compare(line->virtual_account, virtual_account)) {
      sum += (uint64)line->amount;
    }
  }

  net = (FaustusAmount)sum;

  return net < 0 && net > INT64_MIN_VAL ? -net : 0;
}

FaustusAmount faustus_history_unexpected_spent(const FaustusHistory *history, NexusUUID virtual_account, FaustusDay since) {
  uint_large    count      = nexus_data_list_length_get(history->unexpected);
  uint_large    from_count = nexus_data_list_length_get(history->unexpected_from);
  FaustusAmount spent      = 0;
  NexusInt128   scaled;
  boolean       is_exact;
  uint_large    index;
  uint_large    other;

  for (index = 0u; index < count; index++) {
    const FaustusHistoryEntry *entry = (const FaustusHistoryEntry *)nexus_data_list_at(history->unexpected, index);
    FaustusAmount              left  = entry->amount;
    FaustusAmount              own   = 0; /* of the money paid, from the account */
    FaustusAmount              paid  = 0;
    FaustusAmount              share = 0;

    if (entry->day < since) {
      continue;
    }

    for (other = 0u; other < from_count; other++) {
      const FaustusHistoryEntry *from = (const FaustusHistoryEntry *)nexus_data_list_at(history->unexpected_from, other);

      if (nexus_uint128_compare(from->id, entry->id)) {
        paid += from->amount;
        own += nexus_uint128_compare(from->virtual_account, virtual_account) ? from->amount : 0;
      }
    }

    for (other = 0u; other < nexus_data_list_length_get(history->refunds); other++) {
      const FaustusHistoryEntry *given = (const FaustusHistoryEntry *)nexus_data_list_at(history->refunds, other);

      if (nexus_uint128_compare(given->id, entry->id)) {
        left -= given->amount;
      }
    }

    if (own <= 0 || left <= 0) {
      continue;
    }

    /* The account's share of what was not refunded; no larger than that, so it fits. */
    is_exact = nexus_int128_multiply(nexus_int128_from_int64(left), nexus_int128_from_int64(own), &scaled);
    NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a product of 64 bits left 128");

    if (f_money_quotient_round(scaled, nexus_int128_from_int64(paid), &share) == FF_NONE) {
      spent += share;
    }
  }

  return spent;
}
