#!/usr/bin/env python3
import argparse
from datetime import date
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile
from urllib.request import Request, urlopen


def published_names():
    names = set()
    for collection, field in (("tags", "name"), ("releases", "tag_name")):
        page = 1
        while True:
            url = (f"https://api.github.com/repos/Unjammer/PZ_Mapping_Tools/{collection}"
                   f"?per_page=100&page={page}")
            with urlopen(Request(url, headers={"User-Agent": "PZTools-build"}), timeout=15) as response:
                items = json.load(response)
            names.update(item[field] for item in items)
            if len(items) < 100:
                break
            page += 1
    return names


def suffix_number(suffix):
    value = 0
    for c in suffix:
        value = value * 26 + ord(c) - ord("a") + 1
    return value or 1


def next_suffix(number):
    result = ""
    while number:
        number, letter = divmod(number - 1, 26)
        result = chr(ord("a") + letter) + result
    return result


def main():
    parser = argparse.ArgumentParser(description="Select the local calendar date for a PZTools build.")
    parser.add_argument("--next", action="store_true", help="Designate a further build on the same day.")
    args = parser.parse_args()
    header = Path(__file__).resolve().parents[1] / "shared/pztoolsbuild.h"
    data = header.read_bytes()
    declaration = re.search(rb'^#define PZTOOLS_BUILD_ID "(\d{8}[a-z]*)"', data, re.MULTILINE)
    if not declaration:
        parser.error(f"Invalid build identifier in {header}")
    current = declaration[1].decode("ascii")
    today = date.today().strftime("%Y%m%d")
    if current.startswith(today) and not args.next:
        print(current)
        return

    root = header.parents[1]
    names = set()
    if shutil.which("git"):
        local = subprocess.run(["git", "-C", str(root), "tag", "--list"], capture_output=True, text=True)
        names.update(local.stdout.splitlines())
    try:
        names.update(published_names())
    except (OSError, ValueError) as error:
        parser.exit(1, f"Could not check published PZTools build identifiers: {error}\n")
    names.add(current)
    pattern = re.compile(rf"(?:^|[^0-9])(?:{today}|{today[2:]})([a-z]*)$", re.IGNORECASE)
    used = [suffix_number(match[1].lower()) for name in names if (match := pattern.search(name))]
    identifier = today + (next_suffix(max(used) + 1) if used else "")
    first, last = declaration.span(1)
    with tempfile.NamedTemporaryFile(dir=header.parent, delete=False) as output:
        temporary = Path(output.name)
        output.write(data[:first] + identifier.encode("ascii") + data[last:])
    try:
        os.chmod(temporary, stat.S_IMODE(header.stat().st_mode))
        os.replace(temporary, header)
    finally:
        temporary.unlink(missing_ok=True)
    print(identifier)


if __name__ == "__main__":
    main()
