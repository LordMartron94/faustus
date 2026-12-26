#pragma once

#include <nexus.h>

#include <faustus.h>

/* What the tests of the finance rules share. */

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

/* An ID that is its number. */
static NexusUUID f_id(uint8 number) {
  byte bytes[16] = {0};

  bytes[15] = number;

  return nexus_identity_uuid_bytes_read(bytes);
}
