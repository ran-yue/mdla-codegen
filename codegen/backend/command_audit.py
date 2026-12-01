"""Read-only audit subset from AOT40 engine/compiler/command_audit.py."""

import bisect
import collections
import struct

from .device_plan import parse

MAIN_TAGS = {206, 210, 211}
from .legacy_envelope import MAX, need, sha


def packet_frames(raw, mask=127):
    need(
        0 < len(raw) <= MAX and len(raw) % 4 == 0,
        "word-aligned nonempty payload required",
    )
    need(mask in (15, 31, 63, 127, 255), "unrecognized length hypothesis")
    words = memoryview(raw).cast("B")
    pos = 0
    frames = []
    gaps = []
    while pos < len(raw):
        h = struct.unpack_from("<I", words, pos)[0]
        if h == 0:
            start = pos
            while pos < len(raw) and struct.unpack_from("<I", words, pos)[0] == 0:
                pos += 4
            gaps.append(
                {
                    "start": start,
                    "bytes": pos - start,
                    "previous_header_bit7": bool(frames and frames[-1]["header"] & 128),
                    "next_is_16byte_aligned": pos % 16 == 0,
                }
            )
            continue
        need(h >> 24 == 0xA5, f"nonmatching marker at byte {pos}")
        length = 4 * ((h & mask) + 1)
        need(length <= len(raw) - pos, f"truncated frame at byte {pos}")
        frames.append(
            {
                "offset": pos,
                "bytes": length,
                "header": h,
                "selector4": (h >> 8) & 15,
                "field12": (h >> 12) & 4095,
                "bit7": bool(h & 128),
                "sha256": sha(raw[pos : pos + length]),
            }
        )
        pos += length
    need(frames, "no framed records")
    return frames, gaps


def inspect(raw, full=False):
    p = parse(raw)
    blocks = []
    for blk in p["blocks"]:
        q = blk["offset"] + 32
        ng = struct.unpack_from("<3I", raw, q)[1]
        mp = q + 12
        group_ids = []
        for _ in range(ng):
            h = struct.unpack_from("<8I", raw, mp)
            group_ids.append(h[2])
            mp += h[0] + 4
        blobs = {a["view_id"]: a for a in blk["embedded_blobs"] if a["flag"] == 261}
        need(
            len(set(group_ids)) == len(group_ids) and set(group_ids) == set(blobs),
            "mapping group to embedded view mismatch",
        )
        groups = []
        for gi, gid in enumerate(group_ids):
            a = blobs[gid]
            x = raw[a["offset"] : a["offset"] + a["bytes"]]
            tag = blk["tag"]
            g = {
                "index": gi,
                "view_id": gid,
                "bytes": len(x),
                "sha256": sha(x),
                "tag": tag,
                "mapping_count": 0,
            }
            if tag in MAIN_TAGS:
                frames, gaps = packet_frames(x)
                starts = [f["offset"] for f in frames]
                g.update(
                    frames=len(frames),
                    padding_bytes=sum(v["bytes"] for v in gaps),
                    header_bit7_count=sum(f["bit7"] for f in frames),
                    gap_count=len(gaps),
                    gap_alignment_conflicts=sum(
                        not (
                            v["previous_header_bit7"]
                            and v["next_is_16byte_aligned"]
                            and 0 < v["bytes"] <= 12
                        )
                        for v in gaps
                    ),
                    length_hypotheses={},
                )
                for mask in (15, 31, 63, 127, 255):
                    try:
                        alt, _ = packet_frames(x, mask)
                        g["length_hypotheses"][str(mask)] = {
                            "accepted": True,
                            "identical_boundaries": [
                                (v["offset"], v["bytes"]) for v in alt
                            ]
                            == [(v["offset"], v["bytes"]) for v in frames],
                        }
                    except ValueError:
                        g["length_hypotheses"][str(mask)] = {
                            "accepted": False,
                            "identical_boundaries": False,
                        }
                g["signature"] = (
                    [(f["selector4"], f["bytes"]) for f in frames]
                    if len(frames) <= 30
                    else None
                )
                g["family_counts"] = dict(
                    collections.Counter(
                        f"{f['selector4']}:{f['bytes']}" for f in frames
                    )
                )
                # Do not equate bit7 to end-of-group: test the hypothesis independently.
                expected = 0
                miss = 0
                for f in frames:
                    miss += f["field12"] != expected
                    expected = 0 if f["bit7"] else f["field12"] + 1
                g["sequence_reset_on_bit7_conflicts"] = miss
            else:
                frames = []
                starts = []
                g.update(opaque=True)
            links = []
            locations = collections.Counter()
            roles = collections.Counter()
            types = collections.Counter()
            for mr in blk["map_records"]:
                if mr["group_index"] != gi:
                    continue
                v = mr["words"]
                offset = v[2]
                tid = v[6]
                need(
                    offset % 4 == 0 and offset + 4 <= len(x),
                    "map position not aligned or out of bounds",
                )
                need(tid in blk["views"], "map target view absent")
                target = blk["views"][tid]
                buf = blk["buffers"][target["buffer_id"]]
                link = {
                    "position": offset,
                    "target_view": tid,
                    "target_buffer": buf["id"],
                    "target_role": buf["observed_role"],
                    "word4": v[4],
                    "tail_pair": [v[10], v[11]],
                }
                if frames:
                    j = bisect.bisect_right(starts, offset) - 1
                    need(
                        j >= 0
                        and frames[j]["offset"] < offset
                        and offset + 4 <= frames[j]["offset"] + frames[j]["bytes"],
                        "map position is outside frame body",
                    )
                    f = frames[j]
                    relative = offset - f["offset"]
                    link.update(
                        frame=j, relative_byte=relative, selector4=f["selector4"]
                    )
                    locations[f"{f['selector4']}:{f['bytes']}:{relative}"] += 1
                links.append(link)
                roles[buf["observed_role"]] += 1
                types[f"{v[10]:08x}:{v[11]:08x}"] += 1
            g.update(
                mapping_count=len(links),
                map_target_roles=dict(roles),
                mapping_position_classes=dict(locations),
                mapping_tail_classes=dict(types),
            )
            if full:
                g.update(
                    mapping_records=links,
                    packet_records=frames,
                    padding_records=gaps if frames else [],
                )
            groups.append(g)
        blocks.append({"tag": blk["tag"], "index": blk["index"], "groups": groups})
    return {
        "sha256": p["sha256"],
        "bytes": p["bytes"],
        "inputs": [a["shape_vector_a"] for a in p["inputs"]],
        "outputs": [a["shape_vector_a"] for a in p["outputs"]],
        "blocks": blocks,
        "status": "OBSERVED_STRUCTURE_ONLY",
    }
