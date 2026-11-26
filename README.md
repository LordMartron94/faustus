# Faustus

Financial engine by Mr. Hoorn.

## Dependencies

- Nexus provides foundational types and infrastructure.
- Echo provides logging.
- Blaze provides numerical primitives.

## Layout

- `faustus.h` is the public header.
- `src/` holds implementations, named `f_<system>.c`.
- `tests/` holds the C sources for one test executable with one `main`.
- `python/` holds the ctypes binding and NumPy comparison testbed.

The current operation forecasts stock values from average consecutive change.
One observation gives a flat forecast. Values are rounded and saturated to the
uint32 range; each output row contains the requested number of future samples.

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
