#pragma once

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
Summary: public alias retaining BProjectionSeries's type identity.
*/
typedef BProjectionSeries FaustusStockData;

/*
Summary: forecast stock_count histories into densely packed output rows.
Description:
  FPV_AVERAGE_CHANGE uses mean consecutive change. One observation gives a
  flat forecast. Integer ties round away from zero and saturate to uint32.
  Every stock range must fit stock_history. Input and output must not overlap.
  Validation failure leaves the entire output unchanged.
Params:
  stock_history  borrowed chronological uint32 observations; non-null
  stocks  borrowed array of at least stock_count descriptors; non-null
  out_stock_projection  caller-owned writable stock_count * required_projection
    elements, arranged as one consecutive row per stock; non-null
Returns:
  A borrowed NexusError. Compare its code to the Nexus success sentinel.
  Copy failure details before resetting the Nexus error pool. Coordinate pool
  resets and access to shared buffers with other callers.
Ownership:
  All buffers remain caller-owned. No pointer is retained after return.
*/
extern NexusError *faustus_projection_stock_forecast(FaustusProjectionVariant variant, const uint32 *stock_history, const FaustusStockData *stocks,
                                                     uint16 stock_count, uint16 required_projection, uint32 *out_stock_projection);
