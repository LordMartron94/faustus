/*
Cards and pay-later: when an account is collected or filled, how much that is, and
which virtual accounts it comes from.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

static FaustusFault f_card_account_check(const FaustusAccount *account, FaustusCurrency currency) {
  if (account == NULL || account->kind != FAK_MONEY) {
    return FF_ACCOUNT_UNKNOWN;
  }

  if (account->closed) {
    return FF_ACCOUNT_CLOSED;
  }

  if (!account->counted) {
    return FF_NOT_COUNTED;
  }

  return f_ledger_account_holds(account, currency) ? FF_NONE : FF_CURRENCY_NOT_HELD;
}

FaustusFault faustus_card_check(const FaustusCardRule *rule, const FaustusChart *chart) {
  FaustusDay   day = 0;
  FaustusFault fault;

  fault = faustus_card_day(rule, rule->collection.start, &day);

  if (fault != FF_NONE) {
    return fault;
  }

  fault = faustus_card_closing(rule, day, &day);

  if (fault != FF_NONE) {
    return fault;
  }

  if (rule->level < 0) {
    return FF_RULE_AMOUNT;
  }

  if (nexus_uint128_compare(rule->card, rule->paying_account)) {
    return FF_SAME_PLACE;
  }

  fault = f_card_account_check(f_ledger_account_find(chart, rule->card), rule->currency);

  return fault != FF_NONE ? fault : f_card_account_check(f_ledger_account_find(chart, rule->paying_account), rule->currency);
}

FaustusFault faustus_card_day(const FaustusCardRule *rule, FaustusDay after, FaustusDay *out_day) {
  const FaustusRhythm *rhythm = &rule->collection;
  NexusDateTime        date;
  FaustusDay           day    = 0;
  int64                number = 0;

  if (rhythm->every == 0u || rhythm->unit >= FRU_COUNT || !nexus_time_date_from_days(rhythm->start, &date)) {
    return FF_RHYTHM_INVALID;
  }

  if (!f_period_number(rhythm, after, &number)) {
    return FF_OVERFLOW;
  }

  /* A month's last day may be before the start it is counted from. */
  for (number = number < 0 ? 0 : number;; number++) {
    if (!f_period_occurrence(rhythm, number, &day)) {
      return FF_OVERFLOW;
    }

    if (day > after && day >= rhythm->start) {
      break;
    }
  }

  *out_day = day;

  return FF_NONE;
}

FaustusFault faustus_card_closing(const FaustusCardRule *rule, FaustusDay due, FaustusDay *out_day) {
  FaustusRhythm rhythm = rule->collection;
  NexusDateTime date;
  int64         number = 0;

  if (rule->closing == FAUSTUS_DAY_NONE || rule->level > 0) {
    *out_day = FAUSTUS_DAY_NONE;

    return FF_NONE;
  }

  rhythm.start = rule->closing;

  if (rhythm.every == 0u || rhythm.unit >= FRU_COUNT || !nexus_time_date_from_days(rhythm.start, &date)) {
    return FF_RHYTHM_INVALID;
  }

  /* A statement need not close on a month's last day when its collection is on one: only a closing that is one says so. */
  if (rhythm.unit == FRU_MONTH_END && date.day != nexus_time_month_days(date.year, date.month)) {
    rhythm.unit = FRU_MONTHS;
  }

  return f_period_number(&rhythm, due - 1, &number) && f_period_occurrence(&rhythm, number, out_day) ? FF_NONE : FF_OVERFLOW;
}

FaustusAmount faustus_card_owed(const FaustusCardRule *rule, const FaustusBalances *balances, FaustusAmount collected) {
  FaustusAmount balance = faustus_balances_account(balances, rule->card, rule->currency);
  FaustusAmount owed    = balance < rule->level ? rule->level - balance : 0;

  return owed > collected ? owed - collected : 0;
}

/* The two lines that move one virtual account's amount to the card. */
static void f_card_pair(const FaustusCardRule *rule, NexusUUID virtual_account, FaustusAmount amount, FaustusDay day, FaustusLine *out_lines) {
  out_lines[0] = faustus_ledger_line_money(rule->paying_account, virtual_account, rule->currency, -amount, day);
  out_lines[1] = faustus_ledger_line_money(rule->card, virtual_account, rule->currency, amount, day);
}

