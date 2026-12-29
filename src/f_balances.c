#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

#define FAUSTUS_BALANCE_CAPACITY 64u

/* What one account holds of one virtual account in one currency. */
typedef struct FaustusSum {
  NexusUUID account;
  NexusUUID virtual_account;

  FaustusAmount moved;    /* what the account itself has */
  FaustusAmount incoming; /* on its way to it */
  FaustusAmount outgoing; /* still to leave it */
  FaustusAmount assigned; /* what counts for the virtual account */
  int64         quantity; /* a holding's units */

  FaustusCurrency    currency;
  FaustusAccountKind account_kind;
} FaustusSum;

/*
amounts and quantities are the sums of the sizes of everything counted. While
they fit 64 bits, so does every sum of any part of it, so no question asked of
the balances can overflow.
*/
struct FaustusBalances {
  NexusDataList *sums;
  uint64         amounts;
  uint64         quantities;
  FaustusDay     as_of;
};

FaustusBalances *faustus_balances_create(NexusDataArena *arena, FaustusDay as_of) {
  FaustusBalances *balances = (FaustusBalances *)nexus_data_arena_allocate(arena, NEXUS_SIZEOF(*balances));

  balances->sums       = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusSum), FAUSTUS_BALANCE_CAPACITY);
  balances->amounts    = 0u;
  balances->quantities = 0u;
  balances->as_of      = as_of;

  return balances;
}

static FaustusSum *f_balances_sum_get(FaustusBalances *balances, const FaustusLine *line) {
  FaustusSum made;
  uint_large index;

  for (index = 0u; index < nexus_data_list_length_get(balances->sums); index++) {
    FaustusSum *sum = (FaustusSum *)nexus_data_list_at(balances->sums, index);

    if (nexus_uint128_compare(sum->account, line->account) && nexus_uint128_compare(sum->virtual_account, line->virtual_account) &&
        sum->currency == line->currency) {
      return sum;
    }
  }

  nexus_memory_object_clear(made);
  made.account         = line->account;
  made.virtual_account = line->virtual_account;
  made.currency        = line->currency;
  made.account_kind    = line->account_kind;

  return (FaustusSum *)nexus_data_list_append(balances->sums, &made);
}

static boolean f_balances_is_left_out(const FaustusLine *line, const NexusUUID *accounts, uint32 account_count) {
  uint32 index;

  for (index = 0u; line->account_kind == FAK_MONEY && index < account_count; index++) {
    if (nexus_uint128_compare(line->account, accounts[index])) {
      return TRUE;
    }
  }

  return FALSE;
}

/*
Summary: counts a transaction (sign 1) or takes it out again (sign -1), passing
  over the lines on the money accounts left out.
*/
static FaustusFault f_balances_apply(FaustusBalances *balances, const FaustusTransaction *transaction, int64 sign, const NexusUUID *left_out,
                                     uint32 left_out_count) {
  uint64  amounts     = balances->amounts;
  uint64  quantities  = balances->quantities;
  boolean is_dated_in = transaction->day <= balances->as_of;
  uint32  index;

  if ((transaction->flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
    return FF_NONE;
  }

  /* All of it is measured before any of it is counted, so that a refusal changes nothing. */
  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line     = &transaction->lines[index];
    uint64             amount   = nexus_int64_magnitude(line->amount);
    uint64             quantity = nexus_int64_magnitude(line->quantity);

    if (!f_ledger_kind_is_own(line->account_kind)) {
      continue;
    }

    if (sign < 0) {
      amounts -= amount;
      quantities -= quantity;
    } else if (amount > (uint64)INT64_MAX_VAL - amounts || quantity > (uint64)INT64_MAX_VAL - quantities) {
      return FF_OVERFLOW;
    } else {
      amounts += amount;
      quantities += quantity;
    }
  }

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];
    FaustusSum        *sum;
    FaustusAmount      amount;
    boolean            is_moved;

    if (!f_ledger_kind_is_own(line->account_kind) || f_balances_is_left_out(line, left_out, left_out_count)) {
      continue;
    }

    sum    = f_balances_sum_get(balances, line);
    amount = sign * line->amount;
    /* Money moves on its own day; a holding or a debt counts from the transaction's. */
    is_moved = line->account_kind == FAK_MONEY ? line->moved != FAUSTUS_DAY_NONE && line->moved <= balances->as_of : is_dated_in;

    if (is_moved) {
      sum->moved += amount;
    } else if (is_dated_in && line->amount > 0) {
      sum->incoming += amount;
    } else if (is_dated_in) {
      sum->outgoing += amount;
    }

    if (is_dated_in) {
      sum->assigned += amount;
      sum->quantity += sign * line->quantity;
    }
  }

  balances->amounts    = amounts;
  balances->quantities = quantities;

  return FF_NONE;
}

