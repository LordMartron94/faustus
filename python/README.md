# Faustus Python bindings

This Python 3.12+ package uses standard-library ctypes. Install it with
`python3 -m pip install .`. Follow the [native build instructions](../README.md#dependencies-and-build),
and pass its shared library path to `Library` or set `FAUSTUS_LIBRARY`.
The platform loader must be able to resolve Nexus, Echo, and Blaze as well.

`Library.faustus_projection_stock_forecast` follows the C signature. It accepts
native-endian unsigned 32-bit input/output buffers and a ctypes array of
`FaustusStockData` descriptors. Buffer views must be one-dimensional, contiguous,
and correctly aligned. Plain byte buffers must first be cast to a uint32 view.
The wrapper checks scalar ranges, descriptor bounds, output capacity, and output
overlap with either input before invoking C.

Writable compatible inputs and output are borrowed until the call returns.
Python sequences and read-only input buffers are copied by default. Use
`copy_inputs=False` when every input must be borrowed without conversion.
Outputs must always be writable buffers. Buffer owners remain alive throughout
the call, and no native pointer is retained afterwards. ctypes releases the GIL
during native work. Calls through this package serialize while native errors
are copied; callers must coordinate other native users of the Nexus error pool.
Prevent concurrent mutation of the borrowed input, descriptors, and output.

## Optional shared memory

Within one process, ordinary buffers already avoid serialization between the
libraries. For separate processes, a `multiprocessing.shared_memory.SharedMemory`
segment or writable `mmap` can supply the same buffers. Transfer only the segment
name and region metadata to a worker, attach there, and pass typed views to its
own `Library`. Each process loads its own shared libraries; pointers cannot be
transferred between processes. Use a process synchronization primitive to give
one process exclusive access while a forecast runs.

This example puts history and output in separate regions of one segment:

```python
from array import array
from multiprocessing.shared_memory import SharedMemory

from faustus import FaustusStockData, Library

library = Library("/path/to/libfaustus.so")
stocks = (FaustusStockData * 1)(FaustusStockData(0, 3))
segment = SharedMemory(create=True, size=7 * 4)

try:
    history = segment.buf[: 3 * 4].cast("I")
    output = segment.buf[3 * 4 :].cast("I")

    try:
        history[:] = array("I", [10, 20, 30])

        library.faustus_projection_stock_forecast(
            0,
            history,
            stocks,
            1,
            4,
            output,
            copy_inputs=False,
        )

        assert list(output) == [40, 50, 60, 70]
    finally:
        output.release()
        history.release()
finally:
    segment.close()
    segment.unlink()
```

Release views and ctypes arrays backed by a segment before closing it. The owner
unlinks a segment only after all users finish. Attachments need their own close
calls. This package does not create, unlink, or synchronize user-owned segments.

## Forma

Forma can persist structured data and expose borrowed record/list spans. A native
uint32 span could back this call if its owning handle stays alive and operations
that invalidate the span are excluded during use. Forma handles and pointer-rich
runtime structures are process-local. Using a raw mapped Forma file as arbitrary
uint32 shared storage would bypass its layout, validation, and journaling rules.
Faustus therefore accepts ordinary buffers without requiring Forma. A future
Forma binding can expose suitable typed views with explicit handle lifetimes.

## Tests

With the package installed and `FAUSTUS_LIBRARY` set to the matching native build:

```sh
python3 -m unittest discover -s tests -v
```

The integration tests exercise the real C implementation, including borrowed
views, bounds/overlap rejection, error lifetime, mapped buffers, and a spawned
process using named shared memory. They do not measure throughput.
