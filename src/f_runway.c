/*
The runway: what a scenario costs and brings on each day from its start, added up
until the money no longer covers it.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

/* The days looked at: the years, and their leap days. */
#define FAUSTUS_RUNWAY_DAYS (((uint32)FAUSTUS_RUNWAY_YEARS * 365u) + ((uint32)FAUSTUS_RUNWAY_YEARS / 4u))
/* Schedules are asked for this many days at a time, so that their occurrences fit a buffer. */
#define FAUSTUS_RUNWAY_STRETCH  31
#define FAUSTUS_RUNWAY_EXPECTED 96u
/* How far back an occurrence may still be open. */
#define FAUSTUS_RUNWAY_OPEN_BACK 400
/* A weekend shift moves a payment at most this far from the day that names it. */
#define FAUSTUS_RUNWAY_SHIFT 3

static FaustusFault f_runway_add(FaustusAmount *sum, FaustusAmount amount) {
  if ((amount > 0 && *sum > INT64_MAX_VAL - amount) || (amount < 0 && *sum < INT64_MIN_VAL - amount)) {
    return FF_OVERFLOW;
  }

  *sum += amount;

  return FF_NONE;
}

/* An amount of a currency in the scenario's. */
static FaustusFault f_runway_convert(const FaustusScenario *scenario, FaustusCurrency currency, FaustusAmount amount, FaustusAmount *out_amount) {
  const FaustusRate *found = NULL;
  uint32             index;

  if (currency == scenario->currency) {
    *out_amount = amount;

    return FF_NONE;
  }

  for (index = 0u; index < scenario->rate_count; index++) {
    if (scenario->rates[index].from == currency && scenario->rates[index].to == scenario->currency) {
      found = &scenario->rates[index];
    }
  }

  return found == NULL ? FF_CURRENCY_UNKNOWN : faustus_money_convert(amount, found, out_amount);
}

static const FaustusRunwayChoice *f_runway_choice_find(const FaustusScenario *scenario, NexusUUID subject) {
  uint32 index;

  for (index = 0u; index < scenario->choice_count; index++) {
    if (nexus_uint128_compare(scenario->choices[index].subject, subject)) {
      return &scenario->choices[index];
    }
  }

  return NULL;
}

/* A schedule's payments on their days; what is still open from before the start on the first. */
static FaustusFault f_runway_commitment_add(const FaustusScenario *scenario, const FaustusCommitment *commitment, FaustusAmount *flows) {
  const FaustusSchedule     *schedule = commitment->schedule;
  const FaustusRunwayChoice *choice   = f_runway_choice_find(scenario, schedule->id);
  FaustusDay                 end      = scenario->start + (FaustusDay)FAUSTUS_RUNWAY_DAYS;
  FaustusDay                 from     = scenario->start - FAUSTUS_RUNWAY_OPEN_BACK;
  FaustusExpected            expected[FAUSTUS_RUNWAY_EXPECTED];
  FaustusFault               fault = FF_NONE;

  if (schedule->repays || (!schedule->income && !nexus_identity_uuid_is_nil(schedule->to_account))) {
    return FF_NONE;
  }

  from = commitment->since > from ? commitment->since : from;

  for (;;) {
    FaustusDay through = from + FAUSTUS_RUNWAY_STRETCH - 1;
    uint32     count   = 0u;
    uint32     index;

    if (fault != FF_NONE || from >= end + FAUSTUS_RUNWAY_SHIFT) {
      break;
    }

    fault = faustus_schedule_expected(commitment, from, through, expected, FAUSTUS_RUNWAY_EXPECTED, &count);

    for (index = 0u; fault == FF_NONE && index < count; index++) {
      FaustusExpected occurrence = expected[index];
      FaustusAmount   amount;
      FaustusDay      day;

      if (choice != NULL) {
        occurrence.amount = choice->amount;
      }

      amount = faustus_schedule_lacking(&occurrence);
      day    = occurrence.day < scenario->start ? scenario->start : occurrence.day;

      /* An income that is late is not counted on. */
      if (amount == 0 || day >= end || (schedule->income && occurrence.day < scenario->start)) {
        continue;
      }

      fault = f_runway_convert(scenario, schedule->currency, amount, &amount);

      if (fault == FF_NONE) {
        fault = f_runway_add(&flows[day - scenario->start], schedule->income ? amount : -amount);
      }
    }

    from = through + 1;
  }

  return fault;
}

