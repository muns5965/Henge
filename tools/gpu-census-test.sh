#!/bin/bash
# Host test for tools/gpu-census.py (classification incl. fence_unfinished, staged success-rate summary) on SYNTHETIC logs.
# Usage: tools/gpu-census-test.sh   (python3 only; uses private temp dirs that are removed on exit)
set -eu
cd "$(dirname "$0")/.."
python3 -I tools/gpu-census-test.py
