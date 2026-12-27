#pragma once

#include <nexus.h>

#include <faustus.h>

/* Summary: an estimated amount, or one the same party asks, may be off by one part in this many. */
#define FAUSTUS_SCHEDULE_MATCH_PART 4

/* Summary: a total order of IDs, which breaks ties the same way each time. */
static NEXUS_MAYBE_UNUSED boolean f_id_precedes(NexusUUID first, NexusUUID second) {
  return first.hi != second.hi ? first.hi < second.hi : first.lo < second.lo;
}

/* Summary: TRUE for an account of the caller's: a money account, holding or debt. */
static NEXUS_MAYBE_UNUSED boolean f_ledger_kind_is_own(FaustusAccountKind kind) {
  return kind == FAK_MONEY || kind == FAK_HOLDING || kind == FAK_DEBT;
}

/*
Summary: how many of each unit of a rhythm a year has, so that lengths compare: 364 days
are 52 weeks and 12 months, and a month's last day is a month.
*/
static NEXUS_MAYBE_UNUSED int64 f_period_units_a_year(FaustusRhythmUnit unit) {
  static const int64 units[] = {364, 52, 12, 1, 12};

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(unit < FRU_COUNT, "faustus: not a unit of a rhythm");

  return units[unit];
}

/* Summary: how many days a unit of a rhythm lasts at most. */
static NEXUS_MAYBE_UNUSED int64 f_period_unit_days(FaustusRhythmUnit unit) {
  static const int64 days[] = {1, 7, 31, 366, 31};

  NEXUS_PROGRAM_PRECONDITION(unit < FRU_COUNT, "faustus: not a unit of a rhythm");

  return days[unit];
}

/* Summary: the same day of the month `months` on, as a day; FALSE outside the calendar. */
static NEXUS_MAYBE_UNUSED boolean f_period_months_on(FaustusDay day, int64 months, FaustusDay *out_day) {
  NexusDateTime date;
  NexusDateTime moved;

  if (!nexus_time_date_from_days(day, &date) || !nexus_time_date_add_months(date, months, &moved)) {
    return FALSE;
  }

  *out_day = nexus_time_date_to_days(moved);

  return TRUE;
}

/*
Summary: orders elements that begin with a virtual account's ID by it, for nexus_data_array_sort.
*/
static NEXUS_MAYBE_UNUSED int32 f_virtual_compare(const void *left, const void *right, void *user_data) {
  const NexusUUID first  = *(const NexusUUID *)left;
  const NexusUUID second = *(const NexusUUID *)right;

  (void)user_data;

  if (nexus_uint128_compare(first, second)) {
    return 0;
  }

  return f_id_precedes(first, second) ? -1 : 1;
}

/* Summary: where the element whose ID is at `offset` stands; the list's length when it is not there. */
static NEXUS_MAYBE_UNUSED uint_large f_list_find(const NexusDataList *list, uint_large offset, NexusUUID id) {
  uint_large length = nexus_data_list_length_get(list);
  uint_large index;

  for (index = 0u; index < length; index++) {
    const byte *each = (const byte *)nexus_data_list_at_const(list, index);

    if (nexus_uint128_compare(*(const NexusUUID *)(const void *)(each + offset), id)) {
      break;
    }
  }

  return index;
}

/*
Summary: a schedule whose payments come out of a virtual account's money: no money in, not Unassigned's, and no
transfer unless it repays a debt.
*/
static NEXUS_MAYBE_UNUSED boolean f_schedule_spends(const FaustusSchedule *schedule) {
  return !schedule->income && (nexus_identity_uuid_is_nil(schedule->to_account) || schedule->repays) &&
         !nexus_identity_uuid_is_nil(schedule->virtual_account) && !nexus_uint128_compare(schedule->virtual_account, faustus_ledger_unassigned_id());
}

/* Summary: the chart's account or virtual account with an ID; NULL when there is none. */
extern const FaustusAccount        *f_ledger_account_find(const FaustusChart *chart, NexusUUID id);
extern const FaustusVirtualAccount *f_ledger_virtual_find(const FaustusChart *chart, NexusUUID id);
/* Summary: TRUE when the account holds the currency; one that names none holds any. */
extern boolean f_ledger_account_holds(const FaustusAccount *account, FaustusCurrency currency);