static FaustusFault f_runway_debt_add(const FaustusScenario *scenario, const FaustusRunwayDebt *debt, FaustusAmount *payments, FaustusAmount *flows) {
  FaustusFault fault;
  uint32       offset;

  if (debt->owed <= 0 || debt->term_count == 0u) {
    return FF_NONE;
  }

  nexus_memory_bytes_clear(payments, (uint_large)FAUSTUS_RUNWAY_DAYS * NEXUS_SIZEOF(*payments));
  fault = f_debt_required_payments(debt->terms, debt->term_count, debt->owed, scenario->start, scenario->paused_until, payments, FAUSTUS_RUNWAY_DAYS);

  for (offset = 0u; fault == FF_NONE && offset < FAUSTUS_RUNWAY_DAYS; offset++) {
    FaustusAmount amount = 0;

    if (payments[offset] == 0) {
      continue;
    }

    fault = f_runway_convert(scenario, debt->currency, payments[offset], &amount);

    if (fault == FF_NONE) {
      fault = f_runway_add(&flows[offset], debt->is_claim ? amount : -amount);
    }
  }

  return fault;
}

/* What of a period's amount falls on its first `days` of `length`, rounded down, so that the whole period comes to the amount. */
static FaustusAmount f_runway_spread(FaustusAmount amount, int64 days, int64 length) {
  NEXUS_PROGRAM_PRECONDITION_ALWAYS(length > 0, "faustus: a period without days");

  return (amount / length * days) + ((amount % length * days) / length);
}

FaustusFault faustus_runway_project(NexusDataArena *arena, const FaustusScenario *scenario, FaustusRunway *out_runway, FaustusRunwayStep *out_steps,
                                    uint32 capacity, uint32 *out_count) {
  FaustusAmount *flows    = (FaustusAmount *)nexus_data_arena_allocate(arena, (uint_large)FAUSTUS_RUNWAY_DAYS * NEXUS_SIZEOF(*flows));
  FaustusAmount *payments = (FaustusAmount *)nexus_data_arena_allocate(arena, (uint_large)FAUSTUS_RUNWAY_DAYS * NEXUS_SIZEOF(*payments));

  FaustusAmount spending = 0;
  FaustusAmount money    = scenario->money;
  FaustusAmount lowest   = 0;

  FaustusPeriod period = {0, -1};
  FaustusRunway runway = {FAUSTUS_DAY_NONE, 0, 0u};
  FaustusDay    target = scenario->start;
  FaustusFault  fault  = FF_NONE;
  NexusDateTime date;

  uint32 steps = 0u;
  uint32 offset;
  uint32 index;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(scenario->rules != NULL && scenario->rule_count > 0u, "faustus: a runway without budget periods");
  nexus_memory_bytes_clear(flows, (uint_large)FAUSTUS_RUNWAY_DAYS * NEXUS_SIZEOF(*flows));

  if (scenario->target_months > 0u) {
    if (!nexus_time_date_from_days(scenario->start, &date) || !nexus_time_date_add_months(date, scenario->target_months, &date)) {
      return FF_OVERFLOW;
    }

    target = nexus_time_date_to_days(date);
  }

  for (index = 0u; fault == FF_NONE && index < scenario->spending_count; index++) {
    const FaustusRunwayChoice *choice = f_runway_choice_find(scenario, scenario->spending[index].virtual_account);

    fault = f_runway_add(&spending, choice != NULL ? choice->amount : scenario->spending[index].amount);
  }

  for (index = 0u; fault == FF_NONE && index < scenario->commitment_count; index++) {
    fault = f_runway_commitment_add(scenario, &scenario->commitments[index], flows);
  }

  for (index = 0u; fault == FF_NONE && index < scenario->debt_count; index++) {
    fault = f_runway_debt_add(scenario, &scenario->debts[index], payments, flows);
  }

  for (index = 0u; fault == FF_NONE && index < scenario->amount_count; index++) {
    int64 at = scenario->amounts[index].day - scenario->start;

    if (at >= 0 && at < (int64)FAUSTUS_RUNWAY_DAYS) {
      fault = f_runway_add(&flows[at], scenario->amounts[index].amount);
    }
  }

  for (offset = 0u; fault == FF_NONE && offset < FAUSTUS_RUNWAY_DAYS; offset++) {
    FaustusDay day    = scenario->start + (FaustusDay)offset;
    int64      length = 0;
    int64      gone   = 0;

    if (day > period.last) {
      fault = faustus_period_containing(scenario->rules, scenario->rule_count, day, &period);

      if (fault != FF_NONE) {
        break;
      }
    }

    length = period.last - period.first + 1;
    gone   = day - period.first;
    fault  = f_runway_add(&money, flows[offset]);

    if (fault == FF_NONE) {
      fault = f_runway_add(&money, -(f_runway_spread(spending, gone + 1, length) - f_runway_spread(spending, gone, length)));
    }

    if (money < 0 && runway.end == FAUSTUS_DAY_NONE) {
      runway.end = day;
    }

    if (day < target && money < lowest) {
      lowest = money;
    }

    if (day == period.last && steps < capacity) {
      out_steps[steps].period.first = steps == 0u ? scenario->start : period.first;
      out_steps[steps].period.last  = period.last;
      out_steps[steps].left         = money;
      steps++;

      /* The one the money ran out in is the last. */
      capacity = runway.end == FAUSTUS_DAY_NONE ? capacity : steps;
    }

    /* Nothing more to find once it has run out, the target has passed and the graph is full. */
    if (runway.end != FAUSTUS_DAY_NONE && day >= target - 1 && steps >= capacity) {
      break;
    }
  }

  if (fault != FF_NONE) {
    return fault;
  }

  if (runway.end != FAUSTUS_DAY_NONE) {
    if (!nexus_time_date_from_days(scenario->start, &date)) {
      return FF_OVERFLOW;
    }

    for (;;) {
      NexusDateTime later;

      if (!nexus_time_date_add_months(date, runway.months + 1u, &later) || nexus_time_date_to_days(later) > runway.end) {
        break;
      }

      runway.months++;
    }
  }

  runway.gap  = -lowest;
  *out_runway = runway;

  if (out_count != NULL) {
    *out_count = steps;
  }

  return FF_NONE;
}

