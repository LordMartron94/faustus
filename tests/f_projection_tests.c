#include <nexus.h>

#include <stdio.h>
#include <stdlib.h>

#include "../faustus.h"

#define FAUSTUS_CHECK(condition) f_projection_test_check((boolean)(condition), #condition, __LINE__)

static void f_projection_test_check(boolean condition, const char *expression, int line) {
  if (!condition) {
    (void)fprintf(stderr, "Faustus projection test failed at line %d: %s\n", line, expression);
    exit(1);
  }
}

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
  error = faustus_projection_stock_forecast_average_change(history, stocks, 2, 4, &output[1]);

  FAUSTUS_CHECK(error->code == NEXUS_PROGRAM_ERROR_SUCCESS()->code);
  FAUSTUS_CHECK(output[0] == 123456 && output[9] == 123456);
  FAUSTUS_CHECK(output[1] == 40 && output[2] == 50 && output[3] == 60 && output[4] == 70);
  FAUSTUS_CHECK(output[5] == 60 && output[6] == 40 && output[7] == 20 && output[8] == 0);

  for (i = 0; i < 10; i++) {
    output[i] = 123456;
  }

  /* An invalid later stock must leave the whole batch untouched. */
  stocks[1].stock_history_size = 0;
  error                        = faustus_projection_stock_forecast_average_change(history, stocks, 2, 4, &output[1]);

  FAUSTUS_CHECK(error->code == GLOBAL_FAUSTUS_ERROR_PROJECTION_EMPTY_HISTORY);
  FAUSTUS_CHECK(error->message != NULL);

  for (i = 0; i < 10; i++) {
    FAUSTUS_CHECK(output[i] == 123456);
  }

  stocks[1].stock_history_size = 2;
  error                        = faustus_projection_stock_forecast_average_change(history, stocks, 2, 0, output);

  FAUSTUS_CHECK(error->code == GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_PERIODS);

  error = faustus_projection_stock_forecast_average_change(history, stocks, 0, 4, output);

  FAUSTUS_CHECK(error->code == GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_STOCKS);

  return 0;
}
