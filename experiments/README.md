# Exact GELU and weight placement on MT6989

This experiment evaluates GELU on the MDLA for **every finite binary16 input**, then uses the same gate inside a 4,096-row GEGLU layer. It includes the integer network generator, Android shell programs, returned gate tensors and timing traces. MediaTek's installed Neuron Adapter compiles the GELU graph. The [four-stream code generator](../codegen/) covers the separate device-program transformation.

## Reproduce the gate

From the repository root, Python 3.10+ and its standard library are sufficient for the offline run.

```sh
python experiments/verify.py
```

The check computes the reference as `0.5 * x * erfc(-x / sqrt(2))` in binary64, rounds it to binary16 and derives the Q8 layers from the resulting table. It decodes and evaluates the weight bytes, then compares both archived hardware outputs with the formula byte for byte. Each 5,242,880-byte return contains 2,621,440 elements tiled from all 63,488 finite bit patterns, including both signed zeros. One traversal is sequential and one permutes the finite index as `(193*i + 71) % 63488`. The generator preserves the original bits of infinities and NaNs in unused table entries. Hardware acceptance covers finite inputs.

The gate reads each input as two little-endian bytes. Three integer 1×1 convolutions with channel counts `2 → 520 → 183 → 2` implement clipped piecewise-linear functions of those bytes. The first stage constructs ramps and steps, the middle stage selects and reconstructs output-byte patterns, and the last stage combines the patterns into two output bytes. The graph has four branches and shares 99,426 bytes of network parameters. The standalone run passed the support query for all 25 graph operations. Two earlier grouped variants passed host arithmetic checks but each returned 405,240 wrong elements out of 524,288 on the device. Their first mismatch was input `0x0100`, output `0x0180`, expected `0x0080`. [Compiler log](evidence/gelu/compile.txt) · [Domain log](evidence/gelu/domain.txt) · [Grouped ADD](evidence/gelu/grouped-add-failure.txt) · [Grouped concat](evidence/gelu/grouped-concat-failure.txt)

### Run a fresh gate on Android

The standalone gate uses generated inputs and the phone's system library. The recorded run used a Redmi K70 Ultra (`rothko`), MT6989 and Adapter 7.3.2. For a new run, connect an authorized Android device with ADB, put Android platform-tools on PATH and set `ANDROID_NDK_HOME` to an installed NDK (tested with r27c, API 31, AArch64). All commands below run on the host from the repository root. Choose fresh output directory names.

```sh
python experiments/native/build.py --out mdla-arm64
python experiments/run_device_gelu.py --bin-dir mdla-arm64 --out gelu-device-result
python experiments/verify.py --device-output gelu-device-result
```

The runner creates a fresh directory under `/data/local/tmp`, pushes the public graph constants and shell executable, selects `mtk-mdla`, queries support, compiles a cache, restores it and executes both traversals. It downloads `compile.log`, `pure.log` and both raw output tiles. A failed stage returns a nonzero status and retains available logs. Pass `--serial DEVICE` or `--adb PATH` to select the device or ADB binary. The device working directory is printed for inspection. The tested library path is `/system_ext/lib64/libneuronusdk_adapter.mtk.so`; support on other Adapter builds needs a fresh run.

For manual use, `python experiments/exact_gelu.py --out gelu-inputs` generates `table.bin` and `gelu.qlayers`. In an Android shell with both files and the executable in the current directory, run `./tiled_probe "$PWD" gh4 4 compile` and `./tiled_probe "$PWD" gh4 4 execute`. The second command overwrites `pure.log`; save the compiler log between stages if needed. The gate cache is compiled for that phone.

## The measured GEGLU layer

The pre-projection writes 4,096 × 2,560 FP16 gate inputs. Four successive 5,242,880-byte GELU submissions read and write slices of shared Android hardware buffers. A four-stream tail consumes the other projection and the activated gate and returns 4,096 × 640 FP16 values. The host submits the stages synchronously, mapping the initial input and final output. The two complete layer outputs matched the two archived references bit for bit. The included public gate tensors can be independently rechecked in full. For the weight-bearing layer, this checkout provides device logs, graph/cache/input identities and both output digests. [Pipeline source](native/pipeline.c) · [Layer log](evidence/gelu/pipeline.txt) · [SHA-256 identities](evidence/identities.json)

