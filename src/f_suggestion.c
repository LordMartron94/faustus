/*
What is suggested to the owner; nothing is changed by itself.
*/
#include <nexus.h>

#include <faustus.h>

/* As many periods as faustus_period_until counts. */
#define FAUSTUS_SUGGESTION_PERIODS 1200

FaustusAmount faustus_suggestion_buffer_size(FaustusAmount monthly_income, FaustusAmount worst_year_unexpected) {
  if (monthly_income <= 0) {
    return 0;
  }

  return worst_year_unexpected > monthly_income ? worst_year_unexpected : monthly_income;
}

FaustusFault faustus_suggestion_buffer_fill(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay today, FaustusAmount lacking,
                                            FaustusAmount each, uint32 *out_periods, FaustusDay *out_by) {
  FaustusPeriod period;
  FaustusDay    day = today;
  FaustusDay    by  = FAUSTUS_DAY_NONE;
  FaustusAmount periods;
  FaustusAmount index;
  FaustusFault  fault;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(each > 0, "faustus: what is added per period is above zero");

  periods = lacking > 0 ? ((lacking - 1) / each) + 1 : 0;

  if (periods > FAUSTUS_SUGGESTION_PERIODS) {
    return FF_OVERFLOW;
  }

  for (index = 0; index < periods; index++) {
    fault = faustus_period_containing(rules, rule_count, day, &period);

    if (fault != FF_NONE) {
      return fault;
    }

    by  = period.last;
    day = period.last + 1;
  }

  *out_periods = (uint32)periods;
  *out_by      = by;

  return FF_NONE;
}
