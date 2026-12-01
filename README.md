# MDLA Codegen

[简体中文](README.zh-CN.md)

MDLA Codegen generates and links device programs for selected MediaTek MDLA workloads. Start with a static FP16 matrix projection, then see how a 4,096-row gated projection becomes four command streams. Both transformations have executable Python examples and archived Android hardware results.

The hardware target tested so far is **MT6989** (Dimensity 9300+, Redmi K70 Ultra), Android 14, Neuron Adapter 7.3.2. In the AOT40 run, an ordinary Android app loaded the resulting program through the system Adapter under enforcing SELinux. The host generates commands for the documented layouts. The phone still uses MediaTek's runtime to load and execute them.

## Run it

Use Python 3.10 or newer. The offline examples use the standard library and include their inputs.

```sh
python examples/static-projection/demo.py
python codegen/demo.py
python verify.py
```

The first command emits two complete static-weight programs in memory and checks their digests against a hardware-tested capture. The second exercises the four-stream linker on a synthetic container and checks its command and relocation layout. The last command also checks archived device returns, GELU rounding and memory placement. To relink the original weight-bearing GH program, bring the caches listed in the [linker guide](codegen/README.md).

## What ran on the phone

| Workload | Result | Evidence and code |
| --- | --- | --- |
| Static FP16 projection | Each synthetic activation row selects one signed column from the generated weights, making the output independently predictable. Both generated programs matched the archived complete programs byte for byte. | [Generator and oracle](examples/static-projection/README.md) |
| One to four command streams | The GH tail went from **33.20 to 15.47 ms** median compute time, **2.15×**, in six alternating pairs in one process. Both programs returned identical bytes for two inputs with distinguishable row blocks. This test supplies the GELU output as an input. | [Device returns and timings](evidence/aot40/README.md) |
| Exact GELU entirely on MDLA | Three standard quantized convolutions implement the finite binary16 GELU map. The phone matched every finite input bit pattern in two orders. The full GH GEGLU layer used six device submissions and matched both independent output tensors. One eight-run series with L1 weights had a **191.41 ms** layer median. | [Algorithm and Android probe](experiments/README.md) |
| Weight placement on four cores | The compiler placed a 3,276,800-byte down-projection weight in shared L1. In 12 alternating pairs, median tail time fell from **38.40 to 28.77 ms**. A two-block variant put both blocks in distinct L1 regions and filled both before consumption. | [Memory plans and per-core records](experiments/evidence/) |

The exact GELU graph uses the Adapter's compiler for its three convolutions. The command encoder and linker cover specific projection families. The measurements above time different regions of one layer. Alternating slot refill and overlap between DMA transfers and useful convolution remain open hardware questions.

## Explore

- [Static projection](examples/static-projection/README.md) — follow the dynamic-to-static transformation through weight packing, binding and output verification.
- [Four-stream linking](codegen/README.md) — inspect the field encoder, independent temporary regions, shared weights and relocations.
- [Android and offline experiments](experiments/README.md) — regenerate exact GELU parameters, inspect full-domain device returns and compare hardware profiles.
- [Research history in Chinese](docs/RESEARCH.zh-CN.md) — see which earlier experiments shaped the implementation, including results that were slower.

We also rebuilt the Android tools from this source tree and replayed all three workloads on the phone. The single-stream and four-stream tail measured 33.86 and 16.37 ms. The complete six-submission layer with one L1 weight block measured 167.69 ms over eight timed runs. All eight returned tensors across the three runs matched the archived bytes. [Release replay and raw logs](evidence/release-replay/README.md)

For related work on other parts of the stack, see [npu-ops](https://github.com/dr3334/npu-ops) for a separate MT6897 submission path, [KAtorch](https://github.com/KiraAnon/katorch) for a PyTorch-oriented stack, and [MediaTek's developer documentation](https://developer.mediatek.com/ai/64254ccbf55b040d6989a99a.html) for the vendor toolchain.

## License

Copyright 2026 MDLA Codegen contributors. The project's original code and documentation are licensed under the [Apache License, Version 2.0](LICENSE). The MediaTek runtime, firmware and model weights supplied separately are subject to their respective licenses.
