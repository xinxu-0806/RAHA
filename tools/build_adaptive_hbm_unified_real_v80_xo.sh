#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${TAPA_BUILD_DIR:-$repo_root/build/adaptive_hbm_unified_real_hbm_tapa_v80_xo}"

# The board kernel runs at 125 MHz.  Keeping the HLS export target at 6.25 ns
# matches the XO used by the timing-closed v80 implementation and leaves the
# final platform clock to the Vitis link configuration.
TAPA_BUILD_DIR="$build_dir" \
TAPA_CLOCK_PERIOD="${TAPA_CLOCK_PERIOD:-6.25}" \
  exec "$repo_root/tools/run_adaptive_hbm_unified_real_hbm_tapa_compile.sh"
