# Making the C engine worthwhile from Python

C can provide a useful engine behind a Python API. Choosing C alone does not
guarantee that it beats libraries accessed from Python: NumPy already executes
optimized native kernels, including SIMD implementations. Performance requirements
must specify workloads, hardware, numeric semantics, and input/output contracts.

## Current measurements

These measurements predate the move into Blaze and its exact integer arithmetic.
They are retained as evidence about the list-based Python binding, not as timing
results for the current projection implementation. This refactor has not been
benchmarked; its batching and allocation properties are established by the code.

The exploratory Release benchmark used 1,000 stocks, 252 observations per stock,
and 30 future observations. These are median times per complete batch:

| Path | Median |
| --- | ---: |
| C through ctypes with prepared buffers | 117 microseconds |
| Prepared vectorized NumPy endpoint implementation | 123 microseconds |
| Current public Python binding with nested lists | 193 milliseconds |
| Vectorized NumPy including Python-list input and output conversion | 8.23 milliseconds |

The matching-signature no-op estimates approximately one microsecond for the
foreign-call boundary. That cannot account for the public binding's much larger
cost. Its per-element validation, metadata construction, allocations, and copying
dominate this workload.

The prepared C and NumPy results are close. Three samples from this workstation
do not establish a reliable advantage for that small difference. The benchmark
checks equivalent outputs, including rounding and saturation; prepared paths and
end-to-end paths must remain separate comparisons.

The initial list-based binding demonstrates interoperability. It should remain a
convenience interface rather than the engine's primary performance interface.

## Proposed performance interface

The following API shape is a proposal and is not implemented:

```python
prepared = engine.prepare(histories)

prepared.forecast_into(output, periods=30)
```

Preparation would accept typed contiguous arrays, validate their layout and
metadata, retain their owners, and prepare offsets once. Repeated calls would
check the required shape, capacity, alignment, and writable output without
walking every Python scalar or rebuilding the buffers. Compatible input and
output buffers would share memory across Python and C.

The design should:

- Accept NumPy arrays or compatible typed buffers without element-by-element
  conversion into Python or ctypes objects.
- Reuse allocations and immutable prepared metadata across calls.
- Process the whole portfolio in one native call.
- Return arrays or fill caller-provided output; create nested Python lists only
  when explicitly requested.
- Keep buffer ownership and lifetimes explicit. Preserve required validation;
  moving it to preparation is appropriate only while its assumptions remain valid.
- Fuse related engine operations where that avoids repeated calls, passes over
  data, and intermediate arrays.

NumPy's ctypes interfaces support shared-memory interoperability. This can be
implemented while retaining ctypes; replacing the binding technology is not the
first optimization indicated by the measurements.

## Performance acceptance criteria

Define a supported operating range: workload sizes, data types, precision and
rounding rules, target hardware, thread counts, and result representation. Compare
prepared-buffer paths with prepared-buffer paths, and public API paths with public
API paths. Include required validation and allocation costs in end-to-end results.

For that range, establish correctness tests and repeated benchmark budgets against
the selected mature reference. Use the measured variation to choose tolerances,
then reject regressions outside those budgets. Recheck after compiler, library,
hardware, or algorithm changes.

This creates an enforceable engineering target. It does not establish a universal
guarantee against every Python-accessible library. The next optimization supported
by the present results is a shared-buffer binding, followed by measurements of the
complete Python API before optimizing the arithmetic further.

## References

- [NumPy CPU and SIMD optimizations](https://numpy.org/doc/stable/reference/simd/index.html)
- [NumPy ctypes shared-memory interfaces](https://numpy.org/doc/stable/reference/routines.ctypeslib.html)
- [MergeSource benchmark guide](../../../tools/benchmarks/README.md), when checked
  out inside the MergeSource workspace.
