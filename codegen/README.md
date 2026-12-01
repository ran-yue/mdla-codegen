# Linking one MDLA command stream into four

This directory contains the AOT39 symbolic lowerer and the AOT40 container linker for one observed MT6989 program. The source program has 4,096 rows. The linker emits four 1,024-row command streams, relocates their inputs and temporaries, shares the static weights, and serializes a new device payload. The original program consumes a precomputed gate as a second input. This experiment covers the projection and gated compute stages of GEGLU.

## Run the offline example

From the repository root, use Python 3.9 or later. Only the standard library is required.

```sh
python codegen/demo.py
```

The command builds a single-stream fixture in memory, runs the actual lowerer and linker, and hashes the complete 9,858,151-byte output. Expected results include:

```text
payload SHA-256   0d7b33d72483f36f47a744b83737c20529c69c1bf55cb42879e8cc6f481d33d9
geometry changes  23 named, 8 empirical
command layout    4 streams x 22 records, 15 relocations per stream
row partitions    [3072,4096), [2048,3072), [1024,2048), [0,1024)
logical scratch   61.25 MiB
```

The fixture recipe retains the original container's framing records. It generates all command bodies from empty storage with artificial packet selectors, fills the four parameter tensors with short, distinct FP16 patterns, and uses artificial address tokens. These bytes exercise field rewriting, row slicing, shared parameters, relocation and serialization on a host. They have no qualified numerical or device-execution semantics.

The expected digest was constructed independently of the linker. Starting from the **original four-stream P10 reference**, the fixture generator read that reference's row ranges and actual scratch-view descriptors, substituted the artificial words and parameters directly into its existing layout, and hashed the result. Supplying the real P6/P10 pair below also recomputes both synthetic reference digests. The framing recipe, compact geometry field table, and original SHA-256 identities are in [fixtures](fixtures/).

## Reproduce the original P10 cache

For the device-qualified result, supply the original `P6.cache` and `P10.cache` from the AOT38 result archive. The original caches contain trained model tensors. The CLI checks their complete identities before parsing them.

```sh
python codegen/demo.py --source P6.cache --reference P10.cache --output rebuilt-P10.cache
```

The default P10 ordering is fixed in the linker. It generates the **inner DLA payload** from P6 and compares every byte with the P10 payload. After equality succeeds, the CLI copies the 12,654-byte outer cache envelope from P10 and writes the entire cache to the specified new file. Omitting `--output` performs the same comparison in memory. The output path must be unused.

| Original P10 result | Expected value |
| --- | --- |
| Generated payload length | 9,858,151 bytes |
| Generated payload SHA-256 | `c40b998c78812aaaa4ccbfa99d181bc47e78b134699db512217fa68190ff8c3d` |
| Complete cache SHA-256 | `1ca8abc8b1c770540e4eb10c4e1e43a5a1b2b9dccd41e39611abf3db502783df` |

The same command accepts the original P11 reference. P11 uses a different record ordering. For that comparison the linker reads the logical view numbering and embedded-blob order from P11 before rebuilding from P6. Both comparisons are regressions against observed layouts. The historical phone execution and numerical witnesses for P10 are described in the [project README](../README.md).

## What gets rewritten

| Structure | Operation |
| --- | --- |
| Command geometry | Re-encode 23 named field occurrences. Scale seven observed 32-bit words and the row count in one 16-bit subfield. Their semantic names remain unknown. |
| Relocations | Fill 15 symbolic positions in each stream. Update the mapping records to point to the matching shared or per-stream view. |
| Inputs and output | Split the activation and output width of 640, and the gate width of 2,560, over the same disjoint row intervals. |
| Temporary resources | Resolve 16 live ranges across two logical buffers, including within-stream storage reuse. The pinned AOT40 allocation declares 6.25 MiB and 55 MiB. |
| Layout | Emit the map groups, views, buffer records, inner I/O references, shared blobs, command blobs, auxiliary records and nested lengths. |

Physical SRAM residency, DMA overlap and core assignment require separate device evidence. Four linked streams and a logical temporary allocation alone measure none of these.

## Sources

- [multiflow39.py](backend/multiflow39.py) contains the original bounded field transform, mapping-role interpretation, row checks and live-range conflict checks.
- [multiflow_link40.py](backend/multiflow_link40.py) contains the AOT40 buffer placement and serializer. Its production path checks the original single-stream payload identity.
- [device_plan.py](backend/device_plan.py), [legacy_envelope.py](backend/legacy_envelope.py) and [command_audit.py](backend/command_audit.py) derive from the project's AOT container and packet readers.
- [resource_fields.py](backend/resource_fields.py) reads the seven field definitions touched by this transform. Remaining bits are preserved as opaque words.
- [synthetic.py](synthetic.py) constructs the public input and can derive an independent expected result from an original four-stream reference.
