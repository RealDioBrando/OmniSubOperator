# OmniSubOperator

Shared, engine-independent micro-operators for native execution engines.

## Current aggregate scope

The aggregate implementation now follows the same `src/` and plugin layout as
the merged ExtractStringBatch and keyHasher work:

- `src/kernel/count_batch.{h,cpp}` - count ABI and compiled kernel
- `src/kernel/sum_batch.h` - shared int64 SUM kernel
- `src/kernel/decimal_sum_batch.h` - portable decimal SUM kernel
- `src/kernel/min_max_batch.h` - shared int64 min/max kernel
- `src/adapters/velox/` - Velox translation for count, int64 SUM, decimal SUM,
  and int64 min/max
- `src/adapters/omniruntime/` - OmniOperator translation and fatal-status gate
- `src/plugins/velox/AggregateVeloxPlugin.cpp` - aggregate hook registration and
  dispatch
- `tests/aggregate/kernel/` - dependency-free aggregate kernel tests
- `tests/aggregate/adapters/omniruntime/` - OmniRuntime adapter tests

The kernel owns no group table, engine vector decoding, partial wire format,
spill lifecycle, or final result extraction.

## Aggregate access architecture

```text
Velox aggregate method
  -> OmniSubOpAggregateHook seam
  -> libomni_subop_aggregate_velox_plugin
  -> Velox adapter
  -> OmniSubOperator kernel
  -> engine-owned accumulator
```

The plugin is loaded by Gluten's UDF-library loader through `registerUdf()`. It
finds `omniSubOpSetAggregateHook` in `libvelox.so` and installs a single
dispatcher. The dispatcher handles these raw-input kinds:

- grouped count;
- single-group count;
- grouped int64 SUM;
- single-group int64 SUM;
- grouped decimal SUM;
- grouped int64 min/max.

Intermediate/partial merge kinds are deliberately rejected with
`kNotHandled`, so Velox keeps its native merge, serialization, spill, and final
extraction paths. The old connector-level tests treated partial merge as a
shared path; the plugin architecture intentionally does not.

The hook receives the engine-owned objects needed by the adapter. Min/max and
decimal-specific parameters are typed option blocks, not generic flags:

```cpp
struct OmniSubOpAggregateCall {
  OmniSubOpAggregateKind kind;
  char* single_group{nullptr};
  char** groups{nullptr};
  const SelectivityVector* rows{nullptr};
  const std::vector<VectorPtr>* args{nullptr};
  int32_t state_offset{0};
  OmniSubOpMinMaxCallOptions min_max{};
  OmniSubOpDecimalSumCallOptions decimal_sum{};
  OmniSubOpAggregateStateCallbacks callbacks{};
};
```

The aggregate state address is always `groups[row] + state_offset` for grouped
input or `single_group + state_offset` for single-group input. The callback table
supplies engine-owned `is_initialized` and `mark_initialized` operations without
letting the kernel depend on Velox classes.

## OmniOperator access architecture

OmniOperator does not load the Velox plugin. It uses the PR #917 boundary:

```text
OmniOperator aggregator
  -> omni_subop_aggregate_hook.h (declaration-only)
  -> omni_subop_aggregate_hook.cpp (only adapter-aware TU)
  -> imported libomni_subop.so
  -> OmniRuntime adapter
  -> shared kernel
  -> engine-owned accumulator
```

Only `omni_subop_aggregate_hook.cpp` includes the OmniRuntime adapters. The
operator library links the installed `libomni_subop.so`, records a `DT_NEEDED`
entry, and the OmniOperator build script deploys the library to
`${OMNI_HOME}/lib`.

## Build and test

Install the shared library and public headers for OmniOperator consumption:

```bash
cmake -S . -B _build-install   -DCMAKE_BUILD_TYPE=Release   -DOMNI_SUBOP_BUILD_TESTS=OFF   -DCMAKE_INSTALL_PREFIX=<install-prefix>
cmake --build _build-install -j
cmake --install _build-install
```

The installed layout is `lib/libomni_subop.so` and `include/{adapters,kernel}`.

Dependency-free core and Omni adapter tests:

```bash
cmake -S . -B _build -DCMAKE_BUILD_TYPE=Release
cmake --build _build -j
ctest --test-dir _build --output-on-failure
```

Optional Velox aggregate plugin:

```bash
cmake -S . -B _build-plugin \
  -DCMAKE_BUILD_TYPE=Release \
  -DOMNI_SUBOP_BUILD_TESTS=OFF \
  -DOMNI_SUBOP_BUILD_VELOX_PLUGIN=ON \
  -DVELOX_ROOT=<patched-velox-root> \
  -DVELOX_BUILD_ROOT=<velox-build-root> \
  -DVELOX_LIBRARY=<path-to-libvelox.so>
cmake --build _build-plugin -j
```

`OMNI_SUBOP_VELOX_OVERLAY_INCLUDE_DIR` can point at a staged patched
`velox/exec/Aggregate.h` when compile-checking against an unpatched Velox source
tree. It is a validation aid, not a replacement for installing the engine seam.

## Remote validation checkpoint

Validated under `k30061457` on `velox-10.2`:

- standalone CTest: 5/5 passed;
- OmniOperator adapter suite: 73/73 passed;
- Velox aggregate seam applied cleanly to the declared `ced070fdb` base;
- typed-option Velox aggregate call-site TUs and the plugin compiled against that base;
- runtime hook dispatch passed grouped count, single count, int64 SUM, int64 max,
  and merge-kind native fallback;
- canonical OmniOperator aggregate patch applied cleanly to `c6d813a3`;
- operator library has `DT_NEEDED` for `libomni_subop.so`;
- deployed `${OMNI_HOME}/lib` copy was used for the focused run;
- OmniOperator focused engine tests passed:
  - count 20/20;
  - int64 SUM 11/11;
  - int64 min/max 3/3;
  - decimal SUM 4/4;
  - dedicated nonzero-`rowOffset` NULL-map checks pass for all four families.

The canonical engine integration patches are provided by the review workspace
rather than embedded in this applied-source repository.

A full Velox query/engine executable was not built in this round.

## Integration status

### Velox

- The aggregate seam applies to the declared pre-Ray base.
- Modified engine and plugin translation units compile.
- Runtime hook dispatch and plugin registration paths are validated.
- Full query-level ON/OFF validation remains open.

### OmniOperator

- Aggregator headers depend only on `omni_subop_aggregate_hook.h`.
- `omni_subop_aggregate_hook.cpp` is the only aggregate TU that includes the
  OmniRuntime adapters.
- The operator library imports and deploys `libomni_subop.so` using the PR #917
  boundary.
- Focused engine tests pass for count, int64 SUM, decimal SUM, and min/max.
- `0014`–`0017` remain unmerged because they target a newer Spark-decimal file.
- Spill and partial ownership remains with the engine.

## Next steps

1. Rebase or defer OmniOperator `0014`–`0017`.
2. Build a full Velox engine/query target on `ced070fdb`.
3. Run focused ON/OFF query tests.
4. Add these runtime and engine tests to continuous validation.
5. Keep all defaults OFF until the remaining gates pass.