FaustusFault faustus_balances_add(FaustusBalances *balances, const FaustusTransaction *transaction) {
  return f_balances_apply(balances, transaction, 1, NULL, 0u);
}

FaustusFault faustus_balances_add_without(FaustusBalances *balances, const FaustusTransaction *transaction, const NexusUUID *accounts,
                                          uint32 account_count) {
  return f_balances_apply(balances, transaction, 1, accounts, account_count);
}

FaustusFault faustus_balances_remove(FaustusBalances *balances, const FaustusTransaction *transaction) {
  return f_balances_apply(balances, transaction, -1, NULL, 0u);
}

FaustusAmount faustus_balances_account(const FaustusBalances *balances, NexusUUID account, FaustusCurrency currency) {
  FaustusAmount total = 0;
  uint_large    index;

  for (index = 0u; index < nexus_data_list_length_get(balances->sums); index++) {
    const FaustusSum *sum = (const FaustusSum *)nexus_data_list_at_const(balances->sums, index);

    if (nexus_uint128_compare(sum->account, account) && sum->currency == currency) {
      total += sum->moved;
    }
  }

  return total;
}

FaustusAmount faustus_balances_virtual(const FaustusBalances *balances, NexusUUID virtual_account, FaustusCurrency currency) {
  FaustusAmount total = 0;
  uint_large    index;

  for (index = 0u; index < nexus_data_list_length_get(balances->sums); index++) {
    const FaustusSum *sum = (const FaustusSum *)nexus_data_list_at_const(balances->sums, index);

    if (nexus_uint128_compare(sum->virtual_account, virtual_account) && sum->currency == currency) {
      total += sum->assigned;
    }
  }

  return total;
}

FaustusAmount faustus_balances_counted(const FaustusBalances *balances, FaustusCurrency currency) {
  FaustusAmount total = 0;
  uint_large    index;

  for (index = 0u; index < nexus_data_list_length_get(balances->sums); index++) {
    const FaustusSum *sum = (const FaustusSum *)nexus_data_list_at_const(balances->sums, index);

    if (!nexus_identity_uuid_is_nil(sum->virtual_account) && sum->currency == currency) {
      total += sum->assigned;
    }
  }

  return total;
}

FaustusAmount faustus_balances_share(const FaustusBalances *balances, NexusUUID account, NexusUUID virtual_account, FaustusCurrency currency) {
  FaustusAmount total = 0;
  uint_large    index;

  for (index = 0u; index < nexus_data_list_length_get(balances->sums); index++) {
    const FaustusSum *sum = (const FaustusSum *)nexus_data_list_at_const(balances->sums, index);

    if (nexus_uint128_compare(sum->account, account) && nexus_uint128_compare(sum->virtual_account, virtual_account) && sum->currency == currency) {
      total += sum->assigned;
    }
  }

  return total;
}

void faustus_balances_pending(const FaustusBalances *balances, NexusUUID account, FaustusCurrency currency, FaustusAmount *out_incoming,
                              FaustusAmount *out_outgoing) {
  FaustusAmount incoming = 0;
  FaustusAmount outgoing = 0;
  uint_large    index;

  for (index = 0u; index < nexus_data_list_length_get(balances->sums); index++) {
    const FaustusSum *sum = (const FaustusSum *)nexus_data_list_at_const(balances->sums, index);

    if (nexus_uint128_compare(sum->account, account) && sum->currency == currency) {
      incoming += sum->incoming;
      outgoing += sum->outgoing;
    }
  }

  *out_incoming = incoming;
  *out_outgoing = outgoing;
}

boolean faustus_balances_next(const FaustusBalances *balances, uint32 *cursor, FaustusBalanceEntry *out_entry) {
  const FaustusSum *sum;

  if ((uint_large)*cursor >= nexus_data_list_length_get(balances->sums)) {
    return FALSE;
  }

  sum = (const FaustusSum *)nexus_data_list_at_const(balances->sums, *cursor);

  out_entry->account         = sum->account;
  out_entry->virtual_account = sum->virtual_account;
  out_entry->moved           = sum->moved;
  out_entry->pending         = sum->incoming + sum->outgoing;
  out_entry->quantity        = sum->quantity;
  out_entry->currency        = sum->currency;
  out_entry->account_kind    = sum->account_kind;
  *cursor += 1u;

  return TRUE;
}
