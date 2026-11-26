#pragma once

/*
Faustus implementation by Mr. Hoorn

Blazingly fast financial engine.
*/

#include <nexus.h>
#include <blaze.h>

/*
Summary: stock forecast variants supported by Faustus.
Values: FPV_AVERAGE_CHANGE uses mean consecutive change; FPV_COUNT is a sentinel.
*/
typedef enum FaustusProjectionVariant {
  FPV_AVERAGE_CHANGE = 0,

  FPV_COUNT
} FaustusProjectionVariant;

/*
Summary: Faustus's FAUS library identifier for Nexus error codes.
*/
#define FAUSTUS_ERROR_LIBRARY_IDENTIFIER NEXUS_PROGRAM_ERROR_LIBRARY_IDENTIFIER_CREATE((uint32)'F', (uint32)'A', (uint32)'U', (uint32)'S')

/*
Summary: the PROJ facility for Faustus projection errors.
*/
#define FAUSTUS_ERROR_PROJECTION_FACILITY NEXUS_PROGRAM_ERROR_FACILITY_IDENTIFIER_CREATE((uint32)'P', (uint32)'R', (uint32)'O', (uint32)'J')

/*
Summary: categories of Faustus projection failures.
*/
typedef enum FaustusProjectionErrorCategory {
  FPEC_INPUT,

  FPEC_COUNT
} FaustusProjectionErrorCategory;

/*
Summary: recoverable input errors returned by Faustus projections.
*/
#define FAUSTUS_PROJECTION_ERROR_LIST(X, library, facility)                                                                                          \
  X(FAUSTUS_ERROR_PROJECTION_EMPTY_HISTORY, (uint32)FPEC_INPUT, 1u, library, facility)                                                               \
  X(FAUSTUS_ERROR_PROJECTION_ZERO_STOCKS, (uint32)FPEC_INPUT, 2u, library, facility)                                                                 \
  X(FAUSTUS_ERROR_PROJECTION_ZERO_PERIODS, (uint32)FPEC_INPUT, 3u, library, facility)                                                                \
  X(FAUSTUS_ERROR_PROJECTION_UNSUPPORTED_VARIANT, (uint32)FPEC_INPUT, 4u, library, facility)                                                         \
  X(FAUSTUS_ERROR_PROJECTION_OUTPUT_TOO_LARGE, (uint32)FPEC_INPUT, 5u, library, facility)

NEXUS_ERROR_FACILITY_DEFINE(FaustusProjectionError, FAUSTUS_ERROR_LIBRARY_IDENTIFIER, FAUSTUS_ERROR_PROJECTION_FACILITY,
                            FAUSTUS_PROJECTION_ERROR_LIST)

/*
Summary: a stock's range in the shared numeric series layout.
Description:
  history_start_offset and history_size describe its flat history range.
  The array index identifies the stock. Sharing Blaze's value type permits
  forwarding an entire batch without copying or incompatible struct casts.
Ownership: a plain value owned by the caller; retains no pointers.
*/
typedef BProjectionSeries FaustusStockData;

/*
Summary: forecasts a batch of stocks with the selected projection variant.
Description:
  FPV_AVERAGE_CHANGE uses drift = (last - first) / (size - 1).
  One sample gives zero drift. Each future value is last + drift * step,
  rounded to the nearest integer with halfway cases away from zero, then
  saturated to the uint32 range. Sample intervals are chosen by the caller.
  Blaze processes the complete batch through its generic numeric interface.
Params:
  stock_history  borrowed flat history buffer; each stock's range must fit
  stocks  borrowed array of stock_count ranges; each history must be nonempty
  required_projection  number of future samples per stock, at least one
  out_stock_projection  writable stock_count * required_projection elements;
    row i starts at i * required_projection, independent of history offsets
Ownership: all buffers remain caller-owned and must not overlap.
Errors:
  NULL buffers are programmer errors (asserts in developer mode).
  Returns GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_STOCKS for zero stocks,
  GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_PERIODS for zero projection length,
  GLOBAL_FAUSTUS_ERROR_PROJECTION_EMPTY_HISTORY for an empty history,
  GLOBAL_FAUSTUS_ERROR_PROJECTION_UNSUPPORTED_VARIANT for an unknown variant,
  or GLOBAL_FAUSTUS_ERROR_PROJECTION_OUTPUT_TOO_LARGE if output bytes exceed
  size_t. Translated errors retain their Blaze cause. Validation failures
  leave the output untouched.
Thread-safety:
  Valid calls are independent for disjoint outputs. Serialize failures with
  other users of Nexus's shared error pool.
See: adr/0001-blaze-owned-batched-projection
*/
extern NexusError *faustus_projection_stock_forecast(FaustusProjectionVariant variant, const uint32 *stock_history, const FaustusStockData *stocks,
                                                     uint16 stock_count, uint16 required_projection, uint32 *out_stock_projection);
