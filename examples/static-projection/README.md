# Static FP16 projection on the MT6989 MDLA

This example reconstructs the two AOT33 device programs for a single matrix projection, `Y = X @ W.T`. The activation has shape `[4096, 640]` and the FP16 weight matrix has shape `[640, 640]`. The original phone ran the two variants with weight early-start enabled and disabled. Both produced the same output bits on two synthetic inputs.

From the repository root, run the demo with Python 3 and its standard library.

```sh
python examples/static-projection/demo.py
```

The demo makes the original predictions and checks nine SHA-256 digests. It uses the 2,445-byte dynamic-input test program from AOT31 as a seed. The seed contains a compiled command stream for the project's synthetic matrix operation. The script generates the weight values and five-dimensional packing order, rewrites seven fields in the load, weight and convolution records, and changes the container to take one activation input and carry the weights. Each resulting symbolic program is checked against its AOT33 precommit hash.

To reproduce the specific phone capture, the demo then applies the allocator's recorded view renaming and one static weight relocation from `oracle.json`. It compares each complete 821,497-byte program to the SHA-256 of the corresponding independent vendor-compiled reference. The seed fixes the record layout and all offsets used in this example. A new shape, seed or allocator layout requires another lowering and binding contract.

The numerical check is independent of the emitted command bytes. Each signed one-hot activation row selects a known weight column. The demo computes the 2,621,440 expected FP16 elements per sample directly and checks their little-endian digest against the original on-device outputs. The default command runs entirely on the host.

Owners of the original AOT33 phone-result ZIP can additionally compare every byte of both vendor reference programs, both bound programs, and the four raw outputs.

```sh
python examples/static-projection/demo.py --capture "Anima-DLA-StaticPerf-result-20261201-171245.zip"
```

## Provenance

| Input | Source | SHA-256 |
| --- | --- | --- |
| `q-dynamic.dla` | AOT31 `BD.dla`, a synthetic dynamic-weight benchmark | `9488e4d57a868d7633d201fd08585c93cdea59463642b03ff1feee512df36948` |
| AOT31 result archive | Source archive of the seed | `7cd63b5bf8ed53e7dec2f10958e83f98c8ce1048bd679119f9aec7fa17454b73` |
| AOT33 phone-result archive | Independent references and device outputs accepted by `--capture` | `928c751513de38538999aac909b4ba8a01a6d52d90937aea077e7b765a313878` |
| `precommit.json` | Packing and symbolic-program predictions in AOT33 | `d69e91ad6c4c6119ed118f461c9685950b7cd574db2a5854a26bd2cf5aed350b` |
| `Q-bindings.json` | Typed view mappings and weight relocation for each reference | `e7dc300a9e2eb6d96f07d5a10c251e290db85a8bc9fa2b79a3daa766e86b5c2a` |
| `native-5.log` | Archived device execution with Neuron Adapter 7.3.2 | `d593565636d2f3ceb1f8bfbdc72261c4ce9c409ad26f321ff76b1f6a2ec43107` |

Selected lines from the original device log follow in their recorded order.

```text
VERSION 7.3.2
SELECT mtk-mdla
RAW_PASS Q-ON
RAW_PASS Q-OFF
```
