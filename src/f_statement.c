/* Statements: what a money account held and what changed it over a stretch of days. */
#include <nexus.h>

#include "../faustus.h"

/* Summary: what a statement is drawn up from and into. */
typedef struct FaustusStatementDraft {
  NexusDataList *entries;
  NexusDataList *pending;
  NexusDataList *totals;

  NexusUUID       account;
  FaustusCurrency currency;
  FaustusPeriod   stretch;
} FaustusStatementDraft;

static boolean f_statement_is_own(const FaustusStatementDraft *draft, const FaustusLine *line) {
  return line->account_kind == FAK_MONEY && line->currency == draft->currency && nexus_uint128_compare(line->account, draft->account);
}

static boolean f_statement_total_add(FaustusStatementDraft *draft, FaustusAccountKind kind, NexusUUID category, FaustusAmount amount) {
  FaustusStatementTotal made;
  uint_large            index;

  for (index = 0u; index < nexus_data_list_length_get(draft->totals); index++) {
    FaustusStatementTotal *total = (FaustusStatementTotal *)nexus_data_list_at(draft->totals, index);

    if (total->kind == kind && nexus_uint128_compare(total->category, category)) {
      return nexus_int64_add(total->amount, amount, &total->amount);
    }
  }

  made.category = category;
  made.amount   = amount;
  made.kind     = kind;
  (void)nexus_data_list_append(draft->totals, &made);

  return TRUE;
}

/*
Summary: gives what of the account's amount in a transaction went to other money
  accounts, or came from them: what they took the other way, at most what the
  lines that explain the amount leave over. A transfer with a fee stays one.
*/
static uint64 f_statement_transfer_get(const FaustusStatementDraft *draft, const FaustusTransaction *transaction, const FaustusPart *parts,
                                       uint32 part_count) {
  uint64 own   = 0u; /* the sums wrap as the ledger's zero sum does */
  uint64 other = 0u;
  uint64 left;
  uint32 index;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];

    if (f_statement_is_own(draft, line)) {
      own += (uint64)line->amount;
    } else if (line->account_kind == FAK_MONEY && line->currency == draft->currency) {
      other += (uint64)line->amount;
    }
  }

  /* Money that went the same way as the account's came from a third side, not from it. */
  if (own == 0u || other == 0u || ((int64)own < 0) == ((int64)other < 0)) {
    return 0u;
  }

  left = nexus_int64_magnitude((int64)own);

  for (index = 0u; index < part_count; index++) {
    left = left > parts[index].weight ? left - parts[index].weight : 0u;
  }

  return left < nexus_int64_magnitude((int64)other) ? left : nexus_int64_magnitude((int64)other);
}

/*
Summary: counts an entry's amount under what the other side of its transaction
  was for. Where the entry is all the money of the transaction, each other line
  says its own amount; else the amount is split over those that explain it.
*/
static FaustusFault f_statement_purpose_add(NexusDataArena *arena, FaustusStatementDraft *draft, const FaustusTransaction *transaction,
                                            FaustusAmount amount) {
  uint_large          room   = (uint_large)transaction->line_count + 1u;
  FaustusPart        *parts  = (FaustusPart *)nexus_data_arena_allocate(arena, room * NEXUS_SIZEOF(*parts));
  FaustusAmount      *shares = (FaustusAmount *)nexus_data_arena_allocate(arena, room * NEXUS_SIZEOF(*shares));
  const FaustusLine **others = (const FaustusLine **)nexus_data_arena_allocate(arena, room * NEXUS_SIZEOF(*others));

  uint64 sum   = 0u; /* wraps as the ledger's zero sum does */
  uint32 count = 0u;

  boolean      is_fine = TRUE;
  boolean      is_exact;
  uint32       index;
  uint32       kept = 0u;
  FaustusFault fault;

  uint64 moved; /* of the account's amount, what went to or came from other money accounts */
  uint32 split;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];

    if (line->account_kind != FAK_MONEY && line->currency == draft->currency) {
      others[count] = line;
      sum += (uint64)line->amount;
      count++;
    }
  }

  if (count == 0u) {
    return f_statement_total_add(draft, FAK_MONEY, nexus_identity_uuid_nil(), amount) ? FF_NONE : FF_OVERFLOW;
  }

  is_exact = sum + (uint64)amount == 0u;

  if (is_exact) {
    for (index = 0u; is_fine && index < count; index++) {
      is_fine = f_statement_total_add(draft, others[index]->account_kind, others[index]->category, -others[index]->amount);
    }

    return is_fine ? FF_NONE : FF_OVERFLOW;
  }

  for (index = 0u; index < count; index++) {
    if (others[index]->amount != 0 && (others[index]->amount < 0) == (amount > 0)) {
      others[kept]       = others[index];
      parts[kept].id     = others[index]->category;
      parts[kept].weight = nexus_int64_magnitude(others[index]->amount);
      kept++;
    }
  }

  if (kept == 0u) {
    return f_statement_total_add(draft, FAK_MONEY, nexus_identity_uuid_nil(), amount) ? FF_NONE : FF_OVERFLOW;
  }

  moved = f_statement_transfer_get(draft, transaction, parts, kept);
  split = kept;

  if (moved > 0u) {
    parts[split].id     = nexus_identity_uuid_nil();
    parts[split].weight = moved;
    split++;
  }

  fault = faustus_money_apportion(amount, parts, split, shares);

  for (index = 0u; fault == FF_NONE && index < kept; index++) {
    if (!f_statement_total_add(draft, others[index]->account_kind, others[index]->category, shares[index])) {
      fault = FF_OVERFLOW;
    }
  }

  if (fault == FF_NONE && moved > 0u && !f_statement_total_add(draft, FAK_MONEY, nexus_identity_uuid_nil(), shares[kept])) {
    fault = FF_OVERFLOW;
  }

  return fault;
}

