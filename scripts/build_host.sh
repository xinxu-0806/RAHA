#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
xrt_root="${XILINX_XRT:-/opt/xilinx/xrt}"
output="${HOST_EXE:-$repo_root/build/host/hybrid_spgemm}"

[[ -f "$xrt_root/include/xrt/xrt_bo.h" ]] || {
  echo "XRT headers not found under $xrt_root" >&2
  echo "Set XILINX_XRT to the XRT installation directory." >&2
  exit 1
}

mkdir -p "$(dirname "$output")"
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror \
  -I"$repo_root/host" -I"$repo_root/src" -I"$xrt_root/include" \
  "$repo_root/host/hybrid_spgemm_host.cpp" \
  -L"$xrt_root/lib" -Wl,-rpath,"$xrt_root/lib" \
  -lxrt_coreutil -pthread -o "$output"

echo "Host application: $output"
