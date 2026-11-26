"""The current C ABI, shared by the validated wrapper and low-level tests."""

from __future__ import annotations

import ctypes
import sys
import threading
from enum import IntEnum
from pathlib import Path
from typing import Protocol, cast, final

# CDLL releases the GIL. Protect the shared Nexus error pool until its result
# has been copied, including calls made by the low-level testbed.
CALL_LOCK = threading.Lock()


class ProjectionVariant(IntEnum):
    """Values of the native FaustusProjectionVariant enum."""

    AVERAGE_CHANGE = 0


@final
class StockData(ctypes.Structure):
    # ctypes replaces these declarations with the descriptors in _fields_.
    history_start_offset: int = 0
    history_size: int = 0

    _fields_ = [
        ("history_start_offset", ctypes.c_uint32),
        ("history_size", ctypes.c_uint32),
    ]


@final
class NexusError(ctypes.Structure):
    file: bytes | None = None
    line: int = 0
    code: int = 0
    message: bytes | None = None
    contained_error: int | None = None

    _fields_ = [
        ("file", ctypes.c_char_p),
        ("line", ctypes.c_uint32),
        ("code", ctypes.c_uint64),
        ("message", ctypes.c_char_p),
        ("contained_error", ctypes.c_void_p),
    ]


class ErrorPointer(Protocol):
    """Typed view of the ctypes pointer returned by the C function."""

    @property
    def contents(self) -> NexusError: ...

    def __bool__(self) -> bool: ...


class ForecastFunction(Protocol):
    """Python type information for the signature declared by argtypes/restype."""

    argtypes: list[object]
    restype: object

    def __call__(
        self,
        variant: int,
        history: ctypes.Array[ctypes.c_uint32],
        stocks: ctypes.Array[StockData],
        stock_count: int,
        periods: int,
        output: ctypes.Array[ctypes.c_uint32],
        /,
    ) -> ErrorPointer: ...


def load_forecast(library: ctypes.CDLL) -> ForecastFunction:
    # A cast states the ABI type at the dynamic symbol lookup. The declarations
    # below configure ctypes's actual conversions; the Protocol alone does not.
    forecast = cast(
        ForecastFunction,
        cast(object, library.faustus_projection_stock_forecast),
    )
    forecast.argtypes = [
        ctypes.c_int,
        ctypes.POINTER(ctypes.c_uint32),
        ctypes.POINTER(StockData),
        ctypes.c_uint16,
        ctypes.c_uint16,
        ctypes.POINTER(ctypes.c_uint32),
    ]
    forecast.restype = ctypes.POINTER(NexusError)

    return forecast


def workspace_root() -> Path:
    for parent in Path(__file__).resolve().parents:
        if (parent / "libs/faustus").is_dir() and (parent / "CMakeLists.txt").is_file():
            return parent

    raise FileNotFoundError(
        "MergeSource workspace not found; supply library_path or FAUSTUS_LIBRARY"
    )


def library_name() -> str:
    if sys.platform == "win32":
        return "faustus.dll"

    if sys.platform == "darwin":
        return "libfaustus.dylib"

    return "libfaustus.so"
