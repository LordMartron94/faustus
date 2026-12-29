# Faustus

Faustus is a finance library: the rules of personal finance, and financial
forecasting. [How a caller uses the finance rules](docs/finance.md): the ledger, budget periods and the waterfall,
schedules, cards, wealth, debts, runway, suggestions and reports.
`faustus_forecast_next` forecasts the typical next bill from earlier ones. The forecast below is the part Python reaches. Its
handwritten C interface is [faustus.h](faustus.h); its handwritten Python package lives in [python](python).
The runtime dependencies are Nexus, Echo, and Blaze. No binding generator,
Python development headers, or NumPy dependency is required.

`FaustusStockData` aliases Blaze's `BProjectionSeries`. Its two uint32 fields,
`history_start_offset` and `history_size`, select each stock's chronological
observations in a flat history buffer. The forecast writes one consecutive row
of `required_projection` uint32 values per stock.

Faustus forwards the complete batch to Blaze once. Blaze owns validation,
arithmetic, integer tie rounding away from zero, and uint32 saturation. A single
observation produces a flat forecast. Faustus translates errors and retains
their causes. Native callers must supply valid ranges and non-overlapping
input/output buffers; Python checks these conditions before calling C.

## Dependencies and build

On Debian 12, run `sudo apt install build-essential cmake git libssl-dev`.
Other Linux systems need C and C++ compilers, CMake 3.20+, Git and OpenSSL 3
development files. Nexus fetches stb, xxHash, BLAKE3 and Argon2 during
configuration.

Start in a new directory containing this checkout named `faustus`.
Clone the dependencies beside it.

```sh
git clone --branch public https://github.com/LordMartron94/MergeSource-Nexus.git nexus
git clone --branch public https://github.com/LordMartron94/MergeSource-Echo.git echo
git clone --branch public https://github.com/LordMartron94/MergeSource-Blaze.git blaze
```

Save this as `CMakeLists.txt` in the same parent directory.

```cmake
cmake_minimum_required(VERSION 3.20)
project(BuildFaustus LANGUAGES C)
include(CTest)
add_subdirectory(nexus)
add_subdirectory(echo)
add_subdirectory(blaze)
add_subdirectory(faustus)
```

Build from that parent directory.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2 --target faustus
```

Consumers provide the `Nexus::Nexus`, `Echo::Echo`, and `Blaze::Blaze` CMake targets,
add this directory with `add_subdirectory`, and link `Faustus::Faustus`.
Build the `faustus` target for the shared library or `faustus_tests` for the native
tests. With `BUILD_TESTING` enabled and Python 3.12+ available, CTest also registers
`faustus_python_bindings`.

## Python

From the Faustus source directory, install the package with `python3 -m pip install ./python`, then provide the
shared library path explicitly or through `FAUSTUS_LIBRARY`. The operating
system must also be able to load its native dependencies.

```python
from array import array

from faustus import FPV_AVERAGE_CHANGE, FaustusStockData, Library

library = Library("/path/to/libfaustus.so")
history = array("I", [10, 20, 30, 100, 80])
stocks = (FaustusStockData * 2)(
    FaustusStockData(0, 3),
    FaustusStockData(3, 2),
)
output = array("I", [0] * 8)

library.faustus_projection_stock_forecast(
    FPV_AVERAGE_CHANGE,
    history,
    stocks,
    2,
    4,
    output,
    copy_inputs=False,
)

assert list(output) == [40, 50, 60, 70, 60, 40, 20, 0]
```

Writable contiguous native uint32 buffers are borrowed directly, including
`array.array`, ctypes arrays, suitable NumPy arrays, and typed views into mapped
or shared memory. Output always stays in the caller's storage. Lists and
read-only inputs can be copied for convenience; `copy_inputs=False` rejects those
conversions. No serialization occurs between Python, Faustus, and Blaze on the
borrowed path.

Success returns `None`. Failure raises `NativeError` with copied `code`,
`message`, `native_file`, `native_line`, and optional `cause`. A small handwritten
native support API validates the binding's fixed layouts and exposes error
accessors; Python never assumes the layout of `NexusError`.

See [the Python documentation](python/README.md) for shared memory, ownership,
and test commands.
