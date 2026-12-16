/*
Summary: generated Pactum interface; edit the source and backend configuration.
Layer: native interface above its declared provider libraries.
See: the source .pactum and .janus files.
*/
#pragma once

#include <blaze.h>
#include <nexus.h>

/*
Summary: stock forecast variants supported by Faustus.
Values: FPV_AVERAGE_CHANGE uses mean consecutive change; FPV_COUNT is a
sentinel.
*/
typedef enum FaustusProjectionVariant {
  FPV_AVERAGE_CHANGE = 0,

  FPV_COUNT
} FaustusProjectionVariant;

/*
Summary: Faustus's FAUS library identifier for Nexus error codes.
*/
#define FAUSTUS_ERROR_LIBRARY_IDENTIFIER                                       \
  NEXUS_PROGRAM_ERROR_LIBRARY_IDENTIFIER_CREATE((uint32)'F', (uint32)'A',      \
                                                (uint32)'U', (uint32)'S')

/*
Summary: the PROJ facility for Faustus projection errors.
*/
#define FAUSTUS_ERROR_PROJECTION_FACILITY                                      \
  NEXUS_PROGRAM_ERROR_FACILITY_IDENTIFIER_CREATE((uint32)'P', (uint32)'R',     \
                                                 (uint32)'O', (uint32)'J')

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
#define FAUSTUS_PROJECTION_ERROR_LIST(X, library, facility)                    \
  X(FAUSTUS_ERROR_PROJECTION_EMPTY_HISTORY, (uint32)FPEC_INPUT, 1u, library,   \
    facility)                                                                  \
  X(FAUSTUS_ERROR_PROJECTION_ZERO_STOCKS, (uint32)FPEC_INPUT, 2u, library,     \
    facility)                                                                  \
  X(FAUSTUS_ERROR_PROJECTION_ZERO_PERIODS, (uint32)FPEC_INPUT, 3u, library,    \
    facility)                                                                  \
  X(FAUSTUS_ERROR_PROJECTION_UNSUPPORTED_VARIANT, (uint32)FPEC_INPUT, 4u,      \
    library, facility)                                                         \
  X(FAUSTUS_ERROR_PROJECTION_OUTPUT_TOO_LARGE, (uint32)FPEC_INPUT, 5u,         \
    library, facility)

NEXUS_ERROR_FACILITY_DEFINE(FaustusProjectionError,
                            FAUSTUS_ERROR_LIBRARY_IDENTIFIER,
                            FAUSTUS_ERROR_PROJECTION_FACILITY,
                            FAUSTUS_PROJECTION_ERROR_LIST)

/*
Summary: public alias retaining BProjectionSeries's type identity.
*/
typedef BProjectionSeries FaustusStockData;

/*
Summary: generated Pactum operation.
Description:

    Forecasts stock_count series into consecutive rows of required_projection
values. Variant 0 uses average consecutive change. One observation gives a flat
forecast. Rounds integer ties away from zero and saturates to the uint32 range.
    Each stock's history_start_offset/history_size range must fit stock_history
and have at least one observation. Input and output buffers must not overlap.
    Returns a borrowed NexusError; compare its code to the Nexus success
sentinel. Failure leaves output unchanged. Copy failure diagnostics before
another call can reuse the error pool. Valid calls with disjoint outputs are
independent; serialize calls that can fail. Params: stock_history  borrowed for
this call; non-null; read-only access stocks  borrowed for this call; non-null;
read-only access contiguous buffer of at least stock_count elements
  out_stock_projection  borrowed for this call; non-null; mutable access
    contiguous buffer of at least stock_count*required_projection elements

Returns: borrowed, non-null result; mutable access.
  Lifetime: static.
Ownership: input transfers occur on invocation, regardless of success;
  borrowed input pointers are call-scoped. Owned results transfer on success.
Errors: follow the contract above and the native implementation's error channel.
*/
extern NexusError *faustus_projection_stock_forecast(
    FaustusProjectionVariant variant, const uint32 *stock_history,
    const BProjectionSeries *stocks, uint16 stock_count,
    uint16 required_projection, uint32 *out_stock_projection);

#if !defined(__GNUC__) && !defined(__clang__)
#error Janus ABI checks require GCC or Clang type compatibility intrinsics
#endif

typedef char
    JanusAbi15292951423333389529Check0[(NEXUS_SIZEOF(uint16) * 8u == 16u) ? 1
                                                                          : -1];
