#pragma once

#include <nexus.h>

#include <faustus.h>

/*
Summary: scaled divided by down, above zero, rounded half away from zero.
Returns: FF_NONE, or FF_OVERFLOW when it does not fit 64 bits.
*/
extern FaustusFault f_money_quotient_round(NexusInt128 scaled, NexusInt128 down, FaustusAmount *out_amount);

/* Summary: the day of occurrence `number` of a rhythm, 0 the one of its start; FALSE outside the calendar. */
extern boolean f_period_occurrence(const FaustusRhythm *rhythm, int64 number, FaustusDay *out_day);

/* Summary: the number of the last occurrence on or before a day; FALSE outside the calendar. */
extern boolean f_period_number(const FaustusRhythm *rhythm, FaustusDay day, int64 *out_number);
