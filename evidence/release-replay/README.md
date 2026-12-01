# Release-candidate replay on MT6989

On 2026-12-02 the public source tree was unpacked into a fresh directory and the five ARM64 executables were rebuilt with Android NDK r27c, targeting API 31. Three runs used the same Android 14 phone with enforcing SELinux and Neuron Adapter 7.3.2. These were shell executions over USB. The earlier AOT40 capture records the separate [ordinary app run](../aot40/README.md).

| Run | Hardware result |
| --- | --- |
| P6 versus the relinked P10 | Six alternating pairs gave median compute times of **33.86 / 16.37 ms** and call times of 36.50 / 19.60 ms. Both programs matched both independently hashed output tensors. [Raw log](pair.log) |
| GELU from public source and generated constants | The phone compiled the gate, restored it and processed every finite FP16 pattern in two orders. Both 2,621,440-word returns matched the host reference byte for byte. [Compile log](gelu-compile.log) · [Execution log](gelu-domain.log) |
| Full GH with the freshly compiled gate and one L1 weight block | Two 4,096 × 640 final outputs matched the independent goldens, including signed zeros. Eight timed runs gave a whole-layer median of **167.69 ms**, with 129.30 ms for the gate and 19.34 ms for the tail. Each median was calculated independently. [Full-layer log](gh-l1.log) |

The P6/P10 and whole-layer runs use original weight-bearing caches. The standalone GELU compiles entirely from the public files. All eight returned arrays were compared byte for byte with the corresponding files already in this repository. The [manifest](replay.json) records the three runs' output hashes, paths to those identical bytes and hashes of the rebuilt executables. The original L1 placement and per-core traces are in the [scheduling experiment](../../experiments/README.md).
