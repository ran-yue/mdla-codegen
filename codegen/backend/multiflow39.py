"""AOT39 restricted symbolic four-flow lowering; read-only comparison.
No runnable DLA writer. Address words are deliberately absent in symbolic IR.
Geometry formulas qualified only for observed GH 4096/1024 row profiles.
"""

import itertools
import struct
from dataclasses import asdict, dataclass

from .command_audit import inspect, packet_frames
from .device_plan import need, parse, sha
from .resource_fields import SIZES, Catalog

ROLES = {
    120: "wu",
    152: "x",
    272: "u",
    420: "bu",
    452: "u",
    616: "v",
    776: "gate",
    816: "v",
    980: "g",
    1160: "wd",
    1192: "g",
    1312: "d",
    1460: "bd",
    1492: "d",
    1656: "y",
}
ACCESS = {
    120: ("R", 0),
    152: ("R", 0),
    272: ("W", 0),
    420: ("R", 1),
    452: ("R", 1),
    616: ("W", 1),
    776: ("R", 2),
    816: ("R", 2),
    980: ("W", 2),
    1160: ("R", 3),
    1192: ("R", 3),
    1312: ("W", 3),
    1460: ("R", 4),
    1492: ("R", 4),
    1656: ("W", 4),
}
C, F = 640, 2560
STATIC = {"wu": 2 * C * (2 * F), "bu": 2 * (2 * F), "wd": 2 * F * C, "bd": 2 * C}
# Frame byte offsets + field names, all setter-derived named fields.
NAMED = {
    0: [("CFG_FLOW", 0, "act_w")],
    56: [("CBLD_ACT", 84, "pitch_h"), ("CBLD_ACT", 84, "pitch_w")],
    252: [
        ("STE_CFG", 0, "act_pitch_h"),
        ("STE_CFG", 0, "act_pitch_w"),
        ("STE_CFG", 0, "s2b_pitch_h"),
    ],
    336: [("CFG_FLOW", 0, "act_w")],
    596: [
        ("STE_CFG", 0, "act_pitch_h"),
        ("STE_CFG", 0, "act_pitch_w"),
        ("STE_CFG", 0, "s2b_pitch_h"),
    ],
    688: [("CFG_FLOW", 0, "act_w"), ("CFG_FLOW", 0, "first_tile_w")],
    960: [
        ("STE_CFG", 0, "act_pitch_h"),
        ("STE_CFG", 0, "act_pitch_w"),
        ("STE_CFG", 0, "s2b_pitch_h"),
    ],
    1040: [("CFG_FLOW", 0, "act_w")],
    1096: [("CBLD_ACT", 84, "pitch_h"), ("CBLD_ACT", 84, "pitch_w")],
    1292: [
        ("STE_CFG", 0, "act_pitch_h"),
        ("STE_CFG", 0, "act_pitch_w"),
        ("STE_CFG", 0, "s2b_pitch_h"),
    ],
    1376: [("CFG_FLOW", 0, "act_w"), ("CFG_FLOW", 0, "first_tile_w")],
}
# These words have exact observed row ratios but names/semantics not recovered.
OPAQUE_SCALE = (468, 472, 832, 836, 1508, 1512, 1720)
# 1732 = unchanged high bits + 16-bit row count. Treat as empirical only.
OPAQUE_LOW16 = (1732,)


def u32(b, p):
    return struct.unpack_from("<I", b, p)[0]


def set32(b, p, v):
    struct.pack_into("<I", b, p, v)


@dataclass(frozen=True)
class Span:
    role: str
    buffer: str
    start: int
    size: int
    first: int
    last: int
    stream: int

    @property
    def end(self):
        return self.start + self.size


def spans_overlap(a, b):
    return a.buffer == b.buffer and max(a.start, b.start) < min(a.end, b.end)


def assert_nonconflict(spans):
    for a, b in itertools.combinations(spans, 2):
        if spans_overlap(a, b):
            need(
                a.stream == b.stream and (a.last < b.first or b.last < a.first),
                f"live alias {a} {b}",
            )


