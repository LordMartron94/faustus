"""Independent NumPy/Fraction reference for integer average-change projection.

NumPy is a testbed dependency, not a dependency of the native Python binding.
"""

from __future__ import annotations

from collections.abc import Sequence
from fractions import Fraction

import numpy as np


def forecast_average_change(
    histories: Sequence[Sequence[int]], periods: int
) -> list[list[int]]:
    """Use explicit consecutive differences rather than C's endpoint shortcut.

    Inputs here are the already-valid integer histories used by the testbed.
    Fractions preserve exact halfway results, rounded away from zero.
    """
    result: list[list[int]] = []
    maximum = (1 << 32) - 1

    for history in histories:
        # Signed values prevent descending uint32 histories from wrapping.
        samples = np.asarray(history, dtype=np.int64)

        if samples.size == 0:
            raise ValueError("reference histories must be nonempty")

        if samples.size == 1:
            drift = Fraction(0)
        else:
            total_change = np.sum(np.diff(samples), dtype=np.int64)
            drift = Fraction(int(total_change), len(history) - 1)

        row: list[int] = []

        for step in range(1, periods + 1):
            projected = history[-1] + drift * step
            numerator = abs(projected.numerator)
            denominator = projected.denominator
            rounded = (2 * numerator + denominator) // (2 * denominator)

            if projected < 0:
                rounded = -rounded

            row.append(max(0, min(maximum, rounded)))

        result.append(row)

    return result
