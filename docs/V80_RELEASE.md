# v80 release checkpoint

This is the source checkpoint corresponding to the timing-closed U280 v80
implementation.  It preserves the 1/2/4/8-leaf buddy allocator, seven parallel
heavy-merge nodes, all 15 early exits, eight HBM B readers, the DENSE path, and
the shared four-port CSR writer.

## Board-verified implementation

- Target: Xilinx Alveo U280
- Kernel top: `adaptive_hbm_unified_real_hbm_tapa`
- SLR shard layout: `0/3/5`
- Final setup timing: WNS `+0.005 ns`, TNS `0 ns`
- Final hold timing: WHS `+0.006 ns`, THS `0 ns`
- XCLBIN SHA256: `59bd48366e6f59aaebf0521a7f906c9fe4a05b550193779fd85cde00aa63907a`
- XO SHA256: `b0f8359e89534d2aece2498b536025beef2d2e94e7653dbd653ae335863c7d65`

Generated XO/XCLBIN/DCP products are intentionally not stored in Git.

The three FPGA sources frozen into that XCLBIN have these SHA256 values:

```text
639a03ab42ef9102811f7660a88dbf64b5bf9faa439efb371f993a4b7f904a69  src/kernel/components/unified_adaptive_full_output/adaptive_hbm_unified_adaptive_full_output_tapa.cpp
25d95d7eada9e0f8b00b230c3a7b3279df74a86d4976b60ec48b4da9a3cd0e3c  src/kernel/components/unified_real_hbm/adaptive_hbm_unified_real_hbm_tapa.cpp
3d39478f017186c87d4413f1a6c35886d7deea8605dbc40d971294e578c06d03  src/kernel/adaptive_hbm_tapa_scalable_windowed.cpp
```

The Host sources under `host/` retain the same RPC1/kernel ABI and also
include later Host-only capacity, verification, diagnostics, and selector
improvements.  They do not change the v80 FPGA datapath.

## Build order

1. Install TAPA, Vitis/Vivado 2022.2, XRT, and the U280 2022.1 platform.
2. Source the Vitis and XRT setup scripts. Set `TAPA_ROOT` and `PLATFORM` when
   the tools or U280 platform are not already discoverable.
3. Run `make csim`.
4. Run `make xo`.
5. Run `make xclbin` from a persistent terminal or batch session;
   implementation can take several hours.
6. Run `make host`.

The bitstream script selects the released HBM mapping and timing-closing
`0/3/5` SLR placement. Its output remains under the ignored `build/`
directory.
