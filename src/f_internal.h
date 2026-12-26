#pragma once

#include <nexus.h>

#include <faustus.h>

/* A total order of IDs, which breaks ties the same way each time. */
static NEXUS_MAYBE_UNUSED boolean f_id_precedes(NexusUUID first, NexusUUID second) {
  return first.hi != second.hi ? first.hi < second.hi : first.lo < second.lo;
}

/* Summary: TRUE for an account of the caller's: a money account, holding or debt. */
static NEXUS_MAYBE_UNUSED boolean f_ledger_kind_is_own(FaustusAccountKind kind) {
  return kind == FAK_MONEY || kind == FAK_HOLDING || kind == FAK_DEBT;
}

/*
Summary: scaled divided by down, above zero, rounded half away from zero.
Returns: FF_NONE, or FF_OVERFLOW when it does not fit 64 bits.
*/
extern FaustusFault f_money_quotient_round(NexusInt128 scaled, NexusInt128 down, FaustusAmount *out_amount);

/* Summary: the decimals of a currency; FALSE for one Faustus does not know. */
extern boolean f_money_digits_find(FaustusCurrency currency, uint32 *out_digits);