/*
Summary: adds the entry a transaction makes on the day its first uncounted line
  moved, or the pending one; lines of later days are left to later calls.
*/
static FaustusFault f_statement_transaction_add(NexusDataArena *arena, FaustusStatementDraft *draft, const FaustusTransaction *transaction,
                                                uint32 number, FaustusStatement *out_statement) {
  FaustusStatementEntry pending = {0, 0, 0, 0, TRUE};
  uint32                index;
  uint32                other;

  pending.day         = transaction->day;
  pending.transaction = number;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine    *line    = &transaction->lines[index];
    FaustusStatementEntry entry   = {0, 0, 0, 0, TRUE};
    boolean               is_seen = FALSE;
    FaustusFault          fault;

    if (!f_statement_is_own(draft, line)) {
      continue;
    }

    if (line->moved == FAUSTUS_DAY_NONE || line->moved > draft->stretch.last) {
      pending.checked = FALSE;

      if (transaction->day <= draft->stretch.last && !nexus_int64_add(pending.amount, line->amount, &pending.amount)) {
        return FF_OVERFLOW;
      }

      continue;
    }

    /* The lines of one day are one entry, made at the first of them. */
    for (other = 0u; !is_seen && other < index; other++) {
      is_seen = f_statement_is_own(draft, &transaction->lines[other]) && transaction->lines[other].moved == line->moved;
    }

    if (is_seen) {
      continue;
    }

    entry.day         = line->moved;
    entry.transaction = number;

    for (other = index; other < transaction->line_count; other++) {
      const FaustusLine *same = &transaction->lines[other];

      if (f_statement_is_own(draft, same) && same->moved == line->moved) {
        if (!nexus_int64_add(entry.amount, same->amount, &entry.amount)) {
          return FF_OVERFLOW;
        }

        entry.checked = entry.checked && (same->flags & FAUSTUS_LINE_CHECKED) != 0u;
      }
    }

    if (entry.day < draft->stretch.first) {
      if (!nexus_int64_add(out_statement->opening, entry.amount, &out_statement->opening)) {
        return FF_OVERFLOW;
      }

      continue;
    }

    if (entry.amount == 0) {
      continue;
    }

    (void)nexus_data_list_append(draft->entries, &entry);
    fault = f_statement_purpose_add(arena, draft, transaction, entry.amount);

    if (fault != FF_NONE) {
      return fault;
    }
  }

  if (pending.amount != 0) {
    (void)nexus_data_list_append(draft->pending, &pending);
  }

  return FF_NONE;
}

/* By day, those of one day in the order of the transactions. */
static int32 f_statement_entry_compare(const void *left, const void *right, void *user_data) {
  const FaustusStatementEntry *first  = (const FaustusStatementEntry *)left;
  const FaustusStatementEntry *second = (const FaustusStatementEntry *)right;

  (void)user_data;

  if (first->day != second->day) {
    return first->day < second->day ? -1 : 1;
  }

  if (first->transaction == second->transaction) {
    return 0;
  }

  return first->transaction < second->transaction ? -1 : 1;
}

FaustusFault faustus_statement_account(NexusDataArena *arena, const FaustusTransaction *transactions, uint32 transaction_count, NexusUUID account,
                                       FaustusCurrency currency, FaustusPeriod stretch, FaustusStatement *out_statement) {
  FaustusStatement      statement;
  FaustusStatementDraft draft;
  FaustusAmount         balance;
  uint32                index;

  nexus_memory_object_clear(statement);
  draft.entries  = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusStatementEntry), 16u);
  draft.pending  = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusStatementEntry), 4u);
  draft.totals   = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusStatementTotal), 8u);
  draft.account  = account;
  draft.currency = currency;
  draft.stretch  = stretch;

  for (index = 0u; index < transaction_count; index++) {
    FaustusFault fault;

    if ((transactions[index].flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
      continue;
    }

    fault = f_statement_transaction_add(arena, &draft, &transactions[index], index, &statement);

    if (fault != FF_NONE) {
      return fault;
    }
  }

  nexus_data_list_sort(draft.entries, f_statement_entry_compare, NULL);
  nexus_data_list_sort(draft.pending, f_statement_entry_compare, NULL);

  statement.entry_count   = (uint32)nexus_data_list_length_get(draft.entries);
  statement.pending_count = (uint32)nexus_data_list_length_get(draft.pending);
  statement.total_count   = (uint32)nexus_data_list_length_get(draft.totals);
  balance                 = statement.opening;

  for (index = 0u; index < statement.entry_count; index++) {
    FaustusStatementEntry *entry = (FaustusStatementEntry *)nexus_data_list_at(draft.entries, index);
    FaustusAmount         *sum   = entry->amount > 0 ? &statement.received : &statement.paid;

    if (!nexus_int64_add(balance, entry->amount, &balance) || !nexus_int64_add(*sum, entry->amount, sum)) {
      return FF_OVERFLOW;
    }

    entry->balance = balance;
    statement.unchecked += entry->checked ? 0u : 1u;
  }

  statement.closing = balance;
  statement.entries = statement.entry_count == 0u ? NULL : (const FaustusStatementEntry *)nexus_data_list_at_const(draft.entries, 0u);
  statement.pending = statement.pending_count == 0u ? NULL : (const FaustusStatementEntry *)nexus_data_list_at_const(draft.pending, 0u);
  statement.totals  = statement.total_count == 0u ? NULL : (const FaustusStatementTotal *)nexus_data_list_at_const(draft.totals, 0u);
  *out_statement    = statement;

  return FF_NONE;
}
