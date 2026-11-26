# Faustus Python binding and testbed

This package calls the C implementation of
`faustus_projection_stock_forecast` through Python's standard
`ctypes` module. The Python API has no third-party runtime dependencies. NumPy
is installed only for the comparison testbed.

## Run with uv

From the MergeSource root, with `uv`, CMake, a C compiler, and the existing
workspace dependencies available:

```sh
uv run --project libs/faustus/python --group testbed faustus-testbed
```

This configures the Debug CMake build, builds the native `faustus` target,
prints Faustus-versus-NumPy examples and an error-handling example, then runs
the Python test suite. A failing test returns a nonzero exit status. The native
library and its dependencies stay in the workspace build directory; uv installs
the Python package in editable mode.

Useful variants:

```sh
uv run --project libs/faustus/python --group testbed faustus-testbed --tests-only
uv run --project libs/faustus/python --group testbed faustus-testbed --configuration Release
uv run --project libs/faustus/python --group testbed faustus-testbed --no-build
```

`--build-dir PATH` selects a different native CMake build. `--no-build` requires
that build to exist already. The runner explicitly selects that build's library,
so it does not accidentally use an inherited `FAUSTUS_LIBRARY` setting.

The C tests can also be run from the workspace root:

```sh
cmake --build build/Debug --target faustus_tests
ctest --test-dir build/Debug -R '^faustus_tests$' --output-on-failure
```

## Run with Sublime Text

In the existing `MergeSource.sublime-project` at the workspace root, select
**Tools → Build System → Faustus Python testbed**, then
press **Ctrl+B**. **Ctrl+Shift+B** offers the Tests only and Release variants.
The project uses the same uv command as the terminal; it works independently of
the currently open file and does not need a separate `.sublime-build` installed
in your user packages.

`uv`, `cmake`, and the compiler must be on Sublime's PATH. If a GUI launch does
not inherit your shell PATH, launch Sublime from your configured terminal or
replace `uv` in the project build commands with its absolute executable path.
The CLI and project command expansion are validated on Linux; the GUI itself
has not been automated. Other native platforms may need workspace-specific
library export or loader configuration.

## Call the API

After building the native library, run Python through the uv project:

```sh
uv run --project libs/faustus/python python
```

```python
from faustus import Faustus, FaustusError, ProjectionVariant

engine = Faustus()

histories = [
    [10, 20, 30],
    [100, 80],
]

forecast = engine.forecast(histories, periods=4, variant=ProjectionVariant.AVERAGE_CHANGE)
print(forecast)
# [[40, 50, 60, 70], [60, 40, 20, 0]]

try:
    engine.forecast([[]], periods=3)
except FaustusError as error:
    print(error.code, error.native_file, error.native_line)
    print(error)
```

`ProjectionVariant.AVERAGE_CHANGE` is the currently available variant and the
default for `forecast`. `forecast_average_change(histories, periods)` remains a
convenience method for that variant. Native algorithms and batching live in
Blaze; Faustus forwards each complete batch once.

`Faustus()` loads `build/Debug/lib/libfaustus.so` on Linux. To use another
matching build, pass `Faustus(library_path="/path/to/libfaustus.so")` or set
`FAUSTUS_LIBRARY`. macOS uses `libfaustus.dylib`. This package does not bundle
native libraries or compile them during import.

## Follow the binding

[`src/faustus/abi.py`](src/faustus/abi.py) declares the C boundary;
[`src/faustus/_native.py`](src/faustus/_native.py) validates and owns the buffers:

1. `StockData` and `NexusError` reproduce the current C field order and types.
   Stock descriptors use `history_start_offset` and `history_size`, matching
   Blaze's shared `BProjectionSeries` layout. `ProjectionVariant` mirrors the
   values of `FaustusProjectionVariant`.
   These are ABI declarations, so rebuild and update them when C layouts change.
2. `ctypes.CDLL` loads Faustus. `argtypes` declares all six C arguments,
   beginning with the variant as a C enum;
   `restype` declares the returned `NexusError *` rather than ctypes's default
   integer return type.
3. `forecast` requires a `ProjectionVariant` and validates integer ranges before
   ctypes can silently narrow them. It flattens the histories and records each start offset
   and length in a `StockData` array.
4. It allocates a separate `stock_count * periods` output buffer and keeps all
   arrays alive through the native call. Histories and output never alias.
5. Nexus success is a real structure with a nonzero code. The binding compares
   the returned code with the exported success structure's code. It copies native
   error details into `FaustusError` before the next call can reuse pool storage.
