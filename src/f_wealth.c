#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

/* A unit of a holding, in the decimals of its quantity: 10 to FAUSTUS_QUANTITY_SCALE. */
#define FAUSTUS_WEALTH_UNIT ((int64)100000000)

FaustusFault faustus_wealth_holding_value(const FaustusBalances *balances, NexusUUID holding, FaustusCurrency currency, FaustusDay day,
                                          const FaustusValuation *valuations, uint32 valuation_count, FaustusHoldingValue *out_value) {
  const FaustusValuation *latest = NULL;
  FaustusBalanceEntry     entry;
  FaustusHoldingValue     held;
  uint32                  cursor = 0u;
  uint32                  index;

  held.quantity  = 0;
  held.paid      = 0;
  held.value     = 0;
  held.valued_on = FAUSTUS_DAY_NONE;

  /* The balances keep every sum within 64 bits. */
  for (;;) {
    if (!faustus_balances_next(balances, &cursor, &entry)) {
      break;
    }

    if (entry.currency == currency && nexus_uint128_compare(entry.account, holding)) {
      held.quantity += entry.quantity;
      held.paid += entry.moved + entry.pending;
    }
  }

  for (index = 0u; index < valuation_count; index++) {
    const FaustusValuation *valuation = &valuations[index];
    boolean                 is_it     = valuation->currency == currency && nexus_uint128_compare(valuation->account, holding);

    if (is_it && valuation->day <= day && (latest == NULL || valuation->day >= latest->day)) {
      latest = valuation;
    }
  }

  if (latest != NULL) {
    NexusInt128  scaled = nexus_int128_from_int64(0);
    boolean      is_exact;
    FaustusFault fault;

    is_exact = nexus_int128_multiply(nexus_int128_from_int64(held.quantity), nexus_int128_from_int64(latest->value), &scaled);
    NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: a product of 64 bits left 128");
    fault = f_money_quotient_round(scaled, nexus_int128_from_int64(FAUSTUS_WEALTH_UNIT), &held.value);

    if (fault != FF_NONE) {
      return fault;
    }

    held.valued_on = latest->day;
  } else if (held.quantity > 0 && held.paid > 0) {
    held.value = held.paid;
  }

  *out_value = held;

  return FF_NONE;
}

FaustusFault faustus_wealth_held_check(const FaustusBalances *balances) {
  FaustusBalanceEntry entry;
  uint32              cursor = 0u;

  for (;;) {
    if (!faustus_balances_next(balances, &cursor, &entry)) {
      break;
    }

    /* A holding has one currency, so its entry has all of it. */
    if (entry.account_kind == FAK_HOLDING && entry.quantity < 0) {
      return FF_HOLDING_SHORT;
    }
  }

  return FF_NONE;
}

FaustusAmount faustus_wealth_emergency(FaustusAmount value, uint32 share) {
  NexusInt128 scaled    = nexus_int128_from_int64(0);
  NexusInt128 counted   = nexus_int128_from_int64(0);
  NexusInt128 remainder = nexus_int128_from_int64(0);
  int64       result    = 0;
  boolean     is_exact;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(share <= FAUSTUS_SHARE_WHOLE, "faustus: a share of more than the whole");

  is_exact = nexus_int128_multiply(nexus_int128_from_int64(value), nexus_int128_from_uint64(share), &scaled) &&
             nexus_int128_divide_modulo(scaled, nexus_int128_from_uint64(FAUSTUS_SHARE_WHOLE), &counted, &remainder) &&
             nexus_int128_to_int64(counted, &result);
  NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: a part of an amount left it");

  return result;
}

/* Adds an amount in `from` to a sum in the currency asked for. */
static FaustusFault f_wealth_add(FaustusAmount amount, FaustusCurrency from, FaustusCurrency into, const FaustusRate *rates, uint32 rate_count,
                                 FaustusAmount *sum) {
  const FaustusRate *rate  = NULL;
  FaustusAmount      made  = amount;
  NexusInt128        total = nexus_int128_from_int64(0);
  uint32             index;

  if (amount == 0) {
    return FF_NONE;
  }

  if (from != into) {
    FaustusFault fault;

    for (index = 0u; index < rate_count; index++) {
      if (rates[index].from == from && rates[index].to == into) {
        rate = &rates[index];
      }
    }

    if (rate == NULL) {
      return FF_CURRENCY_UNKNOWN;
    }

    fault = faustus_money_convert(amount, rate, &made);

    if (fault != FF_NONE) {
      return fault;
    }
  }

  if (!nexus_int128_add(nexus_int128_from_int64(*sum), nexus_int128_from_int64(made), &total) || !nexus_int128_to_int64(total, sum)) {
    return FF_OVERFLOW;
  }

  return FF_NONE;
}

FaustusFault faustus_wealth_worth(const FaustusBalances *balances, FaustusDay day, const FaustusValuation *valuations, uint32 valuation_count,
                                  const FaustusRate *rates, uint32 rate_count, FaustusCurrency currency, FaustusWorth *out_worth) {
  FaustusBalanceEntry entry;
  FaustusWorth        worth;
  FaustusFault        fault  = FF_NONE;
  uint32              cursor = 0u;

  nexus_memory_object_clear(worth);
  worth.oldest_valuation = FAUSTUS_DAY_NONE;

  for (;;) {
    if (fault != FF_NONE || !faustus_balances_next(balances, &cursor, &entry)) {
      break;
    }

    if (entry.account_kind == FAK_MONEY) {
      fault = f_wealth_add(entry.moved + entry.pending, entry.currency, currency, rates, rate_count, &worth.money);
    } else if (entry.account_kind == FAK_HOLDING) {
      /* A holding's lines name no virtual account, so it has one entry for each currency. */
      FaustusHoldingValue held;

      fault = faustus_wealth_holding_value(balances, entry.account, entry.currency, day, valuations, valuation_count, &held);

      if (fault == FF_NONE) {
        fault = f_wealth_add(held.value, entry.currency, currency, rates, rate_count, &worth.assets);
      }

      if (fault == FF_NONE && held.quantity != 0 && held.valued_on != FAUSTUS_DAY_NONE &&
          (worth.oldest_valuation == FAUSTUS_DAY_NONE || held.valued_on < worth.oldest_valuation)) {
        worth.oldest_valuation = held.valued_on;
      }
    } else {
      FaustusAmount owed = entry.moved + entry.pending;

      fault = f_wealth_add(owed, entry.currency, currency, rates, rate_count, owed < 0 ? &worth.debts : &worth.claims);
    }
  }

  if (fault == FF_NONE) {
    fault = f_wealth_add(worth.money, currency, currency, NULL, 0u, &worth.total);
  }

  if (fault == FF_NONE) {
    fault = f_wealth_add(worth.assets, currency, currency, NULL, 0u, &worth.total);
  }

  if (fault == FF_NONE) {
    fault = f_wealth_add(worth.debts, currency, currency, NULL, 0u, &worth.total);
  }

  if (fault == FF_NONE) {
    fault = f_wealth_add(worth.claims, currency, currency, NULL, 0u, &worth.total);
  }

  if (fault == FF_NONE) {
    *out_worth = worth;
  }

  return fault;
}
