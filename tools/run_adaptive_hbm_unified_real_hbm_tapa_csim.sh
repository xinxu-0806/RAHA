#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tapa_root="$repo_root/tools/tapa_local/usr"
build_dir="$repo_root/build/adaptive_hbm_unified_real_hbm_tapa_csim"

export XILINX_VITIS=/data/home/xuxin/Xilinx/Vitis/2022.2
export XILINX_VIVADO=/data/home/xuxin/Xilinx/Vivado/2022.2
export XILINX_HLS=/data/home/xuxin/Xilinx/Vitis_HLS/2022.2
export PATH="$tapa_root/bin:$XILINX_HLS/bin:$XILINX_VITIS/bin:$XILINX_VIVADO/bin:$PATH"
export LD_LIBRARY_PATH="$tapa_root/lib:${LD_LIBRARY_PATH:-}"
export TAPA_CONCURRENCY="${TAPA_CONCURRENCY:-4}"

mkdir -p "$build_dir"
top="$repo_root/src/adaptive_hbm_tapa/experimental/unified_real_hbm/adaptive_hbm_unified_real_hbm_tapa.cpp"
testbench="$repo_root/src/adaptive_hbm_tapa/experimental/unified_real_hbm/adaptive_hbm_unified_real_hbm_tapa_tb.cpp"

# The top translation unit contains large software-only task frames.  GCC's
# split-stack prologue is unsafe for those TAPA coroutine frames, while the
# test driver benefits from split stacks.  Compile the two units separately;
# this affects CSim only and does not change synthesized storage or RTL.
tapa g++ -- "$top" -O2 -fno-split-stack -c -o "$build_dir/top.o"
tapa g++ -- "$testbench" -O2 -fsplit-stack -c -o "$build_dir/testbench.o"
tapa g++ -- "$build_dir/top.o" "$build_dir/testbench.o" \
  -O2 -fsplit-stack -o "$build_dir/test"
"$build_dir/test" 2>&1 | tee "$build_dir/run.log"
