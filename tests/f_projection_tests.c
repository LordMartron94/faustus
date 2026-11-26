#include <nexus.h>
#include <blaze.h>

#include "../faustus.h"

#define FAUSTUS_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "%s", #condition)

int main(void) {
  const uint32     history[] = {111, 10, 20, 30, 999, 100, 80, 222};
  FaustusStockData stocks[]  = {{1, 3}, {5, 2}};
  uint32           output[10];

  NexusError *error;
  uint16      i;

  for (i = 0; i < 10; i++) {
    output[i] = 123456;
  }

  /* Unequal input offsets must not affect the densely packed output rows. */
  error = faustus_projection_stock_forecast(FPV_AVERAGE_CHANGE, history, stocks, 2, 4, &output[1]);

  FAUSTUS_CHECK(error->code == NEXUS_PROGRAM_ERROR_SUCCESS()->code);
  FAUSTUS_CHECK(output[0] == 123456 && output[9] == 123456);
  FAUSTUS_CHECK(output[1] == 40 && output[2] == 50 && output[3] == 60 && output[4] == 70);
  FAUSTUS_CHECK(output[5] == 60 && output[6] == 40 && output[7] == 20 && output[8] == 0);

  for (i = 0; i < 10; i++) {
    output[i] = 123456;
  }

  /* An invalid later stock must leave the whole batch untouched. */
  stocks[1].history_size = 0;
  error                  = faustus_projection_stock_forecast(FPV_AVERAGE_CHANGE, history, stocks, 2, 4, &output[1]);

  FAUSTUS_CHECK(error->code == GLOBAL_FAUSTUS_ERROR_PROJECTION_EMPTY_HISTORY);
  FAUSTUS_CHECK(error->message != NULL);
  FAUSTUS_CHECK(error->contained_error != NULL);
  FAUSTUS_CHECK(error->contained_error->code == GLOBAL_BLAZE_ERROR_PROJECTION_EMPTY_HISTORY);

  for (i = 0; i < 10; i++) {
    FAUSTUS_CHECK(output[i] == 123456);
  }

  stocks[1].history_size = 2;
  error                  = faustus_projection_stock_forecast(FPV_AVERAGE_CHANGE, history, stocks, 2, 0, output);

  FAUSTUS_CHECK(error->code == GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_PERIODS);
  FAUSTUS_CHECK(error->contained_error != NULL);
  FAUSTUS_CHECK(error->contained_error->code == GLOBAL_BLAZE_ERROR_PROJECTION_ZERO_PERIODS);

  error = faustus_projection_stock_forecast(FPV_AVERAGE_CHANGE, history, stocks, 0, 4, output);

  FAUSTUS_CHECK(error->code == GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_STOCKS);
  FAUSTUS_CHECK(error->contained_error != NULL);
  FAUSTUS_CHECK(error->contained_error->code == GLOBAL_BLAZE_ERROR_PROJECTION_ZERO_SERIES);

  error = faustus_projection_stock_forecast(FPV_COUNT, history, stocks, 2, 4, &output[1]);

  FAUSTUS_CHECK(error->code == GLOBAL_FAUSTUS_ERROR_PROJECTION_UNSUPPORTED_VARIANT);

  error = faustus_projection_stock_forecast((FaustusProjectionVariant)-1, history, stocks, 2, 4, &output[1]);

  FAUSTUS_CHECK(error->code == GLOBAL_FAUSTUS_ERROR_PROJECTION_UNSUPPORTED_VARIANT);

  for (i = 0; i < 10; i++) {
    FAUSTUS_CHECK(output[i] == 123456);
  }

  /* A successful call after failures must still forward the complete batch. */
  error = faustus_projection_stock_forecast(FPV_AVERAGE_CHANGE, history, stocks, 2, 4, &output[1]);

  FAUSTUS_CHECK(error->code == NEXUS_PROGRAM_ERROR_SUCCESS()->code);
  FAUSTUS_CHECK(output[1] == 40 && output[8] == 0);
  FAUSTUS_CHECK(output[0] == 123456 && output[9] == 123456);

  return 0;
}
