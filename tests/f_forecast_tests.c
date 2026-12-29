/*
The forecast of the next bill: flat, trend, spike, step and too short.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

static void f_test_flat(void) {
  const FaustusAmount bills[] = {10200, 10200, 10200, 10200, 10200, 10200, 10200, 10200, 10200, 10200};
  FaustusNext         next    = {0, 0, 0u, FNM_TREND};
  boolean             is_made = faustus_forecast_next(bills, 10u, &next);

  F_CHECK(is_made && next.amount == 10200 && next.typical_error == 0);
  F_CHECK(next.scored == 7u && next.method == FNM_MEDIAN_THREE);
}

static void f_test_trend(void) {
  const FaustusAmount bills[] = {1000, 1100, 1200, 1300, 1400, 1500, 1600, 1700, 1800, 1900, 2000, 2100, 2200, 2300, 2400, 2500};
  FaustusNext         next    = {0, 0, 0u, FNM_LAST};

  F_CHECK(faustus_forecast_next(bills, 16u, &next));
  F_CHECK(next.method == FNM_TREND && next.amount == 2600 && next.typical_error == 0 && next.scored == 12u);

  /* Five tries are too few to leave the middle of the last three. */
  F_CHECK(faustus_forecast_next(bills, 8u, &next));
  F_CHECK(next.method == FNM_MEDIAN_THREE && next.amount == 1600 && next.scored == 5u && next.typical_error == 200);
}

static void f_test_spike(void) {
  const FaustusAmount bills[] = {5000, 5000, 5000, 5000, 5000, 5000, 5000, 5000, 5000, 19000};
  FaustusNext         next    = {0, 0, 0u, FNM_LAST};

  F_CHECK(faustus_forecast_next(bills, 10u, &next));
  F_CHECK(next.method == FNM_MEDIAN_THREE && next.amount == 5000);
}

static void f_test_step(void) {
  const FaustusAmount bills[] = {1000, 1000, 1000, 1000, 1000, 1000, 2000, 2000, 2000, 2000, 2000, 2000, 2000};
  FaustusNext         next    = {0, 0, 0u, FNM_TREND};

  F_CHECK(faustus_forecast_next(bills, 13u, &next));
  F_CHECK(next.amount == 2000);
}

static void f_test_short(void) {
  const FaustusAmount bills[] = {13000, 9000, 9001};
  const FaustusAmount large[] = {1, 1, FAUSTUS_FORECAST_AMOUNT_MOST + 1};
  FaustusNext         next    = {7, 7, 7u, FNM_LAST};

  F_CHECK(!faustus_forecast_next(bills, 0u, &next));
  F_CHECK(!faustus_forecast_next(bills, 2u, &next));
  F_CHECK(!faustus_forecast_next(large, 3u, &next));
  F_CHECK(next.amount == 7 && next.method == FNM_LAST);

  F_CHECK(faustus_forecast_next(bills, 3u, &next));
  F_CHECK(next.amount == 9001 && next.scored == 0u && next.typical_error == 0 && next.method == FNM_MEDIAN_THREE);
}

int main(void) {
  f_test_flat();
  f_test_trend();
  f_test_spike();
  f_test_step();
  f_test_short();

  return 0;
}
