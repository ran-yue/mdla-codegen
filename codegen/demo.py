#!/usr/bin/env python3
"""Run the bounded AOT40 example, or qualify an original cache pair offline."""

import argparse
import json
import sys
from pathlib import Path

# Keep the entry point usable both from a checkout and in Python isolated mode.
sys.path.insert(0, str(Path(__file__).resolve().parent))

from backend.device_plan import cache_payload, need, sha
from backend.multiflow39 import extract, lower_symbolic
from backend.multiflow_link40 import DEFAULT_ORDER, _link_verified_source, qualify_cache
from synthetic import FIXTURES, single_stream_fixture, substitute_reference_blobs


def public_demo(known):
    seed = single_stream_fixture()
    need(sha(seed) == known["source_sha256"], "synthetic seed digest")
    linked = _link_verified_source(seed, DEFAULT_ORDER)
    need(
        sha(linked) == known["four_stream_sha256"],
        "independent synthetic reference digest",
    )
    _, changes = lower_symbolic(extract(seed))
    print(
        "PASS  Synthetic four-stream payload matches the independent layout reference."
    )
    print(f"payload SHA-256   {sha(linked)}")
    print(
        f"geometry changes  {sum('field' in c for c in changes)} named, "
        f"{sum('offset' in c for c in changes)} empirical"
    )
    return linked


def load_cache(path, allowed, records):
    size = path.stat().st_size
    need(
        any(size == records[key]["cache_bytes"] for key in allowed),
        "unrecognized cache length",
    )
    data = path.read_bytes()
    digest = sha(data)
    matches = [key for key in allowed if digest == records[key]["cache_sha256"]]
    need(len(matches) == 1, f"unrecognized cache identity: {path.name}")
    return matches[0], data


def qualify_files(args, identities):
    records = identities["historical_caches"]
    _, source = load_cache(args.source, ["P6"], records)
    target, reference = load_cache(args.reference, ["P10", "P11"], records)
    linked_cache = qualify_cache(source, reference, canonical=(target == "P10"))
    need(linked_cache == reference, "whole cache mismatch")
    _, payload = cache_payload(linked_cache)
    if target == "P10":
        synthetic = identities["synthetic_fixture"]
        _, source_payload = cache_payload(source)
        need(
            sha(substitute_reference_blobs(source_payload))
            == synthetic["source_sha256"],
            "independent P6 fixture identity",
        )
        need(
            sha(substitute_reference_blobs(payload)) == synthetic["four_stream_sha256"],
            "independent P10 fixture identity",
        )
    if args.output:
        with args.output.open("xb") as handle:
            handle.write(linked_cache)
    print(f"PASS  Rebuilt P6 -> {target}; all {len(payload):,} payload bytes match.")
    print(f"cache SHA-256     {sha(linked_cache)} (includes reference envelope)")
    print(f"payload SHA-256   {sha(payload)}")
    if args.output:
        print(f"output            {args.output}")
    return payload


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, help="original P6.cache")
    parser.add_argument(
        "--reference", type=Path, help="original P10.cache or P11.cache"
    )
    parser.add_argument(
        "--output",
        type=Path,
        help="create this new qualified cache from an original pair",
    )
    args = parser.parse_args()
    if bool(args.source) != bool(args.reference) or (args.output and not args.source):
        parser.error("--source and --reference are a pair; --output requires both")
    identities = json.loads((FIXTURES / "identities.json").read_text(encoding="utf-8"))
    try:
        if args.source:
            payload = qualify_files(args, identities)
        else:
            payload = public_demo(identities["synthetic_fixture"])
        result = extract(payload)
        print(
            f"command layout    {len(result['groups'])} streams x 22 records, 15 relocations per stream"
        )
        print(
            "row partitions    "
            + ", ".join(
                f"[{g['row_start']},{g['row_start'] + g['rows']})"
                for g in result["groups"]
            )
        )
        print(f"logical scratch   {result['temporary_capacity'] / 1024**2:g} MiB")
    except (OSError, ValueError) as error:
        parser.exit(1, f"error: {error}\n")


if __name__ == "__main__":
    main()
