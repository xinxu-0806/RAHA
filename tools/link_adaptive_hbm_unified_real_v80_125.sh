#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
run_tag="${TAPA_LINK_RUN_TAG:-unified_real_hbm_v80_125_slr035}"
xo="${TAPA_LINK_XO:-$repo_root/build/adaptive_hbm_unified_real_hbm_tapa_v80_xo/adaptive_hbm_unified_real_hbm_tapa_u280.xo}"
xclbin="${TAPA_LINK_XCLBIN:-$repo_root/u280/adaptive_hbm/adaptive_hbm_${run_tag}.xclbin}"
temp_dir="${TAPA_LINK_TEMP_DIR:-$repo_root/u280/adaptive_hbm/_x_${run_tag}}"

# 0/3/5 is the placement that closed 125 MHz timing for v80.  The generic
# linker remains available for experiments through the same environment
# variables, but these defaults reproduce the released checkpoint.
TAPA_LINK_XO="$xo" \
TAPA_LINK_XCLBIN="$xclbin" \
TAPA_LINK_RUN_TAG="$run_tag" \
TAPA_LINK_TEMP_DIR="$temp_dir" \
TAPA_LINK_CONFIG="$repo_root/src/u280_unified_real_hbm_v17_embedded_cmd_125.cfg" \
TAPA_IMPL_OPT_PRE_TCL="$repo_root/tools/place_tapa_local_merge_balanced_slr_20260828.tcl" \
TAPA_SHARD_LAYOUT="${TAPA_SHARD_LAYOUT:-0_3_5}" \
TAPA_PLACE_DIRECTIVE="${TAPA_PLACE_DIRECTIVE:-SSI_SpreadLogic_high}" \
TAPA_PHYSOPT_DIRECTIVE="${TAPA_PHYSOPT_DIRECTIVE:-AggressiveExplore}" \
TAPA_ROUTE_DIRECTIVE="${TAPA_ROUTE_DIRECTIVE:-Explore}" \
POST_ROUTE_PHYS_OPT="${POST_ROUTE_PHYS_OPT:-1}" \
  exec "$repo_root/tools/link_adaptive_hbm_tapa_parallel_u280_160.sh" "$@"
