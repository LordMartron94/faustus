/*
Subscriptions: what a schedule with terms asks of the owner. Its payments are the
schedule's (f_schedule.c) and the days it renews on a rhythm's (f_period.c).
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

/* A century of weekly renewals, past which a date binds nobody. */
#define FAUSTUS_SUBSCRIPTION_RENEWALS_MOST 5200

/* FALSE when the day the notice period ends before a renewal is outside the calendar. */
static boolean f_subscription_last_day(const FaustusRhythm *notice, FaustusDay renews, FaustusDay *out_day) {
  int64         months = notice->unit == FRU_YEARS ? 12 : 1;
  NexusDateTime date;
  NexusDateTime from;

  if (notice->unit == FRU_DAYS || notice->unit == FRU_WEEKS) {
    *out_day = renews - ((int64)notice->every * (notice->unit == FRU_WEEKS ? 7 : 1)) - 1;

    return nexus_time_date_from_days(*out_day, &date);
  }

  if (!nexus_time_date_from_days(renews, &from) || !nexus_time_date_add_months(from, -(months * (int64)notice->every), &date)) {
    return FALSE;
  }

  *out_day = nexus_time_date_to_days(date) - 1;

  return TRUE;
}

/* A period of a notice or renewal: days to years, or none. */
static boolean f_subscription_is_period(const FaustusRhythm *rhythm) {
  return rhythm->every == 0u || rhythm->unit <= FRU_YEARS;
}

FaustusFault faustus_subscription_cancel_by(const FaustusSubscription *subscription, FaustusDay today, FaustusDay *out_renews,
                                            FaustusDay *out_cancel_by) {
  FaustusRhythm renewal = subscription->renewal;
  FaustusDay    renews  = subscription->term_end;
  FaustusDay    last    = 0;
  int64         number;

  if (!f_subscription_is_period(&subscription->notice) || !f_subscription_is_period(&subscription->renewal)) {
    return FF_RHYTHM_INVALID;
  }

  renewal.start = subscription->term_end;

  for (number = 1; renews != FAUSTUS_DAY_NONE; number++) {
    if (!f_subscription_last_day(&subscription->notice, renews, &last)) {
      return FF_OVERFLOW;
    }

    if (last >= today) {
      break;
    }

    if (renewal.every == 0u || number > FAUSTUS_SUBSCRIPTION_RENEWALS_MOST) {
      renews = FAUSTUS_DAY_NONE;
    } else if (!f_period_occurrence(&renewal, number, &renews)) {
      return FF_OVERFLOW;
    }
  }

  *out_renews    = renews;
  *out_cancel_by = renews == FAUSTUS_DAY_NONE ? FAUSTUS_DAY_NONE : last;

  return FF_NONE;
}

/* How many days a unit of a rhythm lasts at most, in the order of the units. */
static const int64 faustus_subscription_unit_days[] = {1, 7, 31, 366, 31};

/* Room past a cycle for a clamped month end and a weekend shift. */
#define FAUSTUS_SUBSCRIPTION_SPARE 31

/* The payments from this many days before today to as many after it keep their money. */
#define FAUSTUS_SUBSCRIPTION_HELD 31

/* The occurrences due within from..through, in the arena. */
static FaustusFault f_subscription_expected(NexusDataArena *arena, const FaustusCommitment *commitment, FaustusDay from, FaustusDay through,
                                            FaustusExpected **out_expected, uint32 *out_count) {
  uint32       count = 0u;
  FaustusFault fault = faustus_schedule_expected(commitment, from, through, NULL, 0u, &count);

  if (fault != FF_CAPACITY && fault != FF_NONE) {
    return fault;
  }

  *out_expected = (FaustusExpected *)nexus_data_arena_allocate(arena, ((uint_large)count + 1u) * NEXUS_SIZEOF(**out_expected));

  return faustus_schedule_expected(commitment, from, through, *out_expected, count, out_count);
}

/*
The first occurrence due on `from` or later that still lacks something; its due
is FAUSTUS_DAY_NONE when there is none within two cycles.
*/
static FaustusFault f_subscription_next(const FaustusCommitment *commitment, FaustusDay from, FaustusExpected *out_next) {
  const FaustusRhythm *rhythm = &commitment->schedule->rhythm;
  FaustusExpected     *expected;
  NexusDataArena       arena;
  FaustusFault         fault = faustus_schedule_check(commitment->schedule);
  FaustusDay           start;
  uint32               count = 0u;
  uint32               index;

  out_next->due = FAUSTUS_DAY_NONE;

  if (fault != FF_NONE) {
    return fault;
  }

  start = from > rhythm->start ? from : rhythm->start;
  nexus_data_arena_initialize(&arena);
  fault = f_subscription_expected(&arena, commitment, from,
                                  start + (2 * (int64)rhythm->every * faustus_subscription_unit_days[rhythm->unit]) + FAUSTUS_SUBSCRIPTION_SPARE,
                                  &expected, &count);

  for (index = 0u; fault == FF_NONE && index < count; index++) {
    if (faustus_schedule_lacking(&expected[index]) > 0) {
      *out_next = expected[index];

      break;
    }
  }

  nexus_data_arena_release(&arena);

  return fault;
}

