"""Exercise the generated binding against the real Faustus shared library."""
import array
import ctypes
import importlib.util
from pathlib import Path
import sys
import unittest

binding_path, library_path = map(Path, sys.argv[1:3])
spec = importlib.util.spec_from_file_location('faustus', binding_path)
faustus = importlib.util.module_from_spec(spec)
spec.loader.exec_module(faustus)
sys.argv = sys.argv[:1]


class BindingsTest(unittest.TestCase):
    def setUp(self):
        self.library = faustus.Library(library_path)
        self.history = array.array('I', [111, 10, 20, 30, 999, 100, 80, 222])
        self.stocks = (faustus.FaustusStockData * 2)(
            faustus.FaustusStockData(1, 3), faustus.FaustusStockData(5, 2))

    def forecast(self, output, variant=0, periods=4):
        return self.library.faustus_projection_stock_forecast(
            variant, self.history, self.stocks, 2, periods, output)

    def test_borrows_writable_output_and_reads_offsets(self):
        output = array.array('I', [987] * 10)
        view = memoryview(output)[1:9]
        self.assertIsNone(self.forecast(view))
        self.assertEqual(list(output), [987, 40, 50, 60, 70, 60, 40, 20, 0, 987])

    def test_list_input_and_readonly_input_conversion(self):
        output = array.array('I', [0] * 8)
        for history in [list(self.history), memoryview(self.history).toreadonly()]:
            self.library.faustus_projection_stock_forecast(0, history, self.stocks, 2, 4, output)
            self.assertEqual(list(output), [40, 50, 60, 70, 60, 40, 20, 0])

    def test_error_chain_is_an_owned_snapshot(self):
        output = array.array('I', [987] * 8)
        self.stocks[1].history_size = 0
        with self.assertRaises(faustus.NativeError) as captured:
            self.forecast(output)
        error = captured.exception
        self.assertIsNotNone(error.cause)
        snapshot = (error.code, error.message, error.cause.code, error.cause.message)
        self.assertNotEqual(error.code, error.cause.code)
        self.assertEqual(list(output), [987] * 8)
        self.stocks[1].history_size = 2
        for _ in range(20):
            with self.assertRaises(faustus.NativeError):
                self.forecast(output, periods=0)
        self.assertEqual((error.code, error.message, error.cause.code, error.cause.message), snapshot)
        self.forecast(output)

    def test_native_errors_propagate(self):
        for variant, periods in [(1, 4), (0, 0)]:
            with self.subTest(variant=variant, periods=periods):
                with self.assertRaises(faustus.NativeError):
                    self.forecast(array.array('I', [0] * 8), variant, periods)

    def test_lengths_mutability_and_scalar_ranges_are_checked(self):
        for output, error in [(array.array('I', [0] * 7), ValueError),
                              ([0] * 8, TypeError),
                              (memoryview(array.array('I', [0] * 8)).toreadonly(), TypeError),
                              (array.array('f', [0] * 8), TypeError),
                              (None, ValueError)]:
            with self.subTest(output=type(output)):
                with self.assertRaises(error):
                    self.forecast(output)
        with self.assertRaises(OverflowError):
            self.forecast(array.array('I', [0] * 8), variant=-1)
        with self.assertRaises(OverflowError):
            self.forecast(array.array('I', [0] * 8), periods=65536)
        with self.assertRaises(TypeError):
            self.forecast(array.array('I', [0] * 8), periods=1.5)
        with self.assertRaises(ValueError):
            self.library.faustus_projection_stock_forecast(
                0, self.history, (faustus.FaustusStockData * 1)(), 2, 4, array.array('I', [0] * 8))

    def test_direct_ctypes_arrays(self):
        history = (ctypes.c_uint32 * len(self.history))(*self.history)
        output = (ctypes.c_uint32 * 8)()
        self.library.faustus_projection_stock_forecast(0, history, self.stocks, 2, 4, output)
        self.assertEqual(list(output), [40, 50, 60, 70, 60, 40, 20, 0])

    def test_layout_and_fingerprint_mismatches_fail_before_calls(self):
        old_layouts = faustus._LAYOUTS
        try:
            faustus._LAYOUTS = [('wrong size', 123)]
            with self.assertRaisesRegex(ImportError, 'ABI mismatch'):
                faustus.Library(library_path)
        finally:
            faustus._LAYOUTS = old_layouts
        with self.assertRaisesRegex(ImportError, 'fingerprints differ'):
            faustus._load(library_path, 'faustus', 'faustus_bindings_abi_get', 0, [])
        with self.assertRaisesRegex(ImportError, 'no Janus ABI probe'):
            faustus._load(library_path, 'faustus', 'missing_abi_symbol', 0, [])


if __name__ == '__main__':
    unittest.main()
