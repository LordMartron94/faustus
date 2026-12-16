"""Validated forecast calls over caller-owned native uint32 buffers."""

from __future__ import annotations

import ctypes
import operator
import sys
import threading
from collections.abc import Buffer, Sequence
from pathlib import Path
from typing import SupportsIndex, cast, final

from ._abi import Native

FPV_AVERAGE_CHANGE = 0
UINT16_MAX = (1 << 16) - 1
UINT32_MAX = (1 << 32) - 1

# CDLL releases the GIL. Keep errors stable until their Python snapshots exist,
# including calls through separate Library instances in this module.
_CALL_LOCK = threading.Lock()


def _unsigned(value: object, name: str, maximum: int) -> int:
    if isinstance(value, bool) or not isinstance(value, SupportsIndex):
        raise TypeError(f"{name} must be an integer")

    result = operator.index(value)

    if not 0 <= result <= maximum:
        raise OverflowError(f"{name} must be between 0 and {maximum}")

    return result


@final
class FaustusStockData(ctypes.Structure):
    """One borrowed history range; offsets and lengths count uint32 elements."""

    history_start_offset: int = 0
    history_size: int = 0

    _fields_ = [
        ("history_start_offset", ctypes.c_uint32),
        ("history_size", ctypes.c_uint32),
    ]

    def __init__(self, history_start_offset: int = 0, history_size: int = 0) -> None:
        super().__init__(
            _unsigned(history_start_offset, "history_start_offset", UINT32_MAX),
            _unsigned(history_size, "history_size", UINT32_MAX),
        )


@final
class NativeError(RuntimeError):
    """An owned error chain that survives subsequent native calls."""

    def __init__(
        self,
        code: int,
        message: str,
        native_file: str,
        native_line: int,
        cause: NativeError | None = None,
    ) -> None:
        self.code: int = code
        self.message: str = message
        self.native_file: str = native_file
        self.native_line: int = native_line
        self.cause: NativeError | None = cause

        super().__init__(f"{message} [code=0x{code:016x}]")


def _uint32_buffer(
    value: object,
    name: str,
    *,
    writable: bool = False,
    copy_inputs: bool = True,
) -> tuple[ctypes.Array[ctypes.c_uint32], int]:
    if value is None:
        raise ValueError(f"{name} cannot be None")

    if not isinstance(value, Buffer):
        if writable or not copy_inputs or isinstance(value, str):
            raise TypeError(f"{name} requires a native uint32 buffer")

        if not isinstance(value, Sequence):
            raise TypeError(f"{name} requires a buffer or integer sequence")

        converted = [
            _unsigned(sample, f"{name}[{index}]", UINT32_MAX)
            for index, sample in enumerate(value)
        ]
        array_type = ctypes.c_uint32 * max(1, len(converted))

        return array_type(*converted), len(converted)

    native_prefix = "<" if sys.byteorder == "little" else ">"
    formats = {
        prefix + kind for prefix in ("", "@", "=", native_prefix) for kind in ("I", "L")
    }

    with memoryview(value) as view:
        if (
            view.ndim != 1
            or not view.c_contiguous
            or view.itemsize != ctypes.sizeof(ctypes.c_uint32)
            or view.format not in formats
        ):
            raise TypeError(
                f"{name} requires a one-dimensional contiguous native uint32 buffer"
            )

        if view.readonly and (writable or not copy_inputs):
            raise TypeError(f"{name} requires writable storage for borrowing")

        count = view.nbytes // view.itemsize
        array_type = ctypes.c_uint32 * max(1, count)

        if count == 0:
            return array_type(), 0

        if view.readonly:
            return array_type.from_buffer_copy(view), count

        borrowed = array_type.from_buffer(view)

        if ctypes.addressof(borrowed) % ctypes.alignment(ctypes.c_uint32):
            del borrowed

            raise ValueError(f"{name} is not aligned for uint32")

        return borrowed, count


def _stock_buffer(value: object, copy_inputs: bool) -> ctypes.Array[FaustusStockData]:
    if isinstance(value, ctypes.Array):
        native_array = cast(ctypes.Array[ctypes.Structure], value)

        if native_array._type_ is FaustusStockData:
            return cast(ctypes.Array[FaustusStockData], value)

    if not copy_inputs or not isinstance(value, Sequence):
        raise TypeError("stocks requires a FaustusStockData ctypes array")

    descriptors = cast(Sequence[object], value)

    if not all(isinstance(item, FaustusStockData) for item in descriptors):
        raise TypeError("stocks must contain FaustusStockData values")

    array_type = FaustusStockData * max(1, len(descriptors))

    return array_type(*descriptors)


def _overlaps(first: int, first_size: int, second: int, second_size: int) -> bool:
    return (
        first_size > 0
        and second_size > 0
        and first < second + second_size
        and second < first + first_size
    )


