# AOT40 hardware comparison

The original Android app loaded a single-stream GH tail (P6) and its four-stream version (P10) with the system Neuron Adapter. Both consume an activation of shape 4,096 × 640 and a precomputed gate of shape 4,096 × 2,560. Each returns 4,096 × 640 binary16 values. The two different samples have four distinguishable 1,024-row blocks apiece.

```sh
python evidence/aot40/verify.py
```

This command recreates both input bundles from six distinct recorded activation/gate rows, hashes every returned output and checks the order of every row block against the independent golden digests. It also rebuilds the following medians from twelve `PAIR_TIMING` records in the [original native log](pair.log).

| Six alternating pairs | One stream | Four streams | Ratio |
| --- | ---: | ---: | ---: |
| Compute API | 33.20 ms | 15.47 ms | 2.15× |
| Call including output preparation and readback | 34.68 ms | 16.82 ms | 2.06× |

Each of the four compressed output files is a complete 5,242,880-byte device return in little-endian FP16. Device-side element comparison treated either sign of zero as equal. The archived whole-file and per-block SHA-256 checks verify the actual bytes, including zero signs. The [run manifest](run.json) records original payload, witness and golden digests. Timing covers the tail with the second input already bound. The complete exact GELU pipeline has [separate measurements](../../experiments/README.md).

The [app context record](app-context.txt) identifies the firmware and Adapter. The SELinux entry in that record concerns access to a display property. Its process ID and timestamp link it to the app process in this capture. The native log supplies the compute evidence.

## Replay with the original caches

The public host checks above work on their own. To run the original weight-bearing program on a compatible device, use P6.cache and P10.cache from the AOT38 capture, Android platform tools, and the Android NDK (r27c used here). From the repo root:

```sh
python experiments/native/build.py --ndk /path/to/android-ndk --out build/arm64
python device/prepare_pair.py --source /path/to/P6.cache --reference /path/to/P10.cache --out build/gh-pair
adb shell mkdir /data/local/tmp/mdla-aot40-replay
adb push build/gh-pair/. /data/local/tmp/mdla-aot40-replay/
adb push build/arm64/pair_codegen /data/local/tmp/mdla-aot40-replay/pair_codegen
adb shell chmod 700 /data/local/tmp/mdla-aot40-replay/pair_codegen
adb shell /data/local/tmp/mdla-aot40-replay/pair_codegen /data/local/tmp/mdla-aot40-replay
adb pull /data/local/tmp/mdla-aot40-replay/. build/gh-return
python evidence/aot40/verify.py --return-dir build/gh-return
```

Use a fresh phone directory and host output directory for each run. The shell runner selects `mtk-mdla` on Adapter 7.3.2 and calls the same paired test as the original app. The host verification checks every returned byte against the historical goldens and reports the new timings.
