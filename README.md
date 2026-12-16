# Faustus

Financial engine by Mr. Hoorn. [faustus.pactum](faustus.pactum) is the shared
interface definition for the generated C header and Python binding.

## Build

From MergeSource:

```sh
make configure
cmake --build build/Debug --parallel 4 --target faustus_tests
ctest --test-dir build/Debug --output-on-failure -R '^faustus_'
```

The `faustus` target runs Janus before compiling. Outputs are:

- `build/Debug/generated/faustus_bindings/faustus.h`, used by CMake consumers.
- `build/Debug/generated/faustus_bindings/faustus_bindings.c`, the fingerprint/layout probe compiled into Faustus.
- `build/Debug/generated/faustus_bindings/faustus.py`, a standalone Python module.

The build copies the header to [faustus.h](faustus.h) as a reviewable public
snapshot. Edit Pactum/backend metadata, then rebuild; generated files are not
edited directly. Consumers include `<faustus.h>` and link `Faustus::Faustus`.
Nexus, Echo and Blaze remain runtime dependencies. Janus and Logos are used during
generation; Python development headers, extension modules and NumPy are not needed.

## Shared types and native contract

Nexus's `nexus.pactum`/`nexus.janus` supply primitives and its error record. Blaze's
`blaze.pactum`/`blaze.janus` supply `BProjectionSeries`. Faustus re-exports it as
`FaustusStockData`, preserving identity and layout: `history_start_offset` and
`history_size` are uint32 fields.

`faustus.janus` supplies native mappings, existing C variant/error constants and
the Python error policy. Pactum has no enum constructor yet, so enum constants
remain in the C backend preamble; Pactum describes their 32-bit unsigned
representation. Variant zero is `FPV_AVERAGE_CHANGE`. The forecast's C ABI is
preserved.

Faustus forwards the full batch to Blaze once. Blaze owns validation, arithmetic,
integer tie rounding away from zero and uint32 saturation. One observation gives
a flat forecast. Faustus translates errors while retaining their causes.
Descriptors must refer to ranges inside the supplied history; input/output
buffers must not overlap. These conditions remain caller obligations because
this native interface has no history-length or exclusive-access annotation.

## Generated Python call

After building, run from MergeSource:

```sh
PYTHONPATH=build/Debug/generated/faustus_bindings python3 - <<'PY'
from array import array
import faustus

library = faustus.Library("build/Debug/lib/libfaustus.so")
history = array('I', [10, 20, 30, 100, 80])
stocks = (faustus.FaustusStockData * 2)(
    faustus.FaustusStockData(0, 3), faustus.FaustusStockData(3, 2))
output = array('I', [0] * 8)
library.faustus_projection_stock_forecast(0, history, stocks, 2, 4, output)
assert list(output) == [40, 50, 60, 70, 60, 40, 20, 0]
print(output.tolist())
PY
```

The generated API follows native function signatures. It does not restore the
former handwritten `Engine` or native marshaller. It accepts generated ctypes
structures, typed arrays and compatible contiguous buffers. Writable compatible
buffers are borrowed without copying; read-only inputs may be converted. Mutable
output lists, incompatible/undersized/misaligned buffers and out-of-range scalars
are rejected before native invocation.

Success returns `None`; failure raises `faustus.NativeError` with independent
`code`, `message` and optional `cause` snapshots. The Nexus success sentinel is
loaded from the library. Synchronize calls that can fail with other users of
Nexus's shared error pool, as required by the native contract.

The module validates the interface fingerprint and native layouts before calls;
stale or mismatching artifacts raise `ImportError`. CMake regenerates bindings
when Pactum, either provider, backend configuration or Janus changes.
