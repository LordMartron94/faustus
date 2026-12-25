#include <limits.h>

#include <faustus_binding.h>

uint32 faustus_binding_abi_version(void) {
  if (CHAR_BIT != 8 || NEXUS_SIZEOF(uint16) != 2 || NEXUS_SIZEOF(uint32) != 4 || NEXUS_SIZEOF(uint64) != 8 ||
      NEXUS_SIZEOF(FaustusProjectionVariant) != 4 || NEXUS_SIZEOF(FaustusStockData) != 8 ||
      NEXUS_OFFSETOF(FaustusStockData, history_start_offset) != 0 || NEXUS_OFFSETOF(FaustusStockData, history_size) != 4) {
    return 0;
  }

  return 1;
}

uint64 faustus_binding_error_code(const NexusError *error) {
  if (error == NULL) {
    return (uint64)-1;
  }

  return error->code == NEXUS_PROGRAM_ERROR_SUCCESS()->code ? 0 : error->code;
}

const char *faustus_binding_error_message(const NexusError *error) {
  return error != NULL && error->message != NULL ? error->message : "Faustus operation failed";
}

const char *faustus_binding_error_file(const NexusError *error) {
  return error != NULL && error->file != NULL ? error->file : "<unknown>";
}

uint32 faustus_binding_error_line(const NexusError *error) {
  return error != NULL ? error->line : 0;
}

const NexusError *faustus_binding_error_cause(const NexusError *error) {
  return error != NULL ? error->contained_error : NULL;
}
