#include <nexus.h>

#include "../faustus.h"
#include "f_benchmark.h"

NexusError *faustus_benchmark_projection_repeat(const uint32 *history, const FaustusStockData *stocks, uint16 stock_count, uint16 periods,
                                                uint32 *output, uint32 repetitions) {
  NexusError *error;
  uint32      i;

  NEXUS_PROGRAM_PRECONDITION(repetitions > 0, "%s", "repetitions must be positive");

  error = NEXUS_PROGRAM_ERROR_SUCCESS();

  for (i = 0; i < repetitions; i++) {
    error = faustus_projection_stock_forecast_average_change(history, stocks, stock_count, periods, output);

    if (error->code != NEXUS_PROGRAM_ERROR_SUCCESS()->code) {
      return error;
    }
  }

  return error;
}

NexusError *faustus_benchmark_projection_noop(const uint32 *history, const FaustusStockData *stocks, uint16 stock_count, uint16 periods,
                                              const uint32 *output) {
  (void)history;
  (void)stocks;
  (void)stock_count;
  (void)periods;
  (void)output;

  return NEXUS_PROGRAM_ERROR_SUCCESS();
}