FaustusFault faustus_subscription_cost(const FaustusCommitment *commitment, FaustusDay today, FaustusCost *out_cost) {
  const FaustusSchedule *schedule = commitment->schedule;
  FaustusExpected        next;
  FaustusCost            cost;
  FaustusFault           fault;

  cost.next      = FAUSTUS_DAY_NONE;
  cost.amount    = 0;
  cost.per_month = 0;
  cost.per_year  = 0;

  if (schedule->income || !nexus_identity_uuid_is_nil(schedule->to_account)) {
    *out_cost = cost;

    return FF_NONE;
  }

  fault = f_subscription_next(commitment, today, &next);

  if (fault == FF_NONE && next.due != FAUSTUS_DAY_NONE) {
    cost.next   = next.day;
    cost.amount = next.amount;
    fault       = faustus_period_view_amount(next.amount, &schedule->rhythm, FV_MONTH, &cost.per_month);
  }

  if (fault == FF_NONE && next.due != FAUSTUS_DAY_NONE) {
    fault = faustus_period_view_amount(next.amount, &schedule->rhythm, FV_YEAR, &cost.per_year);
  }

  if (fault == FF_NONE) {
    *out_cost = cost;
  }

  return fault;
}

boolean faustus_subscription_later_charge(const FaustusSchedule *schedule, FaustusDay last, FaustusDay cancelled, FaustusAmount amount,
                                          const FaustusTransaction *transaction) {
  FaustusAmount paid      = faustus_schedule_paid(schedule, transaction);
  FaustusAmount apart     = paid > amount ? paid - amount : amount - paid;
  FaustusDay    from      = last == FAUSTUS_DAY_NONE ? cancelled : last + FAUSTUS_SCHEDULE_MATCH_DAYS + 1;
  boolean       has_party = !nexus_identity_uuid_is_nil(schedule->party);

  if (paid == 0 || transaction->day < from) {
    return FALSE;
  }

  if (!has_party) {
    return apart == 0;
  }

  return nexus_uint128_compare(schedule->party, transaction->party) && apart <= amount / FAUSTUS_SCHEDULE_MATCH_PART;
}

/* Whether a commitment is paid out of a virtual account's money in a currency. */
static boolean f_subscription_spends(const FaustusSchedule *schedule, NexusUUID virtual_account, FaustusCurrency currency) {
  return !schedule->income && nexus_identity_uuid_is_nil(schedule->to_account) && schedule->currency == currency &&
         nexus_uint128_compare(schedule->virtual_account, virtual_account);
}

FaustusFault faustus_subscription_freed(const FaustusCommitment *commitments, uint32 commitment_count, uint32 cancelled, FaustusDay last,
                                        FaustusDay today, FaustusAmount held, FaustusAmount *out_amount) {
  const FaustusSchedule *schedule = commitments[cancelled].schedule;
  FaustusExpected        gone;
  NexusDataArena         arena;
  FaustusAmount          spare   = held;
  FaustusDay             through = 0;
  FaustusFault           fault;
  uint32                 at;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(cancelled < commitment_count, "faustus: not one of the commitments");

  if (schedule->income || !nexus_identity_uuid_is_nil(schedule->to_account) || nexus_identity_uuid_is_nil(schedule->virtual_account) ||
      nexus_uint128_compare(schedule->virtual_account, faustus_ledger_unassigned_id())) {
    *out_amount = 0;

    return FF_NONE;
  }

  fault = f_subscription_next(&commitments[cancelled], last == FAUSTUS_DAY_NONE ? today : last + 1, &gone);

  if (fault != FF_NONE || gone.due == FAUSTUS_DAY_NONE) {
    if (fault == FF_NONE) {
      *out_amount = 0;
    }

    return fault;
  }

  nexus_data_arena_initialize(&arena);
  through = gone.due < today + FAUSTUS_SUBSCRIPTION_HELD ? gone.due : today + FAUSTUS_SUBSCRIPTION_HELD;

  for (at = 0u; fault == FF_NONE && at < commitment_count && spare > 0; at++) {
    FaustusExpected *expected;
    uint32           count = 0u;
    uint32           index;

    if (at == cancelled || !f_subscription_spends(commitments[at].schedule, schedule->virtual_account, schedule->currency)) {
      continue;
    }

    fault = faustus_schedule_check(commitments[at].schedule);

    if (fault == FF_NONE) {
      fault = f_subscription_expected(&arena, &commitments[at], today - FAUSTUS_SUBSCRIPTION_HELD, through, &expected, &count);
    }

    for (index = 0u; fault == FF_NONE && index < count && spare > 0; index++) {
      spare -= faustus_schedule_lacking(&expected[index]);
    }
  }

  nexus_data_arena_release(&arena);

  if (fault == FF_NONE) {
    spare       = spare > 0 ? spare : 0;
    *out_amount = spare < gone.amount ? spare : gone.amount;
  }

  return fault;
}
