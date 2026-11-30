#!/bin/bash
# Host test of tools/gpu-identity-table.py on SYNTHETIC logs (no device files, nothing executed). Needs python3 only.
set -u
cd "$(dirname "$0")/.."
python3 -I tools/gpu-identity-table-test.py && echo "gpu-identity-table-test: PASS" || { echo "gpu-identity-table-test: FAIL"; exit 1; }
