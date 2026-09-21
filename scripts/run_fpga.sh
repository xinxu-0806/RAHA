#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
matrix="${1:-${MATRIX:-$repo_root/data/sample.mtx}}"
host="${HOST_EXE:-$repo_root/build/host/hybrid_spgemm}"
xclbin="${XCLBIN:-$repo_root/build/fpga/hybrid_spgemm.xclbin}"
device="${DEVICE:-auto}"
result="${RESULT:-$repo_root/build/results.csv}"
reps="${REPS:-3}"
xrt_root="${XILINX_XRT:-/opt/xilinx/xrt}"

[[ -x "$host" ]] || "$repo_root/scripts/build_host.sh"
[[ -s "$xclbin" ]] || {
  echo "Bitstream not found: $xclbin" >&2
  echo "Run make xclbin, or set XCLBIN to an existing compatible file." >&2
  exit 1
}
[[ -s "$matrix" ]] || { echo "Matrix not found: $matrix" >&2; exit 1; }
[[ "$reps" =~ ^[1-9][0-9]*$ ]] || {
  echo "REPS must be a positive integer." >&2
  exit 1
}

mkdir -p "$(dirname "$result")"
export LD_LIBRARY_PATH="$xrt_root/lib:${LD_LIBRARY_PATH:-}"
exec "$host" "$xclbin" "$device" "$matrix" "$result" "$reps"
