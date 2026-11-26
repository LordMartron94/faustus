#pragma once

#include <nexus.h>

#include "../faustus.h"

/*
Summary: repeats the projection in C, amortizing a single Python ABI crossing.
Ownership: caller owns all buffers, with the same capacities as the projection API.
Errors: returns the first projection error; zero repetitions are a programmer error.
Thread-safety: serialize with other Nexus error-pool users when failures are possible.
*/
extern NexusError *faustus_benchmark_projection_repeat(FaustusProjectionVariant variant, const uint32 *history, const FaustusStockData *stocks,
                                                       uint16 stock_count, uint16 periods, uint32 *output, uint32 repetitions);

/*
Summary: measures ABI argument conversion with the projection's exact signature.
Description: performs no projection and leaves all arguments untouched.
Ownership: all buffers remain borrowed and are not read or written.
*/
extern NexusError *faustus_benchmark_projection_noop(FaustusProjectionVariant variant, const uint32 *history, const FaustusStockData *stocks,
                                                     uint16 stock_count, uint16 periods, const uint32 *output);
