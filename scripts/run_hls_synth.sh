#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FPGA_BUILD_DIR:-$repo_root/build/fpga}"
platform="${PLATFORM:-xilinx_u280_gen3x16_xdma_1_202211_1}"
clock_period="${CLOCK_PERIOD:-6.25}"
jobs="${JOBS:-4}"
output="${XO:-$build_dir/hybrid_spgemm.xo}"

if [[ -n "${TAPA_ROOT:-}" ]]; then
  export PATH="$TAPA_ROOT/bin:$PATH"
  export LD_LIBRARY_PATH="$TAPA_ROOT/lib:${LD_LIBRARY_PATH:-}"
fi
command -v tapa >/dev/null || {
  echo "tapa was not found. Install TAPA or set TAPA_ROOT." >&2
  exit 1
}

mkdir -p "$build_dir"
tapa compile \
  --top adaptive_hbm_unified_real_hbm_tapa \
  --platform "$platform" \
  --clock-period "$clock_period" \
  --jobs "$jobs" \
  --keep-hls-work-dir \
  -f "$repo_root/src/kernel/components/unified_real_hbm/adaptive_hbm_unified_real_hbm_tapa.cpp" \
  -o "$output" \
  2>&1 | tee "$build_dir/tapa_compile.log"

echo "FPGA object: $output"