/* Summary: TRUE when the rhythm's cycle is longer than the other's, by year average. */
static NEXUS_MAYBE_UNUSED boolean f_period_is_longer(const FaustusRhythm *rhythm, const FaustusRhythm *other) {
  return (int64)rhythm->every * f_period_units_a_year(other->unit) > (int64)other->every * f_period_units_a_year(rhythm->unit);
}

/*
Summary: scaled divided by down, above zero, rounded half away from zero.
Returns: FF_NONE, or FF_OVERFLOW when it does not fit 64 bits.
*/
extern FaustusFault f_money_quotient_round(NexusInt128 scaled, NexusInt128 down, FaustusAmount *out_amount);

/* Summary: the day of occurrence `number` of a rhythm, 0 the one of its start; FALSE outside the calendar. */
extern boolean f_period_occurrence(const FaustusRhythm *rhythm, int64 number, FaustusDay *out_day);

/* Summary: the number of the last occurrence on or before a day; FALSE outside the calendar. */
extern boolean f_period_number(const FaustusRhythm *rhythm, FaustusDay day, int64 *out_number);

/* Summary: the decimals of a currency; FALSE for one Faustus does not know. */
extern boolean f_money_digits_find(FaustusCurrency currency, uint32 *out_digits);

/* An amount of a day: income, or a payment marked unexpected, with the virtual account that paid it. */
typedef struct FaustusHistoryEntry {
  NexusUUID     id;
  NexusUUID     virtual_account;
  FaustusAmount amount;
  FaustusDay    day;
} FaustusHistoryEntry;

/* A move of the owner's own between two virtual accounts. */
typedef struct FaustusHistoryMove {
  NexusUUID     from;
  NexusUUID     into;
  FaustusAmount amount;
  FaustusDay    day;
} FaustusHistoryMove;

/* A purchase from a party. */
typedef struct FaustusHistoryPayment {
  NexusUUID     party;
  NexusUUID     account;
  NexusUUID     virtual_account;
  NexusUUID     category;
  FaustusAmount amount;
  FaustusDay    day;
} FaustusHistoryPayment;

struct FaustusHistory {
  const FaustusChart      *chart;
  const FaustusPeriodRule *rules;
  NexusDataList           *income;
  NexusDataList           *unexpected;
  NexusDataList           *refunds; /* by the ID of the purchase */
  NexusDataList           *moves;
  NexusDataList           *payments;

  uint64          amounts; /* the sizes of everything kept: while they fit 64 bits, every sum does */
  uint32          rule_count;
  FaustusCurrency currency;
  FaustusDay      today;
};

/*
Summary: the terms in force on a day: the latest from on or before it, before the
first the first; of two from one day the later in the array. NULL for none.
*/
extern const FaustusDebtTerms *f_debt_terms_at(const FaustusDebtTerms *terms, uint32 count, FaustusDay day);

/* Summary: the target of a virtual account, or the layer with an ID; NULL when there is none. */
extern const FaustusTarget *f_waterfall_target_find(const FaustusRules *rules, NexusUUID virtual_account);
extern const FaustusLayer  *f_waterfall_layer_find(const FaustusRules *rules, NexusUUID id);

/*
Summary: a debt's required payments after `today`, none on or before
  paused_until: out_payments, zeroed by the caller, gets each at its day less
  today.
Returns: FF_NONE, or FF_OVERFLOW when the debt outgrows the numbers.
*/
extern FaustusFault f_debt_required_payments(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay today,
                                             FaustusDay paused_until, FaustusAmount *out_payments, uint32 day_count);

/*
Summary: faustus_schedule_expected into a list of the arena's. with_overdue adds the kept occurrences due before
commitment->since, which the schedule expected before its days changed.
*/
extern FaustusFault f_schedule_expected_list(NexusDataArena *arena, const FaustusCommitment *commitment, FaustusDay from, FaustusDay through,
                                             boolean with_overdue, FaustusExpected **out_expected, uint32 *out_count);
