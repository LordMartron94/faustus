from __future__ import annotations

import ctypes
import os
import random
import tempfile
import unittest
from pathlib import Path
from typing import ClassVar
from unittest.mock import patch

import numpy as np
from faustus import Faustus, FaustusError, ProjectionVariant
from faustus.abi import CALL_LOCK, NexusError, StockData, load_forecast
from faustus.reference import forecast_average_change as numpy_forecast

UINT32_MAX = (1 << 32) - 1


class ProjectionTests(unittest.TestCase):
    client: ClassVar[Faustus] = Faustus()

    def test_projection_variant_and_convenience_method(self):
        histories = [[10, 20, 30], [100, 80]]
        expected = [[40, 50, 60, 70], [60, 40, 20, 0]]

        self.assertEqual(self.client.forecast(histories, 4), expected)
        self.assertEqual(
            self.client.forecast(histories, 4, ProjectionVariant.AVERAGE_CHANGE),
            expected,
        )
        self.assertEqual(self.client.forecast_average_change(histories, 4), expected)

    def test_invalid_projection_variants(self):
        for variant in [0, 1, -1, True, None, "average_change"]:
            with self.subTest(variant=variant), self.assertRaises(TypeError):
                _ = self.client.forecast([[1]], 1, variant)

    def test_known_forecasts_and_numpy_reference(self):
        cases = [
            ("rising", [[10, 20, 30]], 3, [[40, 50, 60]]),
            ("falling", [[30, 20, 10]], 3, [[0, 0, 0]]),
            ("constant", [[7, 7, 7]], 3, [[7, 7, 7]]),
            ("one sample", [[42]], 3, [[42, 42, 42]]),
            ("all zero", [[0, 0]], 3, [[0, 0, 0]]),
            ("round halves up", [[0, 0, 1]], 3, [[2, 2, 3]]),
            ("descending fractions", [[4, 3, 3]], 4, [[3, 2, 2, 1]]),
            ("irregular", [[10, 100, 15, 13]], 3, [[14, 15, 16]]),
            ("upper saturation", [[0, UINT32_MAX]], 3, [[UINT32_MAX] * 3]),
            ("lower saturation", [[UINT32_MAX, 0]], 3, [[0, 0, 0]]),
            ("uint32 constant", [[UINT32_MAX]], 2, [[UINT32_MAX] * 2]),
            (
                "unequal lengths",
                [[10, 20, 30], [100, 80]],
                4,
                [[40, 50, 60, 70], [60, 40, 20, 0]],
            ),
            (
                "horizon exceeds history",
                [[2, 4], [9]],
                5,
                [[6, 8, 10, 12, 14], [9] * 5],
            ),
        ]

        for label, histories, periods, expected in cases:
            with self.subTest(case=label):
                self.assertEqual(
                    self.client.forecast_average_change(histories, periods), expected
                )
                self.assertEqual(numpy_forecast(histories, periods), expected)

    def test_seeded_random_batches_against_numpy(self):
        generator = random.Random(20261126)

        for case in range(250):
            histories: list[list[int]] = []

            for _ in range(generator.randint(1, 6)):
                history: list[int] = []

                for _ in range(generator.randint(1, 30)):
                    history.append(generator.randint(0, UINT32_MAX))

                histories.append(history)

            periods = generator.randint(1, 40)

            with self.subTest(case=case):
                native = self.client.forecast(
                    histories, periods, ProjectionVariant.AVERAGE_CHANGE
                )
                self.assertEqual(native, numpy_forecast(histories, periods))

    def test_maximum_horizon(self):
        result = self.client.forecast_average_change([[12]], (1 << 16) - 1)

        self.assertEqual(len(result[0]), (1 << 16) - 1)
        self.assertEqual(set(result[0]), {12})

    def test_exact_halfway_rounding_after_fractional_drift(self):
        histories = [[2221757685] + [0] * 17 + [1560365938]]

        result = self.client.forecast(histories, 27)

        self.assertEqual(result[0][-1], 568278318)
        self.assertEqual(result, numpy_forecast(histories, 27))

    def test_inputs_are_not_modified(self):
        histories = [[10, 20, 30], [5]]

        _ = self.client.forecast_average_change(histories, 4)

        self.assertEqual(histories, [[10, 20, 30], [5]])

    def test_numpy_integer_scalars_and_tuples(self):
        histories = ((np.uint32(1), np.uint32(3)),)

        result = self.client.forecast_average_change(histories, np.uint16(2))

        self.assertEqual(result, [[5, 7]])

    def test_invalid_period_values(self):
        for periods in [0, -1, 1 << 16]:
            with self.subTest(periods=periods), self.assertRaises(ValueError):
                _ = self.client.forecast_average_change([[1]], periods)

        for periods in [True, 1.5, "2", None]:
            with self.subTest(periods=periods), self.assertRaises(TypeError):
                _ = self.client.forecast_average_change([[1]], periods)

    def test_invalid_history_shapes(self):
        for histories in [None, "123", 42, [1, 2], [None], ["123"]]:
            with self.subTest(histories=histories), self.assertRaises(TypeError):
                _ = self.client.forecast_average_change(histories, 2)

        invalid_batches: list[list[list[int]]] = [[], [[1]] * (1 << 16)]

        for histories in invalid_batches:
            with (
                self.subTest(stock_count=len(histories)),
                self.assertRaises(ValueError),
            ):
                _ = self.client.forecast_average_change(histories, 2)

    def test_invalid_samples(self):
        for sample in [-1, 1 << 32]:
            with self.subTest(sample=sample), self.assertRaises(ValueError):
                _ = self.client.forecast_average_change([[sample]], 2)

        for sample in [True, 1.5, float("nan"), float("inf"), "1", None]:
            with self.subTest(sample=sample), self.assertRaises(TypeError):
                _ = self.client.forecast_average_change([[sample]], 2)

    def test_native_error_becomes_python_exception_and_next_call_works(self):
        empty_histories: list[list[list[int]]] = [[[]], [[1, 2], []]]

        for histories in empty_histories:
            with self.subTest(histories=histories):
                with self.assertRaises(FaustusError) as caught:
                    _ = self.client.forecast_average_change(histories, 3)

                self.assertIn("empty history", str(caught.exception))
                self.assertIsInstance(caught.exception.code, int)
                self.assertGreater(caught.exception.native_line, 0)
                self.assertTrue(caught.exception.native_file.endswith("f_projection.c"))

        self.assertEqual(self.client.forecast_average_change([[1, 2]], 2), [[3, 4]])

    def test_native_error_message_is_copied(self):
        empty_history: list[int] = []

        with self.assertRaises(FaustusError) as first:
            _ = self.client.forecast_average_change([empty_history], 1)

        original = str(first.exception)

        with self.assertRaises(FaustusError):
            _ = self.client.forecast_average_change([[1], []], 1)

        self.assertEqual(str(first.exception), original)
        self.assertIn("series 0", original)

    def test_native_projection_error_codes_are_distinct(self):
        history = (ctypes.c_uint32 * 1)(7)
        stocks = (StockData * 1)(StockData(0, 1))
        output = (ctypes.c_uint32 * 1)(123456)
        codes: list[int] = []
        library = ctypes.CDLL(str(self.client.library_path))
        forecast = load_forecast(library)
        success_code = NexusError.in_dll(library, "nexus_program_errors_success").code

        cases = [
            (ProjectionVariant.AVERAGE_CHANGE, 0, 1, 1, "stock_count"),
            (ProjectionVariant.AVERAGE_CHANGE, 1, 0, 1, "required_projection"),
            (ProjectionVariant.AVERAGE_CHANGE, 1, 1, 0, "empty history"),
            (1, 1, 1, 1, "unsupported stock projection variant"),
        ]

        for variant, stock_count, periods, history_size, message in cases:
            stocks[0].history_size = history_size

            with CALL_LOCK:
                result = forecast(
                    variant, history, stocks, stock_count, periods, output
                )
                error = result.contents

                self.assertNotEqual(error.code, success_code)
                self.assertIn(message, (error.message or b"").decode("utf-8"))
                codes.append(error.code)

            self.assertEqual(output[0], 123456)

        self.assertEqual(len(set(codes)), 4)

    def test_missing_library_has_actionable_error(self):
        with tempfile.TemporaryDirectory() as directory:
            missing = Path(directory) / "missing-faustus.so"

            with self.assertRaisesRegex(OSError, "faustus-testbed"):
                _ = Faustus(missing)

    def test_explicit_library_overrides_environment(self):
        with patch.dict(os.environ, {"FAUSTUS_LIBRARY": "/missing/faustus.so"}):
            client = Faustus(self.client.library_path)

        self.assertEqual(client.forecast_average_change([[2]], 1), [[2]])


if __name__ == "__main__":
    _ = unittest.main()
