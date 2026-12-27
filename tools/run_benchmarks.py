#!/usr/bin/env python3
"""
Benchmark runner automation script for Onyx.
"""

import subprocess
import sys

def main():
    if len(sys.argv) == 2 and sys.argv[1] in ("-h", "--help"):
        print("Usage: run_benchmarks.py")
        return
    if len(sys.argv) != 1:
        raise SystemExit("Usage: run_benchmarks.py")
    print("Building Onyx in Release mode...")
    subprocess.run(["make", "build"], check=True)

    print("\nExecuting Onyx Performance Benchmarks:\n")
    res = subprocess.run(["./build/onyx-bench"])
    sys.exit(res.returncode)

if __name__ == "__main__":
    main()
