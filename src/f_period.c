/*
Budget periods and what else repeats. A rhythm's occurrences are numbered from
its start, number 0, in both directions, and each is counted from the start, so
a month end clamped once does not drift.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

#define FAUSTUS_WEEK_DAYS    7
#define FAUSTUS_YEAR_MONTHS  12
#define FAUSTUS_YEAR_WEEKS   52
#define FAUSTUS_YEAR_QUARTER 4

/*
A change of the budget period: the period open then runs from `first` to the day
before `cut`, and the rhythm starts periods from `cut` on.
*/
typedef struct FaustusPeriodChange {
  const FaustusRhythm *rhythm;
  FaustusDay           first;
  FaustusDay           cut;
} FaustusPeriodChange;

static boolean f_period_is_date(FaustusDay day, NexusDateTime *out_date) {
  return nexus_time_date_from_days(day, out_date);
}

/* The days between occurrences of a rhythm of days or weeks, 0 for one of months. */
static int64 f_period_step_days(const FaustusRhythm *rhythm) {
  if (rhythm->unit == FRU_DAYS) {
    return (int64)rhythm->every;
  }

  return rhythm->unit == FRU_WEEKS ? (int64)rhythm->every * FAUSTUS_WEEK_DAYS : 0;
}

static int64 f_period_step_months(const FaustusRhythm *rhythm) {
  return rhythm->unit == FRU_YEARS ? (int64)rhythm->every * FAUSTUS_YEAR_MONTHS : (int64)rhythm->every;
}

/* The quotient rounded down, the divisor above zero. */
static int64 f_period_divide_down(int64 dividend, int64 divisor) {
  return (dividend / divisor) - (dividend % divisor < 0 ? 1 : 0);
}

boolean f_period_occurrence(const FaustusRhythm *rhythm, int64 number, FaustusDay *out_day) {
  int64         step = f_period_step_days(rhythm);
  NexusDateTime start;
  NexusDateTime date;

  if (!f_period_is_date(rhythm->start, &start)) {
    return FALSE;
  }

  if (step != 0) {
    if (!f_period_is_date(rhythm->start + (number * step), &date)) {
      return FALSE;
    }
  } else {
    if (!nexus_time_date_add_months(start, number * f_period_step_months(rhythm), &date)) {
      return FALSE;
    }

    if (rhythm->unit == FRU_MONTH_END) {
      date.day = (uint8)nexus_time_month_days(date.year, date.month);
    }
  }

  *out_day = nexus_time_date_to_days(date);

  return TRUE;
}

boolean f_period_number(const FaustusRhythm *rhythm, FaustusDay day, int64 *out_number) {
  int64         step = f_period_step_days(rhythm);
  int64         months;
  int64         number;
  FaustusDay    found;
  NexusDateTime start;
  NexusDateTime date;

  if (!f_period_is_date(rhythm->start, &start) || !f_period_is_date(day, &date)) {
    return FALSE;
  }

  if (step != 0) {
    *out_number = f_period_divide_down(day - rhythm->start, step);

    return TRUE;
  }

  months = (((int64)date.year - start.year) * FAUSTUS_YEAR_MONTHS) + date.month - start.month;
  number = f_period_divide_down(months, f_period_step_months(rhythm));

  if (!f_period_occurrence(rhythm, number, &found)) {
    return FALSE;
  }

  *out_number = found > day ? number - 1 : number;

  return TRUE;
}

/* The stretch from one occurrence to the day before the next, which holds `day`. */
static boolean f_period_around(const FaustusRhythm *rhythm, FaustusDay day, FaustusPeriod *out_period) {
  int64      number;
  FaustusDay first;
  FaustusDay next;

  if (!f_period_number(rhythm, day, &number) || !f_period_occurrence(rhythm, number, &first) || !f_period_occurrence(rhythm, number + 1, &next)) {
    return FALSE;
  }

  out_period->first = first;
  out_period->last  = next - 1;

  return TRUE;
}

/* The change a later rule makes to what was in force until then. */
static boolean f_period_change_make(const FaustusPeriodChange *before, const FaustusPeriodRule *rule, FaustusPeriodChange *out_change) {
  FaustusDay    first = before->first;
  FaustusDay    lowest;
  FaustusDay    cut;
  FaustusPeriod open;
  int64         number;

  if (rule->from >= before->cut) {
    if (!f_period_around(before->rhythm, rule->from, &open)) {
      return FALSE;
    }

    first = open.first;
  }

  lowest = rule->from > first ? rule->from : first + 1;

  if (!f_period_number(&rule->rhythm, lowest - 1, &number) || !f_period_occurrence(&rule->rhythm, number + 1, &cut)) {
    return FALSE;
  }

  out_change->rhythm = &rule->rhythm;
  out_change->first  = first;
  out_change->cut    = cut;

  return TRUE;
}

