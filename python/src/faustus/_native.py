"""The ABI declarations and the single native call are kept visible here."""

from __future__ import annotations

import ctypes
import operator
import os
from collections.abc import Sequence
from pathlib import Path
from typing import SupportsIndex, cast

from .abi import (
    CALL_LOCK,
    ForecastFunction,
    NexusError,
    ProjectionVariant,
    StockData,
    library_name,
    load_forecast,
    workspace_root,
)

UINT16_MAX = (1 << 16) - 1
UINT32_MAX = (1 << 32) - 1


class FaustusError(RuntimeError):
    """A copied native error; no borrowed Nexus pointer escapes into Python."""

    code: int
    native_file: str
    native_line: int

    def __init__(
        self, code: int, message: str, native_file: str, native_line: int
    ) -> None:
        self.code = code
        self.native_file = native_file
        self.native_line = native_line

        super().__init__(f"{message} [code=0x{code:016x}, {native_file}:{native_line}]")


def _bounded_integer(value: object, name: str, minimum: int, maximum: int) -> int:
    if isinstance(value, bool):
        raise TypeError(f"{name} must be an integer, not bool")

    if not isinstance(value, SupportsIndex):
        raise TypeError(f"{name} must be an integer")

    result = operator.index(value)

    if not minimum <= result <= maximum:
        raise ValueError(f"{name} must be between {minimum} and {maximum}")

    return result


class Faustus:
    """Loads one native library; calls copy Python input into C-owned-layout arrays."""

    library_path: Path
    _library: ctypes.CDLL
    _forecast: ForecastFunction
    _success_code: int

    def __init__(self, library_path: str | Path | None = None) -> None:
        configured_path = (
            library_path
            if library_path is not None
            else os.environ.get("FAUSTUS_LIBRARY")
        )

        if configured_path is None:
            configured_path = workspace_root() / "build/Debug/lib" / library_name()

        self.library_path = Path(configured_path).expanduser().resolve()

        try:
            self._library = ctypes.CDLL(str(self.library_path))
        except OSError as error:
            message = f"Cannot load Faustus at {self.library_path}. Run faustus-testbed to build it, "
            message += "or set FAUSTUS_LIBRARY to a matching native build. "
            message += f"Loader: {error}"

            raise OSError(message) from error

        self._forecast = load_forecast(self._library)

        # Nexus success is a real error structure with a nonzero code, not NULL.
        self._success_code = NexusError.in_dll(
            self._library, "nexus_program_errors_success"
        ).code

    def forecast(
        self,
        histories: object,
        periods: object,
        variant: object = ProjectionVariant.AVERAGE_CHANGE,
    ) -> list[list[int]]:
        """Return stock-major forecasts using the selected ProjectionVariant.

        Each result row has `periods` elements. One observation gives a flat
        forecast. Empty individual histories reach C and raise FaustusError;
        malformed Python inputs raise TypeError or ValueError before calling C.
        """
        if not isinstance(variant, ProjectionVariant):
            raise TypeError("variant must be a ProjectionVariant")

        periods = _bounded_integer(periods, "periods", 1, UINT16_MAX)

        if not isinstance(histories, Sequence) or isinstance(histories, (str, bytes)):
            raise TypeError("histories must be a sequence of stock histories")

        stock_histories = histories
        stock_count = _bounded_integer(
            len(stock_histories), "stock count", 1, UINT16_MAX
        )

        values: list[int] = []
        ranges: list[StockData] = []

        for stock_index, history in enumerate(stock_histories):
            if not isinstance(history, Sequence) or isinstance(history, (str, bytes)):
                raise TypeError(f"history {stock_index} must be a sequence of integers")

            samples = history
            history_size = len(samples)

            if len(values) + history_size > UINT32_MAX:
                raise ValueError("combined history exceeds the uint32 offset range")

            ranges.append(StockData(len(values), history_size))

            for sample_index, sample in enumerate(samples):
                name = f"history {stock_index}, sample {sample_index}"
                values.append(_bounded_integer(sample, name, 0, UINT32_MAX))

        # Keep every buffer alive until the call and error conversion finish.
        # Even an all-empty batch needs a non-NULL pointer to report its error.
        history_type = ctypes.c_uint32 * max(1, len(values))
        stocks_type = StockData * stock_count
        output_type = ctypes.c_uint32 * (stock_count * periods)

        history_buffer = history_type(*values)
        stocks_buffer = stocks_type(*ranges)
        output_buffer = output_type()

        with CALL_LOCK:
            result = self._forecast(
                variant,
                history_buffer,
                stocks_buffer,
                stock_count,
                periods,
                output_buffer,
            )

            if not result:
                raise RuntimeError("Faustus returned NULL instead of a NexusError")

            error = result.contents

            if error.code != self._success_code:
                message = (error.message or b"Native Faustus call failed").decode(
                    "utf-8", errors="replace"
                )
                native_file = (error.file or b"<unknown>").decode(
                    "utf-8", errors="replace"
                )

                raise FaustusError(error.code, message, native_file, error.line)

        projections: list[list[int]] = []

        for stock_index in range(stock_count):
            start = stock_index * periods
            projections.append(cast(list[int], output_buffer[start : start + periods]))

        return projections

    def forecast_average_change(
        self, histories: object, periods: object
    ) -> list[list[int]]:
        """Forecast with ProjectionVariant.AVERAGE_CHANGE."""
        return self.forecast(histories, periods, ProjectionVariant.AVERAGE_CHANGE)
