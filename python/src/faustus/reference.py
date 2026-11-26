"""Independent NumPy reference for the current average-change variant.

NumPy is a testbed dependency, not a dependency of the native Python binding.
"""

from __future__ import annotations

import math
from collections.abc import Sequence

import numpy as np


def forecast_average_change(
    histories: Sequence[Sequence[int]], periods: int
) -> list[list[int]]:
    """Use explicit consecutive differences rather than C's endpoint shortcut.

    Inputs here are the already-valid integer histories used by the testbed.
    Rounding follows C round(), rather than NumPy's ties-to-even round().
    """
    result: list[list[int]] = []
    maximum = (1 << 32) - 1

    for history in histories:
        # Signed values prevent descending uint32 histories from wrapping.
        samples = np.asarray(history, dtype=np.int64)

        if samples.size == 0:
            raise ValueError("reference histories must be nonempty")

        if samples.size == 1:
            drift = 0.0
        else:
            drift = float(np.diff(samples).mean(dtype=np.float64))

        row: list[int] = []

        for step in range(1, periods + 1):
            projected = history[-1] + drift * step
            rounded = math.floor(abs(projected) + 0.5)

            if projected < 0:
                rounded = -rounded

            row.append(max(0, min(maximum, rounded)))

        result.append(row)

    return result
