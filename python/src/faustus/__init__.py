"""Python access to Faustus's native stock forecast variants."""

from ._native import Faustus, FaustusError
from .abi import ProjectionVariant

__all__ = [
    "Faustus",
    "FaustusError",
    "ProjectionVariant",
]
