"""Native signatures; Nexus error structures remain opaque to Python."""

from __future__ import annotations

import ctypes
import ctypes.util
import os
from pathlib import Path
from typing import Protocol, cast, final


class Function(Protocol):
    argtypes: list[object]
    restype: object

    def __call__(self, *args: object) -> object: ...


@final
class Native:
    def __init__(self, library_path: str | Path | None) -> None:
        configured = library_path or os.environ.get("FAUSTUS_LIBRARY")

        if configured is None:
            configured = ctypes.util.find_library("faustus")

        if configured is None:
            raise OSError("Supply library_path or set FAUSTUS_LIBRARY to libfaustus")

        self.library: ctypes.CDLL = ctypes.CDLL(os.fspath(configured))

        try:
            version = self.function("faustus_binding_abi_version", ctypes.c_uint32, [])
        except AttributeError as error:
            raise ImportError(
                "Rebuild Faustus with handwritten binding support"
            ) from error

        if version() != 1:
            raise ImportError("Unsupported Faustus binding ABI or native type layouts")

    def function(self, name: str, result: object, arguments: list[object]) -> Function:
        function = cast(Function, cast(object, getattr(self.library, name)))
        function.argtypes = arguments
        function.restype = result

        return function