def extract(raw):
    p = parse(raw)
    a = inspect(raw, True)
    need(len(p["blocks"]) == 1 and p["blocks"][0]["tag"] == 211, "tag211 single block")
    b = p["blocks"][0]
    need(
        [x["shape_vector_a"] for x in p["inputs"]] == [[1, 1, 4096, C], [1, 1, 4096, F]]
        and [x["shape_vector_a"] for x in p["outputs"]] == [[1, 1, 4096, C]],
        "root I/O geometry",
    )
    blobs = {x["view_id"]: x for x in b["embedded_blobs"]}
    groups = []
    static = {}
    for g in a["blocks"][0]["groups"]:
        need(
            g["bytes"] == 1744 and g["frames"] == 22 and g["mapping_count"] == 15,
            "stream profile",
        )
        cl = blobs[g["view_id"]]
        data = raw[cl["offset"] : cl["offset"] + cl["bytes"]]
        maps = {
            m["words"][2]: m for m in b["map_records"] if m["group_index"] == g["index"]
        }
        need(set(maps) == set(ROLES), "mapping position profile")
        bindings = {}
        masked = bytearray(data)
        for pos, role in ROLES.items():
            w = maps[pos]["words"]
            v = b["views"][w[6]]
            buf = b["buffers"][v["buffer_id"]]
            off = u32(raw, v["offset"] + 44)
            add = w[4]
            start = off + add
            flag = buf["flag"]
            need(
                w[:2] == [44, 4]
                and w[3] == 4
                and w[5] == 8
                and w[7:] == [0, 12, 8, 603980818, 8192],
                "map encoding profile",
            )
            size = STATIC[role] if role in STATIC else v["declared_bytes"]
            if role in ("x", "gate", "y"):
                size = (4096 // b["map_group_count"]) * (F if role == "gate" else C) * 2
            need(
                (
                    flag == 260
                    if role in STATIC
                    else flag == 257
                    if role in ("x", "gate")
                    else flag == 258
                    if role == "y"
                    else flag == 259
                ),
                "logical role flag",
            )
            need(start + size <= buf["declared_bytes"], "mapping span outside buffer")
            rec = {
                "view": w[6],
                "buffer": v["buffer_id"],
                "offset": start,
                "view_offset": off,
                "addend": add,
                "bytes": size,
                "word": u32(data, pos),
                "role": role,
                "access": ACCESS[pos],
            }
            if role in bindings:
                need(
                    all(
                        rec[k] == bindings[role][k]
                        for k in ("buffer", "offset", "bytes", "view", "word")
                    ),
                    "producer/consumer mapping mismatch",
                )
            else:
                bindings[role] = rec
            if role in STATIC:
                need(
                    w[6] in blobs
                    and blobs[w[6]]["flag"] == 260
                    and blobs[w[6]]["bytes"] == size,
                    "static blob",
                )
                digest = blobs[w[6]]["sha256"]
                need(
                    role not in static or static[role] == digest,
                    "shared weight identity",
                )
                static[role] = digest
            set32(masked, pos, 0)
        h = 4096 // b["map_group_count"]
        j = bindings["x"]["offset"] // (h * C * 2)
        need(
            j * h * C * 2 == bindings["x"]["offset"]
            and bindings["gate"]["offset"] == j * h * F * 2
            and bindings["y"]["offset"] == j * h * C * 2,
            "row slice agreement",
        )
        groups.append(
            {
                "index": g["index"],
                "row_start": j * h,
                "rows": h,
                "data": data,
                "masked": bytes(masked),
                "bindings": bindings,
                "sha256": sha(data),
            }
        )
    need(
        sorted(x["row_start"] for x in groups)
        == list(range(0, 4096, 4096 // len(groups))),
        "complete disjoint rows",
    )
    ts = []
    live = {"u": (0, 1), "v": (1, 2), "g": (2, 3), "d": (3, 4)}
    for g in groups:
        for r, (a, z) in live.items():
            x = g["bindings"][r]
            ts.append(
                Span(r, str(x["buffer"]), x["offset"], x["bytes"], a, z, g["index"])
            )
    assert_nonconflict(ts)
    return {
        "raw_sha256": sha(raw),
        "static": static,
        "groups": groups,
        "temporary_capacity": sum(
            x["declared_bytes"] for x in b["buffers"].values() if x["flag"] == 259
        ),
        "spans": [asdict(x) for x in ts],
    }


def lower_symbolic(source):
    """Re-encode known numerical geometry fields; preserve opaque words except
    explicitly observed proportional fields. Mapping slots remain separate symbols.
    The only supported transform is P6-like 4096->1024 GH. No actual DLA emitted.
    """
    need(
        len(source["groups"]) == 1 and source["groups"][0]["rows"] == 4096,
        "source whole graph",
    )
    src = source["groups"][0]["masked"]
    frames, _ = packet_frames(src)
    valid = {f["offset"] for f in frames}
    need(set(NAMED) <= valid, "named frame anchors")
    c = Catalog.load()
    out = bytearray(src)
    changes = []
    for off, fields in NAMED.items():
        parts = {}
        for typ, base, field in fields:
            parts.setdefault((typ, base), []).append(field)
        for (typ, base), names in parts.items():
            start = off + 4 + base
            end = start + SIZES[typ]
            old, opaque = c.decode(typ, src[start:end])
            new = dict(old)
            for k in names:
                need(old[k] > 0 and old[k] % 4 == 0, "named geometry exact division")
                new[k] = old[k] // 4
                changes.append(
                    {
                        "frame": off,
                        "type": typ,
                        "field": k,
                        "old": old[k],
                        "new": new[k],
                    }
                )
            out[start:end] = struct.pack(
                "<" + "I" * (SIZES[typ] // 4), *c.encode_words(typ, new, opaque)
            )
    for pos in OPAQUE_SCALE:
        n = u32(src, pos)
        need(n and n % 4 == 0 and pos not in ROLES, "opaque ratio")
        set32(out, pos, n // 4)
        changes.append(
            {
                "offset": pos,
                "old": n,
                "new": n // 4,
                "qualification": "observed ratio, semantic name unknown",
            }
        )
    for pos in OPAQUE_LOW16:
        n = u32(src, pos)
        need(n & 65535 == 4096, "opaque low row field")
        set32(out, pos, (n & ~65535) | 1024)
        changes.append(
            {
                "offset": pos,
                "old": n,
                "new": (n & ~65535) | 1024,
                "qualification": "observed low16 row value",
            }
        )
    need(all(u32(out, pos) == 0 for pos in ROLES), "symbolic address changed")
    need(
        [(f["offset"], f["bytes"]) for f in packet_frames(out)[0]]
        == [(f["offset"], f["bytes"]) for f in frames],
        "packet layout preserved",
    )
    return bytes(out), changes
