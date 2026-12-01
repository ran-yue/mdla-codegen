"""Check the archived hardware returns, tile ordering and six paired timings."""

import argparse
import gzip
import hashlib
import itertools
import json
from pathlib import Path
import re
from statistics import median


HERE = Path(__file__).resolve().parent


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def input_bundle(run):
    rows = gzip.decompress((HERE / "input-rows.u16le.gz").read_bytes())
    order = gzip.decompress((HERE / "row-order.u8.gz").read_bytes())
    stride, split = (640 + 2560) * 2, 640 * 2
    require(len(rows) == 6 * stride and len(order) == 8192 and max(order) == 5, "input row layout")
    inputs = [rows[i:i+split] for i in range(0, len(rows), stride)]
    gates = [rows[i+split:i+stride] for i in range(0, len(rows), stride)]
    arrays = []
    for sample, witness in enumerate(run["golden"]):
        ids = order[sample*4096:(sample+1)*4096]
        x = b"".join(inputs[i] for i in ids)
        gelu = b"".join(gates[i] for i in ids)
        y = gzip.decompress((HERE / f"model-0-sample-{sample}.u16le.gz").read_bytes())
        for data, key in [(x, "input_sha256"), (gelu, "external_gelu_sha256"), (y, "expected_sha256")]:
            require(sha(data) == witness[key], f"sample {sample}: {key} mismatch")
        arrays.extend([x, gelu, y])
    bundle = b"".join(arrays)
    require(sha(bundle) == run["samples_bin_sha256"], "combined input bundle mismatch")
    return bundle


def check_outputs(directory, run, *, archived):
    for sample, witness in enumerate(run["golden"]):
        tiles = witness["tile_sha256"]
        require(len(tiles) == len(set(tiles)) == 4, "golden tiles must be distinguishable")
        for model in range(2):
            if archived:
                data = gzip.decompress((directory / f"model-{model}-sample-{sample}.u16le.gz").read_bytes())
            else:
                data = (directory / f"pair-{model}-output-{sample}.bin").read_bytes()
            require(len(data) == 4096 * 640 * 2, "unexpected FP16 output length")
            require(sha(data) == witness["expected_sha256"], f"model {model}, sample {sample}: wrong output")
            block = 1024 * 640 * 2
            actual = [sha(data[start:start+block]) for start in range(0, len(data), block)]
            require(actual == tiles, f"model {model}, sample {sample}: wrong row block")


def check_log(log):
    for token in ("VERSION 7.3.2", "SELECT mtk-mdla", "PAIR_PASS", "PHASE_EXIT 0"):
        require(token in log.splitlines(), f"missing {token}")
    checks = re.findall(r"^PAIR_CHECK model=(\d+) sample=(\d+) different=(\d+)$", log, re.M)
    expected = [(m, s, 0) for m, s in itertools.product(range(2), repeat=2)]
    require(sorted(tuple(map(int, row)) for row in checks) == expected, "missing or failed device check")
    matches = re.findall(r"^PAIR_TIMING round=(\d+) model=(\d+) compute_ns=(\d+) wall_ns=(\d+)$", log, re.M)
    rows = [list(map(int, row)) for row in matches]
    order = [[n, (n & 1) ^ slot] for n in range(6) for slot in range(2)]
    require([row[:2] for row in rows] == order, "unexpected alternating run order")
    require(all(0 < compute <= wall for _, _, compute, wall in rows), "invalid compute or wall time")
    return rows


def timings(rows):
    return [[median(row[index] for row in rows if row[1] == model) / 1e6
             for index in (2, 3)] for model in range(2)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--return-dir", type=Path, help="directory pulled from a new phone run")
    args = parser.parse_args()
    run = json.loads((HERE / "run.json").read_text(encoding="utf-8"))
    input_bundle(run)
    if args.return_dir:
        check_outputs(args.return_dir, run, archived=False)
        rows = check_log((args.return_dir / "pair.log").read_text(encoding="utf-8"))
        single, four = timings(rows)
        print(f"New phone run: all 4 returns match archived goldens. "
              f"Compute {single[0]:.2f} -> {four[0]:.2f} ms; wall {single[1]:.2f} -> {four[1]:.2f} ms.")
        return
    check_outputs(HERE, run, archived=True)
    rows = check_log((HERE / "pair.log").read_text(encoding="utf-8"))
    recorded = run["logged_timing"]
    require(rows == recorded["rounds"], "recorded timings disagree with device log")
    single, four = timings(rows)
    for name, observed in [("single", single), ("four", four)]:
        require(observed == [recorded[name]["compute_ms"], recorded[name]["wall_ms"]], "median mismatch")
    print(f"AOT40: 4 returns match golden bytes and row-block order; six alternating pairs, "
          f"{single[0]:.2f} -> {four[0]:.2f} ms compute ({single[0]/four[0]:.2f}x)")
    replay = HERE.parent / "release-replay"
    new_rows = check_log((replay / "pair.log").read_text(encoding="utf-8"))
    latest = timings(new_rows)
    manifest = json.loads((replay / "replay.json").read_text(encoding="utf-8"))
    outputs = manifest["returns"]
    require(set(outputs) == {
        *(f"pair-return/pair-{m}-output-{s}.bin" for m in range(2) for s in range(2)),
        *(f"gh-return/GH-output-{s}.bin" for s in range(2)),
        *(f"gelu-return/sample{s}.bin" for s in range(2)),
    }, "release replay output inventory")
    for name, item in outputs.items():
        path = HERE.parents[1] / item["archived_copy"]
        data = gzip.decompress(path.read_bytes())
        require(item["bytes"] == len(data) == 5242880 and sha(data) == item["sha256"], name)
    print(f"Release replay: 8 output digests match archived tensors; compute "
          f"{latest[0][0]:.2f} -> {latest[1][0]:.2f} ms")


if __name__ == "__main__":
    main()
