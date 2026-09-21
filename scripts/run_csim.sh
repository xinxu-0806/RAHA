#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${CSIM_BUILD_DIR:-$repo_root/build/csim}"

if [[ -n "${TAPA_ROOT:-}" ]]; then
  export PATH="$TAPA_ROOT/bin:$PATH"
  export LD_LIBRARY_PATH="$TAPA_ROOT/lib:${LD_LIBRARY_PATH:-}"
fi
command -v tapa >/dev/null || {
  echo "tapa was not found. Install TAPA or set TAPA_ROOT." >&2
  exit 1
}

top="$repo_root/src/kernel/components/unified_real_hbm/adaptive_hbm_unified_real_hbm_tapa.cpp"
testbench="$repo_root/src/kernel/components/unified_real_hbm/adaptive_hbm_unified_real_hbm_tapa_tb.cpp"

mkdir -p "$build_dir"
export TAPA_CONCURRENCY="${TAPA_CONCURRENCY:-4}"

# The kernel and testbench use different split-stack settings because the
# software model creates unusually large coroutine frames.
tapa g++ -- "$top" -O2 -fno-split-stack -c -o "$build_dir/kernel.o"
tapa g++ -- "$testbench" -O2 -fsplit-stack -c -o "$build_dir/testbench.o"
tapa g++ -- "$build_dir/kernel.o" "$build_dir/testbench.o" \
  -O2 -fsplit-stack -o "$build_dir/hybrid_spgemm_csim"
"$build_dir/hybrid_spgemm_csim" 2>&1 | tee "$build_dir/run.log"