6. The stock-major output is copied into Python lists; Python owns the result.

`ForecastFunction` and `ErrorPointer` describe this dynamic boundary to the type
checker. The cast in `load_forecast` identifies a symbol with a known C signature;
the actual runtime marshalling still comes from ctypes's `argtypes` and `restype`.
The wrapper accepts arbitrary objects at its validation boundary, then narrows
them to sequences and integer scalars before allocating or calling C.

The wrapper accepts lists or tuples of histories, with integer samples in
`0..4294967295`. NumPy integer scalars are accepted too; NumPy arrays themselves
should be converted with `.tolist()`. There must be `1..65535` stocks and
`1..65535` future periods. Booleans, floats, negative samples, out-of-range
integers, and malformed shapes raise `TypeError` or `ValueError` before C runs.
An empty individual history is sent to C and returned as `FaustusError`, making
the native error path visible without sending unsafe pointers.

Faustus defines its own `FAUS:PROJ` error facility. The native codes are
`GLOBAL_FAUSTUS_ERROR_PROJECTION_EMPTY_HISTORY`,
`GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_STOCKS`, and
`GLOBAL_FAUSTUS_ERROR_PROJECTION_ZERO_PERIODS`,
`GLOBAL_FAUSTUS_ERROR_PROJECTION_UNSUPPORTED_VARIANT`, and
`GLOBAL_FAUSTUS_ERROR_PROJECTION_OUTPUT_TOO_LARGE`. `FaustusError.code` preserves the
complete native code. The Python wrapper rejects zero stocks and zero periods
before the call; direct C callers receive the corresponding Faustus errors.

The binding copies inputs and outputs for clarity. Calls through this wrapper
share a lock because the Nexus error pool is not thread-safe. That lock cannot
coordinate independent C callers or other bindings using the same pool; those
callers must provide their own synchronization. The binding never resets Nexus's
shared error pool.

## What is being compared

For a history `x` with at least two observations:

```text
drift = mean(x[t] - x[t - 1])
forecast[k] = x[-1] + drift * k, for k = 1..periods
```

Blaze uses the equivalent endpoint shortcut
`(last - first) / (count - 1)`. A single observation gives zero drift. Results
use exact integer quotient/remainder arithmetic, round halfway cases away from
zero, and saturate to the uint32 range. Output
row `i` starts at `i * periods`; history offsets do not determine output offsets.

[`src/faustus/reference.py`](src/faustus/reference.py) uses NumPy's actual
consecutive differences and their sum, providing an independent route to the
drift. Signed int64 samples prevent unsigned subtraction from wrapping.
`Fraction` divides that sum by the interval count and projects each future value
exactly. This avoids a floating-point mean moving a true half below the rounding
threshold. Explicit rational rounding uses ties away from zero, while NumPy's
`round` uses ties to even.
This is a NumPy implementation of the current formula, not a separate fitted
forecasting model.

The tests cover known outputs, single observations, unequal history lengths,
horizons longer than histories, fractional and halfway changes, saturation,
250 reproducible random batches, integer/shape errors, missing libraries,
native error translation, error-message lifetime, and successful calls after
errors. The C tests also check output sentinels and that an invalid later history
leaves the whole batch untouched.

References: [ctypes](https://docs.python.org/3/library/ctypes.html),
[NumPy diff](https://numpy.org/doc/stable/reference/generated/numpy.diff.html),
[NumPy mean](https://numpy.org/doc/stable/reference/generated/numpy.mean.html),
[uv dependency groups](https://docs.astral.sh/uv/concepts/projects/dependencies/),
and [Sublime project build systems](https://www.sublimetext.com/docs/projects.html).

## Python diagnostics

The binding, testbed, and tests are checked with the same installed Ruff and
basedpyright versions and effective settings as the MergeSource Sublime project.
See [DIAGNOSTICS.md](DIAGNOSTICS.md) for the exact commands and configuration.
The workspace's `AGENTS.md` requires these checks after Python edits by default.


## Benchmarks

From the MergeSource root:

```sh
uv run --project libs/faustus/python --group testbed \
    python -m tools.benchmarks.run
```

The generalized harness measures native work, a matching-signature ABI baseline,
the public Python API, and both prepared and end-to-end NumPy implementations.
See the [benchmark guide](../../../tools/benchmarks/README.md) for workload
configuration, result interpretation, and adapters for future APIs and algorithms.
