#include <nexus.h>
#include <blaze.h>

#include "../faustus.h"

NexusError *faustus_projection_stock_forecast_average_change(const uint32 *stock_history, const FaustusStockData *stocks, uint16 stock_count,
                                                             uint16 required_projection, uint32 *out_stock_projection) {
  uint16 i;
  uint16 j;

  NEXUS_PROGRAM_PRECONDITION(stock_history != NULL, "stock_history must not be NULL");
  NEXUS_PROGRAM_PRECONDITION(stocks != NULL, "stocks must not be NULL");
  NEXUS_PROGRAM_PRECONDITION(out_stock_projection != NULL, "out_stock_projection must not be NULL");

  if (stock_count == 0) {
    return NEXUS_PROGRAM_ERROR_FAILURE(GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_STOCKS, "%s", "stock_count must be positive");
  }

  if (required_projection == 0) {
    return NEXUS_PROGRAM_ERROR_FAILURE(GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_PERIODS, "%s", "required_projection must be positive");
  }

  /* Validate the entire batch before writing any output. */
  for (i = 0; i < stock_count; i++) {
    if (stocks[i].stock_history_size == 0) {
      return NEXUS_PROGRAM_ERROR_FAILURE(GLOBAL_FAUSTUS_ERROR_PROJECTION_EMPTY_HISTORY, "stock %u has an empty history", (unsigned int)i);
    }
  }

  for (i = 0; i < stock_count; i++) {
    const uint32 *history      = &stock_history[stocks[i].stock_history_start_offset];
    uint32       *projection   = &out_stock_projection[(size_t)i * required_projection];
    uint32        history_size = stocks[i].stock_history_size;

    real64 average_change;
    real64 last_inventory = (real64)history[history_size - 1];

    if (history_size == 1) {
      average_change = 0;
    } else {
      average_change = (last_inventory - (real64)history[0]) / (history_size - 1);
    }

    for (j = 0; j < required_projection; j++) {
      real64 projected_value = last_inventory + (average_change * (j + 1));

      /* Clamp while still floating point; an out-of-range cast is undefined. */
      projected_value = blaze_numerics_clampf64(projected_value, 0.0, (real64)UINT32_MAX_VAL);
      projection[j]   = (uint32)blaze_numerics_roundf64(projected_value);
    }
  }

  return NEXUS_PROGRAM_ERROR_SUCCESS();
}
