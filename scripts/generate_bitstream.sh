#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FPGA_BUILD_DIR:-$repo_root/build/fpga}"
platform="${PLATFORM:-xilinx_u280_gen3x16_xdma_1_202211_1}"
xo="${XO:-$build_dir/hybrid_spgemm.xo}"
xclbin="${XCLBIN:-$build_dir/hybrid_spgemm.xclbin}"
jobs="${JOBS:-4}"

command -v v++ >/dev/null || {
  echo "v++ was not found. Source the Vitis 2022.2 settings script." >&2
  exit 1
}
if [[ ! -s "$xo" ]]; then
  "$repo_root/scripts/run_hls_synth.sh"
fi

mkdir -p "$build_dir/logs" "$build_dir/reports"
floorplan="$(readlink -f "$repo_root/scripts/place_local_merge.tcl")"
diagnostics="$(readlink -f "$repo_root/scripts/capture_postplace_diagnostics.tcl")"
export TAPA_SHARD_LAYOUT="${TAPA_SHARD_LAYOUT:-0_3_5}"

v++ -l -t hw \
  --platform "$platform" \
  --config "$repo_root/hbm_config.ini" \
  --vivado.synth.jobs "$jobs" \
  --vivado.impl.jobs "$jobs" \
  --vivado.prop run.impl_1.STEPS.PLACE_DESIGN.ARGS.DIRECTIVE=SSI_SpreadLogic_high \
  --vivado.prop run.impl_1.STEPS.OPT_DESIGN.TCL.PRE="$floorplan" \
  --vivado.prop run.impl_1.STEPS.PHYS_OPT_DESIGN.IS_ENABLED=true \
  --vivado.prop run.impl_1.STEPS.PHYS_OPT_DESIGN.ARGS.DIRECTIVE=AggressiveExplore \
  --vivado.prop run.impl_1.STEPS.PHYS_OPT_DESIGN.TCL.PRE="$diagnostics" \
  --vivado.prop run.impl_1.STEPS.ROUTE_DESIGN.ARGS.DIRECTIVE=Explore \
  --vivado.prop run.impl_1.STEPS.POST_ROUTE_PHYS_OPT_DESIGN.IS_ENABLED=true \
  --vivado.prop run.impl_1.STEPS.POST_ROUTE_PHYS_OPT_DESIGN.ARGS.DIRECTIVE=AggressiveExplore \
  "$xo" \
  --temp_dir "$build_dir/_x" \
  --log_dir "$build_dir/logs" \
  --report_dir "$build_dir/reports" \
  -o "$xclbin"

echo "Bitstream: $xclbin"