| Down-projection partition | Plan and P3 on the same layer | Matrix consumers |
| --- | --- | --- |
| One × 3,276,800 bytes | Core 0, flow 5, L1 buffer 0 at `0x140000`. Copy window 220,478 cycles. | Four bindings to view 20 |
| Two × 1,638,400 bytes | Core 0, flows 5 and 6, L1 buffer 0 at `0x190000` and `0x0`. Copy windows 85,455 and 105,734 cycles. | Four bindings per view, views 22 and 27 |
| Four × 819,200 bytes | All four regions appear in DRAM. Source and destination resolve to the same static view for each block. | Sixteen DRAM weight bindings |

Each evidence directory contains the original compiler memory plan, operation map, device P3 counters and matching layer logs. The verifier joins them by core, flow and operation, checks weight producer/consumer bindings and recomputes per-core counter deltas. The split cases include relocation records extracted from their caches. The two L1 regions were filled once, before core 0 consumed them. A repeating A/B/A/B refill schedule and simultaneous physical DMA returns and useful arithmetic remain open. Cross-core P3 end counters do not provide a shared DMA/compute timebase. [One-block](evidence/one-block/) · [Two-block](evidence/two-blocks/) · [Four-block](evidence/four-blocks/)

### Timing

Each row is its own same-process comparison, with two warm-up pairs followed by 12 measured pairs. The first arm alternates by round and both arms see the same sample. Tail and whole-layer medians are measured in milliseconds. Whole-layer wall time includes input transfer, submission, synchronization and output readback.

| Arm 0 / arm 1 | Tail median | Whole-layer median | Arm 1 faster on tail |
| --- | ---: | ---: | ---: |
| Default / place whole down weight in L1 | 38.396 / 28.772 | 222.661 / 211.517 | 11/12 |
| Weight early start on / off | 39.446 / 31.416 | 206.167 / 198.922 | 9/12 |
| One L1 block / two L1 blocks | 22.474 / 26.258 | 177.141 / 186.553 | 1/12 |

The whole-weight L1 configuration also ran eight standalone repetitions with medians of 191.408 ms end to end, 138.168 ms in the four gate calls and 25.910 ms in the tail. The standalone run and the three comparisons were separate sessions. These times cover one GEGLU layer. [Paired raw logs](evidence/paired/) · [Standalone run](evidence/one-block/pipeline.txt)

### Replay or recompile the weight-bearing layer

This optional path requires the matching GH inputs and project graph/caches. The hashes and source graph identity are in [identities.json](evidence/identities.json). Trained weights and their caches are supplied by the operator. Stage the following under a fresh device working directory.

| File | Role |
| --- | --- |
| `P15.cache` | Front projection with 4,096 × 640 input and 4,096 × 2,560 output |
| `gelu.cache` | Gate produced by `tiled_probe ... gh4 4 compile` |
| `P10.cache` | Tail with two inputs and a 4,096 × 640 output |
| `bridge-inputs.bin` | Little-endian FP16, four consecutive 5,242,880-byte chunks: input 0, reference 0, input 1, reference 1 |
| `pipeline` | AArch64 program built above |

From that directory in an Android shell:

```sh
./pipeline "$PWD" 5242880 8 run
```

`pipeline` checks both samples before timing. Pull `GH-output-0.bin` and `GH-output-1.bin` and run `python experiments/verify.py --gh-output <local-directory>` to compare them with the recorded digests. For a paired run, stage the same pre-projection, gate and reference inputs plus two candidate tails named `on.cache` (arm 0) and `off.cache` (arm 1). Run `./paired_tail "$PWD" 5242880` in that directory to generate `paired.log`.

With the original AG38 `tail.graph`, the output-channel partitions can be recreated on the host. Each submatrix keeps all 2,560 input channels and the bias for its output range; the graph joins the outputs along the channel axis. Both resulting graphs have recorded SHA-256 identities.

```sh
python experiments/split_tail.py original/tail.graph two-block.graph --parts 2
python experiments/split_tail.py original/tail.graph four-block.graph --parts 4
```

Stage one chosen graph as `tail.graph` alongside `compile_tail` in a fresh Android working directory. Run `./compile_tail "$PWD" l1` there to emit `tail.cache`. Alternative configurations are `default` and `early-off`. Stage that result as `P10.cache` for the layer run. For a P3 observation on the tested runtime, run the profile invocation from the same working directory:

```sh
MTKNN_PROFILING_LEVEL=3 MTKNN_ENABLE_PROFILER=1 MTKNN_PER_OP_PROFILE=1 MTKNN_PROFILER_LOG_PATH="$PWD" ./pipeline "$PWD" 5242880 0 profile
```
