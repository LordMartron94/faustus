/*
The next bill of a schedule, from the bills before it.
*/
#include <nexus.h>

#include <faustus.h>

#define F_FORECAST_METHODS (FNM_TREND + 1)
#define F_FORECAST_SCORES  12u
#define F_FORECAST_SHORT   3u
#define F_FORECAST_LONG    6u
#define F_FORECAST_TREND   12u
#define F_FORECAST_SLOPES  (F_FORECAST_TREND * (F_FORECAST_TREND - 1u) / 2u)
/* The least common multiple of 1 to 11: every slope between two of twelve bills is a whole number of this part. */
#define F_FORECAST_PARTS 27720

/* Twice the middle of the values, which it sorts: whole even between two of them. */
static int64 f_forecast_middles(int64 *values, uint32 count) {
  uint32 index;

  NEXUS_PROGRAM_PRECONDITION(count > 0u, "a middle is of one value or more");

  for (index = 1u; index < count; index++) {
    int64  value = values[index];
    uint32 at;

    for (at = index; at > 0u && values[at - 1u] > value; at--) {
      values[at] = values[at - 1u];
    }

    values[at] = value;
  }

  return values[(count - 1u) / 2u] + values[count / 2u];
}

/* value / by, halves away from zero; `by` is even and above zero. */
static int64 f_forecast_divide(int64 value, int64 by) {
  int64 size    = value < 0 ? -value : value;
  int64 rounded = (size + (by / 2)) / by;

  return value < 0 ? -rounded : rounded;
}

/* The middle of the last `window` bills, or of all when there are fewer. */
static FaustusAmount f_forecast_middle(const FaustusAmount *bills, uint32 count, uint32 window) {
  int64  values[F_FORECAST_LONG];
  uint32 taken = count < window ? count : window;
  uint32 index;

  for (index = 0u; index < taken; index++) {
    values[index] = bills[count - taken + index];
  }

  return f_forecast_divide(f_forecast_middles(values, taken), 2);
}

/* The Theil-Sen line: the middle slope between any two bills, through the middle of what each leaves at the start. */
static FaustusAmount f_forecast_trend(const FaustusAmount *bills, uint32 count) {
  int64                slopes[F_FORECAST_SLOPES];
  int64                starts[F_FORECAST_TREND];
  uint32               taken = count < F_FORECAST_TREND ? count : F_FORECAST_TREND;
  const FaustusAmount *first = bills + (count - taken);
  uint32               found = 0u;
  uint32               earlier;
  uint32               later;

  int64 slope;
  int64 start;
  int64 next;

  for (earlier = 0u; earlier < taken; earlier++) {
    for (later = earlier + 1u; later < taken; later++) {
      slopes[found] = (first[later] - first[earlier]) * (F_FORECAST_PARTS / (int64)(later - earlier));
      found++;
    }
  }

  /* In halves of a part, then the starts in the same, so their middle is in quarters. */
  slope = f_forecast_middles(slopes, found);

  for (earlier = 0u; earlier < taken; earlier++) {
    starts[earlier] = (first[earlier] * F_FORECAST_PARTS * 2) - (slope * (int64)earlier);
  }

  start = f_forecast_middles(starts, taken);
  next  = f_forecast_divide((slope * (int64)taken * 2) + start, (int64)F_FORECAST_PARTS * 4);

  return next > 0 ? next : 1;
}

static FaustusAmount f_forecast_predict(const FaustusAmount *bills, uint32 count, FaustusNextMethod method) {
  switch (method) {
  case FNM_MEDIAN_THREE:
    return f_forecast_middle(bills, count, F_FORECAST_SHORT);
  case FNM_LAST:
    return bills[count - 1u];
  case FNM_MEDIAN_SIX:
    return f_forecast_middle(bills, count, F_FORECAST_LONG);
  case FNM_TREND:
    return f_forecast_trend(bills, count);
  default:
    NEXUS_PROGRAM_PANIC("unknown forecast method");
  }

  return 0;
}

boolean faustus_forecast_next(const FaustusAmount *bills, uint32 bill_count, FaustusNext *out_next) {
  int64 errors[F_FORECAST_METHODS][F_FORECAST_SCORES];
  int64 totals[F_FORECAST_METHODS] = {0};

  uint32 count  = bill_count < FAUSTUS_FORECAST_MOST ? bill_count : FAUSTUS_FORECAST_MOST;
  uint32 scored = 0u;
  uint32 chosen = FNM_MEDIAN_THREE;
  uint32 best   = FNM_MEDIAN_THREE;

  uint32 method;
  uint32 next;
  uint32 index;

  boolean is_clearly_better;

  if (count < FAUSTUS_FORECAST_LEAST) {
    return FALSE;
  }

  bills += bill_count - count;

  for (index = 0u; index < count; index++) {
    NEXUS_PROGRAM_PRECONDITION(bills[index] > 0, "a bill is above zero");

    if (bills[index] > FAUSTUS_FORECAST_AMOUNT_MOST) {
      return FALSE;
    }
  }

  /* Each of the latest bills, predicted from those before it alone. */
  next = count > FAUSTUS_FORECAST_LEAST + F_FORECAST_SCORES ? count - F_FORECAST_SCORES : FAUSTUS_FORECAST_LEAST;

  for (; next < count; next++) {
    for (method = 0u; method < F_FORECAST_METHODS; method++) {
      int64 off = f_forecast_predict(bills, next, (FaustusNextMethod)method) - bills[next];

      errors[method][scored] = off < 0 ? -off : off;
      totals[method] += errors[method][scored];
    }

    scored++;
  }

  for (method = 0u; method < F_FORECAST_METHODS; method++) {
    if (totals[method] < totals[best]) {
      best = method;
    }
  }

  is_clearly_better = scored >= F_FORECAST_LONG && totals[best] < totals[FNM_MEDIAN_THREE] && totals[best] * 10 <= totals[FNM_MEDIAN_THREE] * 9;

  if (is_clearly_better) {
    chosen = best;
  }

  out_next->amount        = f_forecast_predict(bills, count, (FaustusNextMethod)chosen);
  out_next->typical_error = scored == 0u ? 0 : f_forecast_divide(f_forecast_middles(errors[chosen], scored), 2);
  out_next->scored        = scored;
  out_next->method        = (FaustusNextMethod)chosen;

  return TRUE;
}