typedef char
    JanusAbi15292951423333389529Check1[(__builtin_classify_type((uint16)0) ==
                                            1 &&
                                        (((uint16)-1 < (uint16)0) == 0))
                                           ? 1
                                           : -1];
typedef char
    JanusAbi15292951423333389529Check2[(NEXUS_SIZEOF(uint32) * 8u == 32u) ? 1
                                                                          : -1];
typedef char
    JanusAbi15292951423333389529Check3[(__builtin_classify_type((uint32)0) ==
                                            1 &&
                                        (((uint32)-1 < (uint32)0) == 0))
                                           ? 1
                                           : -1];
typedef char
    JanusAbi15292951423333389529Check4[(NEXUS_SIZEOF(uint64) * 8u == 64u) ? 1
                                                                          : -1];
typedef char
    JanusAbi15292951423333389529Check5[(__builtin_classify_type((uint64)0) ==
                                            1 &&
                                        (((uint64)-1 < (uint64)0) == 0))
                                           ? 1
                                           : -1];
typedef char JanusAbi15292951423333389529Check6[(NEXUS_SIZEOF(char) * 8u == 8u)
                                                    ? 1
                                                    : -1];
typedef char
    JanusAbi15292951423333389529Check7[(__builtin_classify_type((char)0) == 1 &&
                                        (((char)-1 < (char)0) == 1))
                                           ? 1
                                           : -1];
typedef char
    JanusAbi15292951423333389529Check8[__builtin_types_compatible_p(
                                           __typeof__(((NexusError *)0)->file),
                                           const char *)
                                           ? 1
                                           : -1];
typedef char JanusAbi15292951423333389529Check9
    [__builtin_types_compatible_p(__typeof__(((NexusError *)0)->line), uint32)
         ? 1
         : -1];
typedef char
    JanusAbi15292951423333389529Check10[(NEXUS_OFFSETOF(NexusError, line) >
                                         NEXUS_OFFSETOF(NexusError, file))
                                            ? 1
                                            : -1];
typedef char JanusAbi15292951423333389529Check11
    [__builtin_types_compatible_p(__typeof__(((NexusError *)0)->code), uint64)
         ? 1
         : -1];
typedef char
    JanusAbi15292951423333389529Check12[(NEXUS_OFFSETOF(NexusError, code) >
                                         NEXUS_OFFSETOF(NexusError, line))
                                            ? 1
                                            : -1];
typedef char JanusAbi15292951423333389529Check13
    [__builtin_types_compatible_p(__typeof__(((NexusError *)0)->message),
                                  const char *)
         ? 1
         : -1];
typedef char
    JanusAbi15292951423333389529Check14[(NEXUS_OFFSETOF(NexusError, message) >
                                         NEXUS_OFFSETOF(NexusError, code))
                                            ? 1
                                            : -1];
typedef char JanusAbi15292951423333389529Check15
    [__builtin_types_compatible_p(
         __typeof__(((NexusError *)0)->contained_error), NexusError *)
         ? 1
         : -1];
typedef char
    JanusAbi15292951423333389529Check16[(NEXUS_OFFSETOF(NexusError,
                                                        contained_error) >
                                         NEXUS_OFFSETOF(NexusError, message))
                                            ? 1
                                            : -1];
typedef char JanusAbi15292951423333389529Check17
    [__builtin_types_compatible_p(
         __typeof__(((BProjectionSeries *)0)->history_start_offset), uint32)
         ? 1
         : -1];
typedef char JanusAbi15292951423333389529Check18
    [__builtin_types_compatible_p(
         __typeof__(((BProjectionSeries *)0)->history_size), uint32)
         ? 1
         : -1];
typedef char JanusAbi15292951423333389529Check19
    [(NEXUS_OFFSETOF(BProjectionSeries, history_size) >
      NEXUS_OFFSETOF(BProjectionSeries, history_start_offset))
         ? 1
         : -1];
typedef char JanusAbi15292951423333389529Check20
    [(NEXUS_SIZEOF(FaustusProjectionVariant) * 8u == 32u) ? 1 : -1];
typedef char JanusAbi15292951423333389529Check21
    [(__builtin_classify_type((FaustusProjectionVariant)0) == 1 &&
      (((FaustusProjectionVariant)-1 < (FaustusProjectionVariant)0) == 0))
         ? 1
         : -1];
