# OmniSubOperator — Aggregate SubOp v3

This repository is a clean, Linux-only review tree for Aggregate SubOp v3. It
contains only the v3 aggregate implementation, public C ABI, provider plugin,
tests, and CMake packaging. It is based on the no-operator repository baseline,
not on an earlier operator addition.

The consolidated design and implementation guide is
`AGGREGATE_V3_DESIGN.md` in the review package.

## Scope

| Family | Raw update | Intermediate merge | Final extract | Partial extract |
| --- | --- | --- | --- | --- |
| int64 SUM | grouped, single | grouped, single | yes | n/a |
| COUNT | grouped, single | grouped, single | yes | n/a |
| int64 MIN/MAX | grouped, single | grouped, single | yes | n/a |
| decimal SUM | grouped, single, i64/i128 input | grouped, single, AoS/SoA | yes | yes |

The data plane supports:

- flat, constant, and dictionary value layouts;
- all-selected, 64-bit bitset, and byte-array selections;
- no, row, constant, and dictionary null layouts;
- single, group-base, and selected compatibility pointer state mappings;
- logical empty/has-value state and explicit decimal state layouts;
- wrap, checked, and overflow-tracking arithmetic policies;
- safe pre-write fallback and fatal post-write error classification;
- optional per-batch metrics;
- native decimal I128, bit-packed U8, and native I64 decimal layouts.

Only the portable scalar backend is implemented. Additional architecture-specific
backends remain future work.

## Architecture

```text
engine aggregate
  -> immutable typed plan created once
  -> engine adapter
  -> neutral row/value/null/state batch
  -> typed v3 kernel
  -> direct update of engine-owned aggregate state
```

The shared library has no engine dependency. Engine adapters live in the Velox
and OmniOperator repositories and translate their native vectors and state into
the installed C ABI.

Provider lifecycle:

1. open a provider;
2. query its capability table;
3. create immutable typed plans for the required operator and phase;
4. call the returned typed entry for each batch;
5. release every plan;
6. close the provider.

## Source layout

```text
src/omni_subop/aggregate/     installed public C ABI
src/kernel/aggregate/         portable kernels and private dispatch helpers
src/plugins/aggregate_v3/     provider-discovery plugin
tests/aggregate/              ABI, family, shape, allocation, and stress tests
tests/plugin/                 plugin load and provider-discovery test
tests/install/                 installed-package consumer test
cmake/                        CMake package configuration
```

## Build

Requirements:

- Linux on aarch64 or x86-64;
- CMake 3.14 or newer;
- GCC or Clang with C++17 support;
- a C11 compiler for the public C ABI test.

Dependency-free build:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

Build and test the provider plugin:

```bash
cmake -S . -B build-plugin -DCMAKE_BUILD_TYPE=Release \
  -DOMNI_SUBOP_BUILD_VELOX_PLUGIN=ON
cmake --build build-plugin -j
ctest --test-dir build-plugin --output-on-failure
```

Install and consume the CMake package:

```bash
cmake --install build --prefix /opt/omni_subop
cmake -S tests/install/consumer -B consumer-build \
  -DCMAKE_PREFIX_PATH=/opt/omni_subop
cmake --build consumer-build -j
```

## ABI and ownership

- The ABI version is 3.
- The public struct layouts under `src/omni_subop/aggregate/` are frozen for
  this delivery.
- Plans are immutable, provider-owned, and valid until released.
- All batch pointers are borrowed for the duration of one kernel call.
- Normal kernel paths perform no allocation.
- `UNSUPPORTED_BEFORE_WRITE` and `INVALID_BATCH` are the safe pre-write fallback
  statuses. A native replay is forbidden after any fatal post-write status.
- Only the documented public C entrypoints have default symbol visibility.

## Non-goals

This tree does not contain group-table management, spill formats, query
scheduling, engine result-vector publication, or architecture-specific SIMD
kernels. Those remain engine-owned or future work.
