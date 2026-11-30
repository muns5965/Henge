#!/bin/bash
# Synthetic-log unit tests of tools/gpu_exec_verdict.py (execution verdict rules). No device, no VM. Usage: tools/gpu-exec-verdict-test.sh
cd "$(dirname "$0")/.." && python3 -I tests/test_gpu_exec_verdict.py && echo "GPU EXEC VERDICT TEST OK" || { echo "GPU EXEC VERDICT TEST FAILED"; exit 1; }
