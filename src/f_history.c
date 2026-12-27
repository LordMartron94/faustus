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
  history->chart      = chart;
  history->rules      = rules;
  history->rule_count = rule_count;
  history->currency   = currency;
  history->today      = today;
  history->income     = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryEntry), FAUSTUS_HISTORY_CAPACITY);
  history->unexpected = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryEntry), FAUSTUS_HISTORY_CAPACITY);
  history->refunds    = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryEntry), FAUSTUS_HISTORY_CAPACITY);
  history->moves      = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryMove), FAUSTUS_HISTORY_CAPACITY);
  history->payments   = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusHistoryPayment), FAUSTUS_HISTORY_CAPACITY);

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

/* A move: what each virtual account it takes from lost, and where it went. */
static FaustusFault f_history_move_add(FaustusHistory *history, const FaustusTransaction *transaction) {
  FaustusHistoryMove move;
  uint64             moved = 0u;
  uint32             index;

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

  if (move.amount <= 0 || nexus_uint128_compare(move.from, move.into)) {
    return FF_NONE;
  }

  if (!f_history_amount_count(history, move.amount)) {
    return FF_OVERFLOW;
  }

  (void)nexus_data_list_append(history->moves, &move);

  return FF_NONE;
}

/* A purchase from a named party out of one money account; FALSE when the sizes no longer fit. */
static boolean f_history_payment_add(FaustusHistory *history, const FaustusTransaction *transaction) {
  FaustusHistoryPayment payment;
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
      payment.account         = line->account;
      payment.virtual_account = line->virtual_account;
      payment.amount          = -line->amount;
    } else if (line->account_kind == FAK_OUTSIDE) {
      payment.category = line->category;
    }
  }

  if (payment.amount <= 0) {
    return TRUE;
  }

  if (!f_history_amount_count(history, payment.amount)) {
    return FALSE;
  }

  (void)nexus_data_list_append(history->payments, &payment);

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

      if (line->amount < 0 && line->currency == history->currency) {
        entry.virtual_account = line->virtual_account;
      }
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
    entry.day    = transaction->period != FAUSTUS_DAY_NONE ? transaction->period : transaction->day;
  }

  if (list == NULL || entry.amount <= 0) {
    return FF_NONE;
  }

  if (!f_history_amount_count(history, entry.amount)) {
    return FF_OVERFLOW;
  }

  (void)nexus_data_list_append(list, &entry);

  return FF_NONE;
}

/* The first day of the period 12 months before the running one, or of the first income's when that is later. */
static FaustusFault f_history_window(const FaustusHistory *history, FaustusPeriod current, FaustusDay first_income, FaustusDay *out_first) {
  NexusDateTime date;
  NexusDateTime before;
  FaustusPeriod first;
  FaustusDay    earliest;
  FaustusFault  fault;

  if (!nexus_time_date_from_days(current.first, &date) || !nexus_time_date_add_months(date, -FAUSTUS_HISTORY_MONTHS, &before)) {
    return FF_OVERFLOW;
  }

  earliest = nexus_time_date_to_days(before);
  fault    = faustus_period_containing(history->rules, history->rule_count, first_income > earliest ? first_income : earliest, &first);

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
    NexusDateTime              date;
    NexusDateTime              after;

    if (nexus_time_date_from_days(from->day, &date) && nexus_time_date_add_months(date, FAUSTUS_HISTORY_MONTHS, &after)) {
      end = nexus_time_date_to_days(after);
    }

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
  uint_large    count = nexus_data_list_length_get(history->unexpected);
  FaustusAmount spent = 0;
  uint_large    index;
  uint_large    refund;

  for (index = 0u; index < count; index++) {
    const FaustusHistoryEntry *entry  = (const FaustusHistoryEntry *)nexus_data_list_at(history->unexpected, index);
    FaustusAmount              amount = entry->amount;

    if (entry->day < since || !nexus_uint128_compare(entry->virtual_account, virtual_account)) {
      continue;
    }

    for (refund = 0u; refund < nexus_data_list_length_get(history->refunds); refund++) {
      const FaustusHistoryEntry *given = (const FaustusHistoryEntry *)nexus_data_list_at(history->refunds, refund);

      if (nexus_uint128_compare(given->id, entry->id)) {
        amount -= given->amount;
      }
    }

    spent += amount > 0 ? amount : 0;
  }

  return spent;
}