FaustusFault faustus_card_lines(const FaustusCardRule *rule, const FaustusBalances *balances, FaustusAmount amount, FaustusDay day,
                                FaustusLine *out_lines, uint32 capacity, uint32 *out_count) {
  NexusUUID           unassigned = faustus_ledger_unassigned_id();
  FaustusBalanceEntry entry;

  NexusDataArena arena;
  NexusDataList *spent;
  FaustusPart   *parts;
  FaustusAmount *shares;

  FaustusAmount total  = 0;
  FaustusAmount beyond = 0;
  FaustusFault  fault  = FF_NONE;

  uint32 cursor = 0u;
  uint32 needed = 0u;
  uint32 count;
  uint32 index;

  NEXUS_PROGRAM_PRECONDITION(amount > 0, "faustus: nothing is collected");

  nexus_data_arena_initialize(&arena);
  spent = nexus_data_list_create_in_arena(&arena, NEXUS_SIZEOF(FaustusPart), 8u);

  /* What each virtual account spent from the card: its share of it below zero. */
  for (;;) {
    FaustusAmount share;
    FaustusPart   part;

    if (!faustus_balances_next(balances, &cursor, &entry)) {
      break;
    }

    if (!nexus_uint128_compare(entry.account, rule->card) || entry.currency != rule->currency || nexus_identity_uuid_is_nil(entry.virtual_account)) {
      continue;
    }

    /* Only orders move what stands on Due later. */
    if (nexus_uint128_compare(entry.virtual_account, faustus_ledger_due_later_id())) {
      continue;
    }

    share = faustus_balances_share(balances, rule->card, entry.virtual_account, rule->currency);

    if (share < 0) {
      part.id     = entry.virtual_account;
      part.weight = (uint64)-share;
      total -= share;
      (void)nexus_data_list_append(spent, &part);
    }
  }

  count  = (uint32)nexus_data_list_length_get(spent);
  parts  = (FaustusPart *)nexus_data_arena_allocate(&arena, ((uint_large)count + 1u) * NEXUS_SIZEOF(*parts));
  shares = (FaustusAmount *)nexus_data_arena_allocate(&arena, ((uint_large)count + 1u) * NEXUS_SIZEOF(*shares));

  for (index = 0u; index < count; index++) {
    parts[index]  = *(const FaustusPart *)nexus_data_list_at_const(spent, index);
    shares[index] = (FaustusAmount)parts[index].weight;
  }

  if (amount < total) {
    fault = faustus_money_apportion(amount, parts, count, shares);
  } else {
    beyond = amount - total;
  }

  /* What is beyond all that was spent is Unassigned's, with what Unassigned spent itself. */
  for (index = 0u; beyond > 0 && index < count; index++) {
    if (nexus_uint128_compare(parts[index].id, unassigned)) {
      shares[index] += beyond;
      beyond = 0;
    }
  }

  if (beyond > 0) {
    parts[count].id = unassigned;
    shares[count]   = beyond;
    count++;
  }

  for (index = 0u; index < count; index++) {
    needed += shares[index] != 0 ? 2u : 0u;
  }

  if (fault == FF_NONE) {
    *out_count = needed;
    fault      = needed > capacity ? FF_CAPACITY : FF_NONE;
  }

  for (needed = 0u, index = 0u; fault == FF_NONE && index < count; index++) {
    if (shares[index] != 0) {
      f_card_pair(rule, parts[index].id, shares[index], day, out_lines + needed);
      needed += 2u;
    }
  }

  nexus_data_arena_release(&arena);

  return fault;
}

FaustusAmount faustus_card_over(const FaustusSingle *limits, uint32 count, FaustusDay day, FaustusAmount balance) {
  const FaustusSingle *limit = NULL;
  uint32               index;

  for (index = 0u; index < count; index++) {
    if (limits[index].day <= day && (limit == NULL || limits[index].day >= limit->day)) {
      limit = &limits[index];
    }
  }

  if (limit == NULL || balance >= 0 || -balance <= limit->amount) {
    return 0;
  }

  return -balance - limit->amount;
}
