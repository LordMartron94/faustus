"""Exercise handwritten bindings against the real Faustus shared library."""

from __future__ import annotations

import array
import ctypes
import mmap
import multiprocessing
import os
import unittest
from concurrent.futures import ThreadPoolExecutor
from multiprocessing.shared_memory import SharedMemory
from typing import cast, final, override
from unittest.mock import patch

from faustus import FaustusStockData, Library, NativeError
from faustus._abi import Native


def shared_forecast(segment_name: str, library_path: str) -> None:
    segment = SharedMemory(name=segment_name)

    try:
        buffer = segment.buf

        if buffer is None:
            raise RuntimeError("Shared memory is closed")

        history = buffer[:12].cast("I")
        output = buffer[12:].cast("I")

        try:
            stocks = (FaustusStockData * 1)(FaustusStockData(0, 3))
            library = Library(library_path)

            library.faustus_projection_stock_forecast(
                0,
                history,
                stocks,
                1,
                4,
                output,
                copy_inputs=False,
            )
        finally:
            output.release()
            history.release()
    finally:
        segment.close()


@final
class BindingsTest(unittest.TestCase):
    @override
    def __init__(self, methodName: str = "runTest") -> None:
        super().__init__(methodName)

        self.library_path: str = os.environ["FAUSTUS_LIBRARY"]
        self.library: Library = Library(self.library_path)
        self.history: array.array[int] = array.array(
            "I", [111, 10, 20, 30, 999, 100, 80, 222]
        )
        self.stocks: ctypes.Array[FaustusStockData] = (FaustusStockData * 2)(
            FaustusStockData(1, 3),
            FaustusStockData(5, 2),
        )
        self.expected: list[int] = [40, 50, 60, 70, 60, 40, 20, 0]

    def forecast(
        self, output: object, variant: object = 0, periods: object = 4
    ) -> None:
        self.library.faustus_projection_stock_forecast(
            variant,
            self.history,
            self.stocks,
            2,
            periods,
            output,
        )

    def test_borrows_inputs_and_output_without_changing_guard_values(self) -> None:
        output = array.array("I", [987] * 10)
        native = Native(self.library_path)
        native_forecast = native.function(
            "faustus_projection_stock_forecast",
            ctypes.c_void_p,
            [
                ctypes.c_uint32,
                ctypes.POINTER(ctypes.c_uint32),
                ctypes.POINTER(FaustusStockData),
                ctypes.c_uint16,
                ctypes.c_uint16,
                ctypes.POINTER(ctypes.c_uint32),
            ],
        )
        addresses: list[tuple[int, int, int]] = []

        def capture(*arguments: object) -> object:
            history = cast(ctypes.Array[ctypes.c_uint32], arguments[1])
            stocks = cast(ctypes.Array[FaustusStockData], arguments[2])
            result = cast(ctypes.Array[ctypes.c_uint32], arguments[5])
            addresses.append(
                (
                    ctypes.addressof(history),
                    ctypes.addressof(stocks),
                    ctypes.addressof(result),
                )
            )

            return native_forecast(*arguments)

        with (
            memoryview(output)[1:9] as view,
            patch.object(self.library, "_forecast", side_effect=capture),
        ):
            self.library.faustus_projection_stock_forecast(
                0,
                self.history,
                self.stocks,
                2,
                4,
                view,
                copy_inputs=False,
            )

        self.assertEqual(list(output), [987, *self.expected, 987])
        self.assertEqual(
            addresses,
            [
                (
                    self.history.buffer_info()[0],
                    ctypes.addressof(self.stocks),
                    output.buffer_info()[0] + output.itemsize,
                ),
            ],
        )

    def test_list_and_readonly_inputs_can_be_converted(self) -> None:
        output = array.array("I", [0] * 8)

        with memoryview(self.history).toreadonly() as readonly:
            for history in (list(self.history), readonly):
                with self.subTest(history=type(history)):
                    self.library.faustus_projection_stock_forecast(
                        0,
                        history,
                        list(self.stocks),
                        2,
                        4,
                        output,
                    )

                    self.assertEqual(list(output), self.expected)

    def test_copy_inputs_false_rejects_conversions(self) -> None:
        output = array.array("I", [0] * 8)

        with memoryview(self.history).toreadonly() as readonly:
            cases = [
                (list(self.history), self.stocks),
                (readonly, self.stocks),
                (self.history, list(self.stocks)),
            ]

            for history, stocks in cases:
                with (
                    self.subTest(history=type(history), stocks=type(stocks)),
                    self.assertRaises(TypeError),
                ):
                    self.library.faustus_projection_stock_forecast(
                        0,
                        history,
                        stocks,
                        2,
                        4,
                        output,
                        copy_inputs=False,
                    )

    def test_ctypes_arrays(self) -> None:
        history = (ctypes.c_uint32 * len(self.history))(*self.history)
        output = (ctypes.c_uint32 * 8)()

        self.library.faustus_projection_stock_forecast(
            0,
            history,
            self.stocks,
            2,
            4,
            output,
            copy_inputs=False,
        )

        self.assertEqual(list(output), self.expected)

    def test_error_chain_survives_pool_reset_and_subsequent_failures(self) -> None:
        output = array.array("I", [987] * 8)
        self.stocks[1].history_size = 0

        with self.assertRaises(NativeError) as captured:
            self.forecast(output)

        error = captured.exception
        cause = error.cause
        self.assertIsNotNone(cause)
        assert cause is not None

        snapshot = (error.code, error.message, cause.code, cause.message)
        self.assertNotEqual(error.code, cause.code)
        self.assertGreater(error.native_line, 0)
        self.assertTrue(error.native_file)
        self.assertEqual(list(output), [987] * 8)

        native = Native(self.library_path)
        reset = native.function("nexus_program_errors_pool_reset", None, [])
        _ = reset()
        self.stocks[1].history_size = 2

        for _ in range(20):
            with self.assertRaises(NativeError):
                self.forecast(output, periods=0)

        self.assertEqual(
            (error.code, error.message, cause.code, cause.message), snapshot
        )
        self.forecast(output)
        self.assertEqual(list(output), self.expected)

    def test_native_validation_leaves_output_unchanged(self) -> None:
        for variant, periods in ((1, 4), (0, 0)):
            with self.subTest(variant=variant, periods=periods):
                output = array.array("I", [987] * 8)

                with self.assertRaises(NativeError):
                    self.forecast(output, variant, periods)

                self.assertEqual(list(output), [987] * 8)

    def test_zero_stocks_and_empty_history_produce_native_errors(self) -> None:
        output = array.array("I", [987] * 8)

        with self.assertRaises(NativeError):
            self.library.faustus_projection_stock_forecast(0, [], [], 0, 4, output)

        with self.assertRaises(NativeError):
            self.library.faustus_projection_stock_forecast(
                0,
                [],
                [FaustusStockData(0, 0)],
                1,
                4,
                output,
            )

        self.assertEqual(list(output), [987] * 8)

    def test_scalar_ranges(self) -> None:
        cases = [
            (-1, 4, OverflowError),
            (0, 65536, OverflowError),
            (0, 1.5, TypeError),
            (True, 4, TypeError),
        ]

        for variant, periods, error in cases:
            with (
                self.subTest(variant=variant, periods=periods),
                self.assertRaises(error),
            ):
                self.forecast(array.array("I", [0] * 8), variant, periods)

        with self.assertRaises(OverflowError):
            _ = FaustusStockData(-1, 3)

        with self.assertRaises(OverflowError):
            self.library.faustus_projection_stock_forecast(
                0, self.history, self.stocks, 65536, 4, []
            )

    def test_invalid_output_buffers(self) -> None:
        readonly = memoryview(array.array("I", [0] * 8)).toreadonly()
        strided = memoryview(array.array("I", [0] * 16))[::2]
        misaligned = memoryview(bytearray(33))[1:].cast("I")
        cases = [
            (array.array("I", [0] * 7), ValueError),
            ([0] * 8, TypeError),
            (readonly, TypeError),
            (strided, TypeError),
            (misaligned, ValueError),
            (array.array("f", [0] * 8), TypeError),
            (bytearray(32), TypeError),
            (None, ValueError),
        ]

        try:
            for output, error in cases:
                with (
                    self.subTest(output=type(output), error=error),
                    self.assertRaises(error),
                ):
                    self.forecast(output)
        finally:
            misaligned.release()
            strided.release()
            readonly.release()

    def test_history_and_descriptor_bounds(self) -> None:
        output = array.array("I", [987] * 8)

        with self.assertRaises(ValueError):
            self.library.faustus_projection_stock_forecast(
                0,
                self.history,
                (FaustusStockData * 1)(),
                2,
                4,
                output,
            )

        self.stocks[1].history_start_offset = 7

        with self.assertRaisesRegex(ValueError, "extends past"):
            self.forecast(output)

        for history, error in (
            ([-1], OverflowError),
            ([1 << 32], OverflowError),
            ([1.5], TypeError),
        ):
            with self.subTest(history=history), self.assertRaises(error):
                self.library.faustus_projection_stock_forecast(
                    0,
                    history,
                    [FaustusStockData(0, 1)],
                    1,
                    4,
                    output,
                )

        self.assertEqual(list(output), [987] * 8)

    def test_overlapping_history_and_output_are_rejected(self) -> None:
        values = array.array("I", [10, 20, 30, 987, 987, 987])
        original = list(values)
        stocks = (FaustusStockData * 1)(FaustusStockData(0, 3))

        with (
            memoryview(values)[:3] as history,
            memoryview(values)[2:] as output,
            self.assertRaisesRegex(ValueError, "overlaps stock_history"),
        ):
            self.library.faustus_projection_stock_forecast(
                0, history, stocks, 1, 4, output
            )

        self.assertEqual(list(values), original)

    def test_overlapping_descriptors_and_output_are_rejected(self) -> None:
        with (
            memoryview(self.stocks).cast("B").cast("I") as output,
            self.assertRaisesRegex(ValueError, "overlaps stocks"),
        ):
            self.library.faustus_projection_stock_forecast(
                0,
                self.history,
                self.stocks,
                2,
                2,
                output,
            )

    def test_mapped_buffer_lifetime_and_disjoint_regions(self) -> None:
        with (
            mmap.mmap(-1, 28) as mapping,
            memoryview(mapping)[:12].cast("I") as history,
            memoryview(mapping)[12:].cast("I") as output,
        ):
            history[:] = array.array("I", [10, 20, 30])
            stocks = (FaustusStockData * 1)(FaustusStockData(0, 3))

            self.library.faustus_projection_stock_forecast(
                0,
                history,
                stocks,
                1,
                4,
                output,
                copy_inputs=False,
            )

            self.assertEqual(list(output), [40, 50, 60, 70])

    def test_named_shared_memory_in_spawned_process(self) -> None:
        segment = SharedMemory(create=True, size=28)

        try:
            buffer = segment.buf
            assert buffer is not None

            with buffer.cast("I") as values:
                values[:] = array.array("I", [10, 20, 30, 987, 987, 987, 987])

            process = multiprocessing.get_context("spawn").Process(
                target=shared_forecast,
                args=(segment.name, self.library_path),
            )
            process.start()

            try:
                process.join(timeout=20)
                self.assertFalse(
                    process.is_alive(), "shared-memory forecast worker timed out"
                )
                self.assertEqual(process.exitcode, 0)

                with buffer.cast("I") as values:
                    self.assertEqual(list(values), [10, 20, 30, 40, 50, 60, 70])
            finally:
                if process.is_alive():
                    process.terminate()
                    process.join()

                process.close()
        finally:
            segment.close()
            segment.unlink()

    def test_saved_exceptions_do_not_keep_mapped_buffers_exported(self) -> None:
        errors: list[Exception] = []

        for variant, history_size in ((1, 3), (0, 4)):
            with (
                mmap.mmap(-1, 28) as mapping,
                memoryview(mapping)[:12].cast("I") as history,
                memoryview(mapping)[12:].cast("I") as output,
            ):
                history[:] = array.array("I", [10, 20, 30])
                stocks = (FaustusStockData * 1)(FaustusStockData(0, history_size))

                try:
                    self.library.faustus_projection_stock_forecast(
                        variant,
                        history,
                        stocks,
                        1,
                        4,
                        output,
                        copy_inputs=False,
                    )
                except (NativeError, ValueError) as error:
                    errors.append(error)
                else:
                    self.fail("The invalid forecast should fail")

        self.assertEqual(len(errors), 2)
        self.assertIsInstance(errors[0], NativeError)
        self.assertIsInstance(errors[1], ValueError)

    def test_separate_instances_can_run_from_multiple_threads(self) -> None:
        def forecast(index: int) -> list[int]:
            library = Library(self.library_path)
            output = array.array("I", [0] * 8)

            if index % 2:
                with self.assertRaises(NativeError):
                    library.faustus_projection_stock_forecast(
                        1, self.history, self.stocks, 2, 4, output
                    )

            library.faustus_projection_stock_forecast(
                0, self.history, self.stocks, 2, 4, output
            )

            return list(output)

        with ThreadPoolExecutor(max_workers=4) as executor:
            results = list(executor.map(forecast, range(16)))

        self.assertEqual(results, [self.expected] * 16)

    def test_incompatible_native_binding_is_rejected_at_load(self) -> None:
        with (
            patch("faustus._abi.Native.function", return_value=lambda: 0),
            self.assertRaisesRegex(ImportError, "Unsupported Faustus binding ABI"),
        ):
            _ = Library(self.library_path)

        with (
            patch(
                "faustus._abi.Native.function", side_effect=AttributeError("missing")
            ),
            self.assertRaisesRegex(ImportError, "Rebuild Faustus"),
        ):
            _ = Library(self.library_path)


if __name__ == "__main__":
    _ = unittest.main()
