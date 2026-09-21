# RAHA: A Row-Adaptive SpGEMM Accelerator for HBM-Equipped FPGAs

Sparse--sparse matrix multiplication (SpGEMM) is a fundamental kernel in
scientific computing, graph processing, and machine learning. Although
high-bandwidth memory (HBM) enables highly concurrent partial-product
generation, SpGEMM output rows vary substantially in partial-product count and
column-index duplication. A single fixed accumulation method is therefore
inefficient across rows and workloads.

**RAHA** is a row-adaptive SpGEMM accelerator for HBM-equipped FPGAs. It uses
lightweight structural analysis to select a merge-based or dense accumulation
path for each output row, then executes both paths inside one unified FPGA
kernel.

## Key ideas

RAHA's design follows the paper's three contributions:

1. **Lightweight row analysis for low-overhead row-level method selection.**
   RAHA adapts analysis effort to row-characteristic ambiguity: a row-CR lower
   bound handles clear cases, while stratified HyperLogLog (HLL) sampling is
   applied only to rows that require further analysis.
2. **Tree-Aligned Subtree Allocation for merge rows.** RAHA assigns each row
   the smallest tree-aligned subtree that accommodates its merge fan-in,
   reducing idle merge nodes and increasing inter-row parallelism.
3. **Dependency-decoupled dense accumulation for high-duplication rows.**
   Packet-local reduction and phased accumulation break loop-carried
   read-modify-write (RMW) recurrences and sustain high accumulation
   throughput under high column-index duplication.

## Evaluation highlights

Across real sparse matrices, RAHA achieves the following geometric-mean
improvements reported in the paper:

| Baseline | Kernel/throughput speedup | Energy-efficiency improvement |
| --- | ---: | ---: |
| Li et al. (TCAD) | 11.76× | -- |
| AiSpGEMM | 2.16× | -- |
| Spaghetti | 1.24× | -- |
| Intel oneMKL | 4.88× | 35.8× |
| NVIDIA cuSPARSE | 1.48× | 3.64× |

**Keywords:** sparse--sparse matrix multiplication; row-adaptive accumulation;
high-bandwidth memory; FPGA; row compression ratio; HyperLogLog;
Tree-Aligned Subtree Allocation; dependency-decoupled dense accumulator.

This repository contains the XRT Host application, TAPA kernel, a small Matrix
Market input, and reproducible flows for C++ simulation, HLS synthesis,
bitstream generation, and execution on a Xilinx Alveo U280.

## Requirements

- [TAPA](https://github.com/UCLA-VAST/tapa)
- Xilinx Vitis/Vivado 2022.2
- Xilinx Runtime (XRT)
- U280 platform: `xilinx_u280_gen3x16_xdma_1_202211_1`
- A C++17 compiler and Python 3

Source the Vitis and XRT setup scripts before building. If TAPA is not already
on `PATH`, set `TAPA_ROOT` to the installation prefix that contains `bin/tapa`.
The platform name may be replaced by an `.xpfm` path through `PLATFORM`.

## Quick start

```bash
make help
make host
make dry-run MATRIX=data/sample.mtx
```

The dry run exercises matrix loading, row analysis, route selection, and HBM
packing without programming an FPGA. Results are written to
`build/results.csv`.

## C++ simulation

```bash
make csim
```

The directed TAPA testbench covers mixed MERGE/DENSE routing, long rows,
multi-fragment rows, and output reconstruction.

## HLS synthesis

```bash
make xo
```

The generated FPGA object is written to `build/fpga/hybrid_spgemm.xo`.
Override `CLOCK_PERIOD`, `JOBS`, or `PLATFORM` when needed.

## Generate the bitstream

```bash
./run_generate.sh
# equivalent: make xclbin
```

This links the kernel with the released U280 HBM/PLRAM mapping and the
timing-closing `0/3/5` local-merge SLR placement. The output is
`build/fpga/hybrid_spgemm.xclbin`. A full implementation can take several
hours.

## Run on the FPGA

```bash
./run_fpga.sh /path/to/square_matrix.mtx
```

The default device is `auto`, the default repetition count is 3, and results
are written to `build/results.csv`. These can be changed without editing a
script:

```bash
DEVICE=0000:17:00.1 REPS=10 RESULT=build/my_run.csv \
  ./run_fpga.sh /path/to/matrix.mtx
```

The current evaluation protocol computes `A x A`, so the input matrix must be
square. Matrix Market coordinate files with real, integer, or pattern entries
are accepted.

## Repository layout

| Path | Contents |
| --- | --- |
| `host/` | Matrix loader, adaptive row selector, HBM packer, XRT launcher, and result verifier. |
| `src/` | TAPA/HLS kernel and the shared Host-kernel route ABI. |
| `scripts/` | CSim, synthesis, bitstream, board-run, timing, and floorplanning scripts. |
| `data/` | Small input for smoke testing. Large benchmark matrices are intentionally not versioned. |
| `hbm_config.ini` | U280 HBM/PLRAM mapping and link configuration. |
| `docs/V80_RELEASE.md` | Exact hashes, timing values, and provenance for the released checkpoint. |

## Architecture

Eight HBM channels read and locally merge rows of the right-hand matrix. RAHA's
lightweight row analysis assigns each output row to one of two accumulation
paths:

- **MERGE** implements Tree-Aligned Subtree Allocation with a work-aware buddy
  allocator and parallel forwarding tree.
- **DENSE** implements local segmented reduction and conflict-aware phased
  accumulation in a banked dual-context accumulator.

Both paths feed a shared four-port CSR writer. The Host reassembles fragments,
checks the FPGA output against a CPU FP32 reference, and reports kernel time.

## Verified checkpoint

The released RAHA source corresponds to the timing-closed U280 v80
checkpoint. Its routed timing is WNS `+0.005 ns` and WHS `+0.006 ns`; generated
XO, XCLBIN, DCP, log, and matrix files are excluded from Git. See
[`docs/V80_RELEASE.md`](docs/V80_RELEASE.md) for the artifact hashes and exact
source provenance.
