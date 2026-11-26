"""Build the native target, display comparisons, and run the Python tests."""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import unittest
from pathlib import Path

from . import Faustus, FaustusError, ProjectionVariant
from .abi import library_name, workspace_root
from .reference import forecast_average_change as numpy_forecast


class TestbedArguments(argparse.Namespace):
    configuration: str = "Debug"
    build_dir: Path | None = None
    no_build: bool = False
    tests_only: bool = False


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    _ = parser.add_argument(
        "--configuration", choices=["Debug", "Release"], default="Debug"
    )
    _ = parser.add_argument(
        "--build-dir", type=Path, help="native CMake build directory"
    )
    _ = parser.add_argument(
        "--no-build", action="store_true", help="use an existing matching native build"
    )
    _ = parser.add_argument(
        "--tests-only", action="store_true", help="omit the demonstration output"
    )
    arguments = parser.parse_args(namespace=TestbedArguments())

    try:
        root = workspace_root()
        build_dir = arguments.build_dir or root / "build" / arguments.configuration
        build_dir = build_dir.expanduser().resolve()

        if not arguments.no_build:
            _ = subprocess.run(
                [
                    "cmake",
                    "-S",
                    str(root),
                    "-B",
                    str(build_dir),
                    f"-DCMAKE_BUILD_TYPE={arguments.configuration}",
                ],
                check=True,
            )

            _ = subprocess.run(
                [
                    "cmake",
                    "--build",
                    str(build_dir),
                    "--config",
                    arguments.configuration,
                    "--target",
                    "faustus",
                    "--parallel",
                    "4",
                ],
                check=True,
            )

        # The explicit build directory wins over an inherited library setting.
        library = build_dir / "lib" / library_name()
        os.environ["FAUSTUS_LIBRARY"] = str(library)
        client = Faustus(library)
        comparisons_match = True

        if not arguments.tests_only:
            print(f"\nFaustus native library: {client.library_path}", flush=True)
            print(
                "Current variant: average consecutive change, rounded and saturated to uint32.\n"
            )

            examples = [
                ("rising", [[10, 15, 20]], 4),
                ("falling / zero floor", [[9, 6, 3]], 4),
                ("single observation", [[42]], 3),
                ("halfway rounding", [[0, 0, 1]], 3),
                ("unequal history lengths", [[10, 20, 30], [100, 80]], 4),
                ("uint32 saturation", [[0, (1 << 32) - 1]], 3),
            ]

            for label, histories, periods in examples:
                native = client.forecast(
                    histories, periods, ProjectionVariant.AVERAGE_CHANGE
                )
                reference = numpy_forecast(histories, periods)
                matches = native == reference
                comparisons_match = comparisons_match and matches

                print(f"{label}: {histories}")
                print(f"  Faustus {native}")
                print(f"  NumPy   {reference}  {'MATCH' if matches else 'MISMATCH'}")

            print("\nNative error translation:")

            empty_history: list[int] = []

            try:
                _ = client.forecast_average_change([empty_history], 3)
            except FaustusError as error:
                print(f"  C NexusError -> Python FaustusError: {error}")

            print(flush=True)

        test_directory = Path(__file__).resolve().parents[2] / "tests"

        if not test_directory.is_dir():
            raise FileNotFoundError(
                "Run this development testbed from the Faustus source checkout"
            )

        suite = unittest.defaultTestLoader.discover(str(test_directory))
        result = unittest.TextTestRunner(verbosity=2).run(suite)

        return 0 if result.wasSuccessful() and comparisons_match else 1
    except (OSError, subprocess.CalledProcessError) as error:
        print(f"Faustus testbed: {error}", file=sys.stderr)

        return 1


if __name__ == "__main__":
    raise SystemExit(main())
