#pragma once

#include <faustus.h>

/*
Summary: fixed-layout support for the handwritten ctypes binding.
Description:
  Version 1 requires eight-bit bytes, 16/32/64-bit unsigned integers, a
  32-bit projection variant, and two consecutive uint32 stock fields.
  Returns zero when this build cannot satisfy those layout requirements.
  Error accessors keep NexusError's layout private to native code.
*/
extern uint32 faustus_binding_abi_version(void);

/* Success maps to zero. Failure retains its native error code. */
extern uint64            faustus_binding_error_code(const NexusError *error);
extern const char       *faustus_binding_error_message(const NexusError *error);
extern const char       *faustus_binding_error_file(const NexusError *error);
extern uint32            faustus_binding_error_line(const NexusError *error);
extern const NexusError *faustus_binding_error_cause(const NexusError *error);
