# FPGA kernel

The synthesis top is
`kernel/components/unified_real_hbm/adaptive_hbm_unified_real_hbm_tapa.cpp`.
It assembles the complete design as one TAPA task graph.

| Path | Role |
| --- | --- |
| `kernel/adaptive_hbm_tapa_scalable_windowed.cpp` | Eight HBM readers and channel-local merge stages. |
| `kernel/components/merge_allocator8/` | Work-aware 1/2/4/8-leaf row allocator. |
| `kernel/components/merge_forward_tree8/` | Parallel MERGE forwarding tree. |
| `kernel/components/segmented8_shared/` | Shared segmented pre-reduction. |
| `kernel/components/unified_dense_dual_context/` | Banked dual-context DENSE accumulator. |
| `kernel/components/unified_adaptive_full_output/` | MERGE/DENSE integration and four-port CSR output. |
| `adaptive_hbm/adaptive_hbm_route_word.h` | Route-word ABI shared with the Host. |

Use `make csim` for the directed software model and `make xo` for synthesis.
