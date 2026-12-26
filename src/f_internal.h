#pragma once

#include <nexus.h>

#include <faustus.h>

/*
Summary: scaled divided by down, above zero, rounded half away from zero.
Returns: FF_NONE, or FF_OVERFLOW when it does not fit 64 bits.
*/
extern FaustusFault f_money_quotient_round(NexusInt128 scaled, NexusInt128 down, FaustusAmount *out_amount);