FaustusFault faustus_runway_history(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay first_day, FaustusDay today,
                                    FaustusPeriod *out_periods, uint32 capacity, uint32 *out_count) {
  FaustusPeriod current;
  FaustusPeriod period;
  NexusDateTime date;
  FaustusDay    earliest;
  uint32        count = 0u;
  uint32        index;
  FaustusFault  fault;

  *out_count = 0u;

  if (first_day == FAUSTUS_DAY_NONE) {
    return FF_NONE;
  }

  fault = faustus_period_containing(rules, rule_count, today, &current);

  if (fault != FF_NONE) {
    return fault;
  }

  if (!nexus_time_date_from_days(current.first, &date) || !nexus_time_date_add_months(date, -12, &date)) {
    return FF_OVERFLOW;
  }

  earliest = nexus_time_date_to_days(date);
  earliest = first_day > earliest ? first_day : earliest;

  for (period = current;;) {
    fault = faustus_period_containing(rules, rule_count, period.first - 1, &period);

    if (fault != FF_NONE) {
      return fault;
    }

    if (period.first < earliest) {
      break;
    }

    if (count < capacity) {
      out_periods[count] = period;
    }

    count++;
  }

  /* Found newest first. */
  for (index = 0u; index < (count < capacity ? count : capacity) / 2u; index++) {
    FaustusPeriod *other = &out_periods[(count < capacity ? count : capacity) - 1u - index];
    FaustusPeriod  swap  = out_periods[index];

    out_periods[index] = *other;
    *other             = swap;
  }

  *out_count = count;

  return FF_NONE;
}

FaustusFault faustus_runway_budgeted(const FaustusRules *rules, FaustusSpending *out_spending, uint32 capacity, uint32 *out_count) {
  const FaustusRhythm *budget = NULL;
  uint32               count  = 0u;
  uint32               index;

  *out_count = 0u;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(rules->period_count > 0u, "faustus: rules without budget periods");
  budget = &rules->periods[rules->period_count - 1u].rhythm;

  for (index = 0u; index < rules->bucket_count; index++) {
    const FaustusBucket *bucket = &rules->buckets[index];
    FaustusAmount        amount = bucket->amount;
    uint32               at;

    if (bucket->kind != FBK_FIXED) {
      continue;
    }

    /* A year's worth of an own period, spread over a year's budget periods. */
    if (bucket->own_period.every > 0u) {
      NexusInt128  up   = nexus_int128_from_int64(amount);
      NexusInt128  down = nexus_int128_from_int64(f_period_units_a_year(budget->unit) * (int64)bucket->own_period.every);
      boolean      is_exact;
      FaustusFault fault;

      is_exact = nexus_int128_multiply(up, nexus_int128_from_int64(f_period_units_a_year(bucket->own_period.unit)), &up) &&
                 nexus_int128_multiply(up, nexus_int128_from_int64((int64)budget->every), &up);

      if (!is_exact) {
        return FF_OVERFLOW;
      }

      fault = f_money_quotient_round(up, down, &amount);

      if (fault != FF_NONE) {
        return fault;
      }
    }

    for (at = 0u; at < count; at++) {
      if (nexus_uint128_compare(out_spending[at].virtual_account, bucket->virtual_account)) {
        break;
      }
    }

    if (at == count) {
      if (count == capacity) {
        return FF_CAPACITY;
      }

      out_spending[count].virtual_account = bucket->virtual_account;
      out_spending[count].amount          = 0;
      count++;
    }

    if (f_runway_add(&out_spending[at].amount, amount) != FF_NONE) {
      return FF_OVERFLOW;
    }
  }

  *out_count = count;

  return FF_NONE;
}