FaustusFault faustus_period_containing(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay day, FaustusPeriod *out_period) {
  FaustusPeriodChange in_force;
  FaustusPeriodChange changed;
  NexusDateTime       date;
  uint32              index;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(rule_count > 0u, "faustus: no period rule");

  for (index = 0u; index < rule_count; index++) {
    const FaustusRhythm *rhythm = &rules[index].rhythm;

    if (rhythm->every == 0u || (rhythm->unit != FRU_WEEKS && rhythm->unit != FRU_MONTHS) || !f_period_is_date(rhythm->start, &date)) {
      return FF_RHYTHM_INVALID;
    }
  }

  if (!f_period_is_date(day, &date)) {
    return FF_OVERFLOW;
  }

  in_force.rhythm = &rules[0].rhythm;
  in_force.first  = INT64_MIN_VAL;
  in_force.cut    = INT64_MIN_VAL;

  for (index = 1u; index < rule_count; index++) {
    if (!f_period_change_make(&in_force, &rules[index], &changed)) {
      return FF_OVERFLOW;
    }

    /* The day is before the period this change stretches, and so before every later one's. */
    if (day < changed.first) {
      break;
    }

    in_force = changed;
  }

  if (day < in_force.cut) {
    out_period->first = in_force.first;
    out_period->last  = in_force.cut - 1;

    return FF_NONE;
  }

  return f_period_around(in_force.rhythm, day, out_period) ? FF_NONE : FF_OVERFLOW;
}

uint32 faustus_period_starts(const FaustusRhythm *rhythm, FaustusPeriod stretch) {
  FaustusDay lowest = stretch.first > rhythm->start ? stretch.first : rhythm->start;
  int64      before = 0;
  int64      last   = 0;
  boolean    is_counted;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(rhythm->unit < FRU_COUNT, "faustus: not a unit of a rhythm");

  if (rhythm->every == 0u || lowest > stretch.last) {
    return 0u;
  }

  is_counted = f_period_number(rhythm, lowest - 1, &before) && f_period_number(rhythm, stretch.last, &last);
  NEXUS_PROGRAM_PRECONDITION_ALWAYS(is_counted, "faustus: a stretch outside the calendar");

  return (uint32)(last - before);
}

FaustusFault faustus_period_year(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay from, FaustusPeriod *out_periods, uint32 capacity,
                                 uint32 *out_count) {
  FaustusPeriod period;
  FaustusFault  fault;
  NexusDateTime date;
  NexusDateTime after;
  FaustusDay    end;
  uint32        count = 0u;

  if (!f_period_is_date(from, &date) || !nexus_time_date_add_months(date, FAUSTUS_YEAR_MONTHS, &after)) {
    return FF_OVERFLOW;
  }

  end   = nexus_time_date_to_days(after);
  fault = faustus_period_containing(rules, rule_count, from, &period);

  if (fault == FF_NONE && period.first < from) {
    fault = faustus_period_containing(rules, rule_count, period.last + 1, &period);
  }

  for (;;) {
    if (fault != FF_NONE) {
      return fault;
    }

    if (period.first >= end) {
      break;
    }

    if (count < capacity) {
      out_periods[count] = period;
    }

    count++;
    fault = faustus_period_containing(rules, rule_count, period.last + 1, &period);
  }

  *out_count = count;

  return count > capacity ? FF_CAPACITY : FF_NONE;
}

FaustusFault faustus_period_view_amount(FaustusAmount amount, const FaustusRhythm *from, FaustusView view, FaustusAmount *out_amount) {
  /* How many of each unit and view a year has: a week is 12/52 of a month. */
  static const int64 units_a_year[] = {
      (int64)FAUSTUS_YEAR_WEEKS * FAUSTUS_WEEK_DAYS, FAUSTUS_YEAR_WEEKS, FAUSTUS_YEAR_MONTHS, 1, FAUSTUS_YEAR_MONTHS,
  };
  static const int64 views_a_year[] = {FAUSTUS_YEAR_WEEKS, FAUSTUS_YEAR_MONTHS, FAUSTUS_YEAR_QUARTER, 1};
  NexusInt128        scaled         = nexus_int128_from_int64(0);
  boolean            is_exact;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(view < FV_COUNT, "faustus: not a view");

  if (from->every == 0u || from->unit >= FRU_COUNT) {
    return FF_RHYTHM_INVALID;
  }

  /* The product of two 64-bit numbers fits 128 bits. */
  is_exact = nexus_int128_multiply(nexus_int128_from_int64(amount), nexus_int128_from_int64(units_a_year[from->unit]), &scaled);
  NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: a product of 64 bits left 128");

  return f_money_quotient_round(scaled, nexus_int128_from_int64((int64)from->every * views_a_year[view]), out_amount);
}

/* A budget of a century of weeks would be further than anyone plans. */
#define FAUSTUS_PERIODS_MOST 1200u

FaustusFault faustus_period_until(const FaustusPeriodRule *rules, uint32 rule_count, FaustusPeriod period, FaustusDay day, uint32 *out_count) {
  FaustusFault fault = FF_NONE;
  uint32       count;

  for (count = 1u; fault == FF_NONE && day > period.last; count++) {
    if (count >= FAUSTUS_PERIODS_MOST) {
      return FF_OVERFLOW;
    }

    fault = faustus_period_containing(rules, rule_count, period.last + 1, &period);
  }

  *out_count = count;

  return fault;
}
