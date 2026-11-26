# Faustus

Financial engine by Mr. Hoorn.

## Dependencies

- Nexus provides foundational types and infrastructure.
- Echo provides logging.
- Blaze provides numeric series types and batched projection algorithms.

## Layout

- `faustus.h` is the public header.
- `src/` holds implementations, named `f_<system>.c`.
- `tests/` holds the C sources for one test executable with one `main`.
- `python/` holds the ctypes binding and NumPy comparison testbed.

`faustus_projection_stock_forecast` accepts a `FaustusProjectionVariant` before
the history, stock descriptors, counts, and output buffer. Currently
`FPV_AVERAGE_CHANGE` forecasts stock values from average consecutive change.
Faustus forwards the complete batch to Blaze once and translates input errors
into its own facility while retaining their underlying cause.

`FaustusStockData` names Blaze's `BProjectionSeries` layout, with the fields
`history_start_offset` and `history_size`. The array index identifies the stock.
Sharing this descriptor permits forwarding without copying or allocating.
Blaze owns all batching, validation, arithmetic, rounding, and saturation.

One observation gives a flat forecast. Integer projections preserve exact
halfway rounding away from zero and saturate to the uint32 range; each output
row contains the requested number of future samples. This fixes rounding cases
where the former real64 calculation put a mathematical half just below the tie.

The C API replaces `faustus_projection_stock_forecast_average_change`; callers
must update the function, leading variant argument, and descriptor field names,
then rebuild. The Python binding exposes `forecast(..., ProjectionVariant)`
and retains `forecast_average_change` as a convenience method. The ownership
decision is recorded in draft [ADR 0001](adr/0001-blaze-owned-batched-projection.md).

## Build

Faustus builds inside MergeSource, alongside its dependencies. From the workspace
root:

```sh
make configure
make
```

Consumers include `<faustus.h>` and link `Faustus::Faustus`. The target propagates
Nexus, Echo, and Blaze, including their public compile definitions.

Faustus builds as a shared library. Builds with `BUILD_TESTING=ON` also register
`faustus_tests`; run them with
`ctest --test-dir build/Debug -R '^faustus_tests$' --output-on-failure`.

## Python testbed

From the MergeSource root:

```sh
uv run --project libs/faustus/python --group testbed faustus-testbed
```

This builds the C library, compares the Python API with a NumPy reference, and
runs the tests. In the workspace's `MergeSource.sublime-project`, select the
Faustus Python testbed build system. See the
[binding walkthrough](python/README.md) for the ABI declarations, buffer
ownership, error translation, and additional commands.

## Development

See [Python performance guidance](notes/PYTHON_PERFORMANCE.md) for the current
measurements, proposed shared-buffer API, and scoped performance requirements.

Work on `development`; `master` remains the repository's default branch.

Follow the workspace's [conventions](../../infra/standards/CONVENTIONS.md) and
[style guide](../../infra/standards/STYLE_GUIDE.md).
