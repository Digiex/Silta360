#!/bin/bash
# updater.sh: the page's part of updating on this PC (tests/updater). No console.
set -e
S=$(cd "$(dirname "$0")/.." && pwd)
dotnet run --project "$S/tests/updater" 2>&1 | grep -v MSB3539 | tee /dev/stderr | tail -1 | grep -q '^PASS$'