@final
class Library:
    """Load Faustus and forecast directly into caller-owned output buffers."""

    def __init__(self, library_path: str | Path | None = None) -> None:
        self._native: Native = Native(library_path)
        pointer = ctypes.c_void_p

        self._forecast = self._native.function(
            "faustus_projection_stock_forecast",
            pointer,
            [
                ctypes.c_uint32,
                ctypes.POINTER(ctypes.c_uint32),
                ctypes.POINTER(FaustusStockData),
                ctypes.c_uint16,
                ctypes.c_uint16,
                ctypes.POINTER(ctypes.c_uint32),
            ],
        )
        self._error_code = self._native.function(
            "faustus_binding_error_code", ctypes.c_uint64, [pointer]
        )
        self._error_message = self._native.function(
            "faustus_binding_error_message", ctypes.c_char_p, [pointer]
        )
        self._error_file = self._native.function(
            "faustus_binding_error_file", ctypes.c_char_p, [pointer]
        )
        self._error_line = self._native.function(
            "faustus_binding_error_line", ctypes.c_uint32, [pointer]
        )
        self._error_cause = self._native.function(
            "faustus_binding_error_cause", pointer, [pointer]
        )

    def _snapshot(self, address: int) -> NativeError:
        chain: list[tuple[int, str, str, int]] = []
        seen: set[int] = set()

        while address:
            if address in seen:
                raise RuntimeError("Faustus returned a cyclic error chain")

            seen.add(address)
            code = cast(int, self._error_code(address))
            message = cast(bytes, self._error_message(address)).decode(
                "utf-8", errors="replace"
            )
            native_file = cast(bytes, self._error_file(address)).decode(
                "utf-8", errors="replace"
            )
            line = cast(int, self._error_line(address))
            chain.append((code, message, native_file, line))
            address = cast(int | None, self._error_cause(address)) or 0

        cause: NativeError | None = None

        for code, message, native_file, line in reversed(chain):
            cause = NativeError(code, message, native_file, line, cause)

        if cause is None:
            raise RuntimeError("Faustus returned an empty error chain")

        return cause

    def faustus_projection_stock_forecast(
        self,
        variant: object,
        stock_history: object,
        stocks: object,
        stock_count: object,
        required_projection: object,
        out_stock_projection: object,
        *,
        copy_inputs: bool = True,
    ) -> None:
        """Forecast stock-major rows; borrow writable native buffers until return.

        Set copy_inputs=False to reject conversions of lists or read-only input.
        Output always uses the supplied storage. The caller must prevent other
        threads or processes from mutating any borrowed data during this call.
        """
        variant_value = _unsigned(variant, "variant", UINT32_MAX)
        count = _unsigned(stock_count, "stock_count", UINT16_MAX)
        periods = _unsigned(required_projection, "required_projection", UINT16_MAX)

        history = None
        descriptors = None
        descriptor = None
        output = None

        try:
            history, history_count = _uint32_buffer(
                stock_history, "stock_history", copy_inputs=copy_inputs
            )
            descriptors = _stock_buffer(stocks, copy_inputs)
            output, output_count = _uint32_buffer(
                out_stock_projection, "out_stock_projection", writable=True
            )
            required_count = count * periods

            if len(descriptors) < count:
                raise ValueError("stocks is shorter than stock_count")

            if output_count < required_count:
                raise ValueError(
                    "out_stock_projection is shorter than stock_count * required_projection"
                )

            if ctypes.addressof(descriptors) % ctypes.alignment(FaustusStockData):
                raise ValueError("stocks is not aligned for FaustusStockData")

            for index in range(count):
                descriptor = cast(FaustusStockData, descriptors[index])
                end = descriptor.history_start_offset + descriptor.history_size

                if end > history_count:
                    raise ValueError(f"stocks[{index}] extends past stock_history")

            output_address = ctypes.addressof(output)
            output_size = required_count * ctypes.sizeof(ctypes.c_uint32)

            for name, address, size in (
                (
                    "stock_history",
                    ctypes.addressof(history),
                    history_count * ctypes.sizeof(ctypes.c_uint32),
                ),
                (
                    "stocks",
                    ctypes.addressof(descriptors),
                    count * ctypes.sizeof(FaustusStockData),
                ),
            ):
                if _overlaps(output_address, output_size, address, size):
                    raise ValueError(f"out_stock_projection overlaps {name}")

            with _CALL_LOCK:
                result = cast(
                    int | None,
                    self._forecast(
                        variant_value, history, descriptors, count, periods, output
                    ),
                )

                if result is None:
                    raise RuntimeError("Faustus returned NULL instead of a NexusError")

                if self._error_code(result) != 0:
                    raise self._snapshot(result)
        finally:
            # Saved exception tracebacks must not keep additional buffer exports
            # alive after the caller releases its own views or ctypes arrays.
            history = None
            descriptors = None
            descriptor = None
            output = None
            stock_history = None
            stocks = None
            out_stock_projection = None
