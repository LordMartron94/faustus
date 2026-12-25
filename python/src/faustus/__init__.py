"""Python access to Faustus's native average-change stock forecast."""

from ._native import Faustus, FaustusError

__all__ = [
    "Faustus",
    "FaustusError",
]
