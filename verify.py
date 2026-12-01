"""Run all self-contained host examples and check the archived hardware results."""

from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parent


def main():
    checks = (
        ("Static FP16 projection", ["examples/static-projection/demo.py"]),
        ("Four-stream linker", ["codegen/demo.py"]),
        ("AOT40 hardware returns", ["evidence/aot40/verify.py"]),
        ("Cache lifecycle", ["-m", "unittest", "discover", "-s", "examples/aot37-cache/tests"]),
        ("Exact GELU and weight placement", ["experiments/verify.py"]),
    )
    for title, command in checks:
        print(f"\n{title}", flush=True)
        subprocess.run([sys.executable, "-B", *command], cwd=ROOT, check=True)
    print("\nAll offline checks passed.")


if __name__ == "__main__":
    main()
