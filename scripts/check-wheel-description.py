"""Fail if a wheel omits its long package description."""

from email import policy
from email.parser import BytesParser
from pathlib import Path
import sys
from zipfile import ZipFile


def main():
    if len(sys.argv) == 2 and sys.argv[1] in ("-h", "--help"):
        print("usage: check-wheel-description.py WHEEL")
        return
    if len(sys.argv) != 2:
        raise SystemExit("usage: check-wheel-description.py WHEEL")
    wheel = Path(sys.argv[1])
    with ZipFile(wheel) as archive:
        metadata, = [name for name in archive.namelist() if name.endswith(".dist-info/METADATA")]
        message = BytesParser(policy=policy.default).parsebytes(archive.read(metadata))
    description = message.get_payload()
    if message.get("Description-Content-Type") != "text/markdown" or not description.strip():
        raise SystemExit(f"{wheel.name}: missing Markdown long description")
    print(f"{wheel.name}: Markdown long description is present")


if __name__ == "__main__":
    main()
