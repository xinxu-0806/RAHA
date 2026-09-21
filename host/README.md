# Host application

`hybrid_spgemm_host.cpp` is the only Host translation unit that should be
compiled. It includes the two implementation layers below so they share the
same matrix, command, and route types.

| File | Role |
| --- | --- |
| `hybrid_spgemm_host.cpp` | XRT buffers, unified-kernel launch, output reconstruction, verification, and reporting. |
| `dimension_command.cpp` | Logical-row fragmentation and one-invocation command generation. |
| `matrix_packer.cpp` | Matrix Market loader, structural analysis, HBM packing, and CPU reference. |
| `adaptive_light_selector.h`, `adaptive_route_model.h`, `selector_policy.h` | Lightweight per-row MERGE/DENSE selector. |
| `device_utils.h` | U280 device discovery and validation. |

Use `make host` from the repository root instead of compiling these files
individually.
