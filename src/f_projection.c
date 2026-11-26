#include <nexus.h>
#include <blaze.h>

#include "../faustus.h"

NexusError *faustus_projection_stock_forecast(FaustusProjectionVariant variant, const uint32 *stock_history, const FaustusStockData *stocks,
                                              uint16 stock_count, uint16 required_projection, uint32 *out_stock_projection) {
  NexusError *error;

  NEXUS_PROGRAM_PRECONDITION(stock_history != NULL, "stock_history must not be NULL");
  NEXUS_PROGRAM_PRECONDITION(stocks != NULL, "stocks must not be NULL");
  NEXUS_PROGRAM_PRECONDITION(out_stock_projection != NULL, "out_stock_projection must not be NULL");

  switch (variant) {
  case FPV_AVERAGE_CHANGE:
    error = blaze_projection_extrapolate_u32(BPV_AVERAGE_CHANGE, stock_history, stocks, stock_count, required_projection, out_stock_projection);
    break;

  case FPV_COUNT:
  default:
    return NEXUS_PROGRAM_ERROR_FAILURE(GLOBAL_FAUSTUS_ERROR_PROJECTION_UNSUPPORTED_VARIANT, "unsupported stock projection variant %d", (int)variant);
  }

  if (error->code == NEXUS_PROGRAM_ERROR_SUCCESS()->code) {
    return error;
  }

  if (error->code == GLOBAL_BLAZE_ERROR_PROJECTION_ZERO_SERIES) {
    return NEXUS_PROGRAM_ERRORS_WRAP(error, GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_STOCKS, "%s", "stock_count must be positive");
  }

  if (error->code == GLOBAL_BLAZE_ERROR_PROJECTION_ZERO_PERIODS) {
    return NEXUS_PROGRAM_ERRORS_WRAP(error, GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_PERIODS, "%s", "required_projection must be positive");
  }

  if (error->code == GLOBAL_BLAZE_ERROR_PROJECTION_EMPTY_HISTORY) {
    return NEXUS_PROGRAM_ERRORS_WRAP(error, GLOBAL_FAUSTUS_ERROR_PROJECTION_EMPTY_HISTORY, "stock projection: %s", error->message);
  }

  if (error->code == GLOBAL_BLAZE_ERROR_PROJECTION_OUTPUT_TOO_LARGE) {
    return NEXUS_PROGRAM_ERRORS_WRAP(error, GLOBAL_FAUSTUS_ERROR_PROJECTION_OUTPUT_TOO_LARGE, "%s", "stock projection exceeds the addressable size");
  }

  return error;
}
