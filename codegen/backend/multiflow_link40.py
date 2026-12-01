from __future__ import annotations

from dataclasses import dataclass
from struct import iter_unpack

from .device_plan import cache_payload, need, parse, sha
from .multiflow39 import (
    ROLES,
    STATIC,
    C,
    F,
    Span,
    assert_nonconflict,
    extract,
    lower_symbolic,
    set32,
    u32,
)
from .words import pack, sized

TILE_ROWS = 1024
STREAMS = 4
MIB = 1024**2
SOURCE_SHA256 = "d388180b132faed3a09222beb19763103f073cd1e27a52cb57cb42b87fd028bf"
TEMP_ROLES = ("u", "v", "g", "d")
ROOT_ROLES = ("x", "gate", "y")
LIVE = {"u": (0, 1), "v": (1, 2), "g": (2, 3), "d": (3, 4)}
# Logical buffer index and offset in MiB for the observed GH plan.
PLACEMENT = (
    ((8, 45), (0, 0), (8, 45), (0, 0)),
    ((8, 35), (8, 0), (8, 35), (0, 5)),
    ((8, 20), (8, 30), (8, 20), (8, 25)),
    ((8, 5), (8, 15), (8, 5), (8, 10)),
)


def tile_role(index, role):
    return f"{index}:{role}"


def stream_role(index):
    return f"command:{index}"


@dataclass(frozen=True)
class Ordering:
    views: tuple[str, ...]
    blobs: tuple[str, ...]


def tile_roles(index):
    return tuple(tile_role(index, role) for role in TEMP_ROLES)


DEFAULT_ORDER = Ordering(
    tuple(stream_role(i) for i in range(STREAMS))
    + tile_roles(1)
    + tile_roles(2)
    + tile_roles(3)
    + ("x", "gate", "bd", "bu", "wd", "wu")
    + tile_roles(0)
    + ("y",),
    ("wu", "wd", "bu", "bd") + tuple(stream_role(i) for i in reversed(range(STREAMS))),
)


def reference_order(raw):
    """Read only the numbering and record order from an independent reference."""
    b = parse(raw)["blocks"][0]
    groups = extract(raw)["groups"]
    need(len(groups) == STREAMS, "reference stream count")
    role_by_view = {}
    for group in groups:
        i = group["index"]
        need(group["row_start"] == (STREAMS - 1 - i) * TILE_ROWS, "reference rows")
        for role, binding in group["bindings"].items():
            key = tile_role(i, role) if role in TEMP_ROLES else role
            view = binding["view"]
            need(role_by_view.get(view, key) == key, "reference logical view alias")
            role_by_view[view] = key
    commands = [m["view_id"] for m in b["embedded_blobs"] if m["flag"] == 261]
    need(set(commands) == set(range(STREAMS)), "reference command view numbering")
    role_by_view.update({i: stream_role(i) for i in commands})
    need(set(role_by_view) == set(b["views"]), "reference view coverage")
    need(list(b["views"]) == list(range(len(role_by_view))), "reference view ordering")
    return Ordering(
        tuple(role_by_view[i] for i in b["views"]),
        tuple(role_by_view[m["view_id"]] for m in b["embedded_blobs"]),
    )


def checked_word(data, offset, expected, value):
    need(u32(data, offset) == expected, "source framing")
    set32(data, offset, value)


def link(source, ordering=DEFAULT_ORDER):
    """Build the bounded GH four-stream DLA from the single-stream program."""
    need(sha(source) == SOURCE_SHA256, "qualified single-stream source identity")
    return _link_verified_source(source, ordering)


def _link_verified_source(source, ordering):
    p = parse(source)
    b = p["blocks"][0]
    original = extract(source)
    bindings = original["groups"][0]["bindings"]
    stream, _ = lower_symbolic(original)
    ids = {role: i for i, role in enumerate(ordering.views)}
    need(
        len(ids) == len(ordering.views) and set(ids) == set(DEFAULT_ORDER.views),
        "view order",
    )
    need(
        set(ordering.blobs) == set(DEFAULT_ORDER.blobs)
        and len(set(ordering.blobs)) == len(ordering.blobs),
        "blob order",
    )
    need(all(ids[stream_role(i)] == i for i in range(STREAMS)), "command order")

    q = b["offset"] + 32
    r = q + 4 + u32(source, q)
    end_tables = r + 4 + u32(source, r)
    embedded = end_tables + 4 + u32(source, end_tables)
    after_embedded = embedded + 4 + u32(source, embedded)
    end_block = b["offset"] + b["bytes"]
    footer = p["footer_offset"]
    old_views = b["views"]

    # Build the 16 scratch views and qualify all live intervals independently
    # of the source/archive's record numbering.
    spans = []
    scratch = {}
    for i, positions in enumerate(PLACEMENT):
        for role, (buffer, offset_mib) in zip(TEMP_ROLES, positions):
            size = bindings[role]["bytes"] // STREAMS
            offset = offset_mib * MIB
            scratch[tile_role(i, role)] = (buffer, offset, size)
            spans.append(Span(role, str(buffer), offset, size, *LIVE[role], i))
    assert_nonconflict(spans)
    capacities = {
        buffer: max(
            offset + size for bid, offset, size in scratch.values() if bid == buffer
        )
        for buffer in (0, 8)
    }

    # The source streams supply the two existing buffer base tokens. Checked
    # relative offsets use the observed 16-byte units within their own buffer.
    bases = {
        bindings[k]["buffer"]: bindings[k]["word"] - bindings[k]["offset"] // 16
        for k in ("u", "d")
    }
    need(set(bases) == set(capacities), "scratch base coverage")
    for role in TEMP_ROLES:
        old = bindings[role]
        need(
            old["offset"] % 16 == 0
            and old["word"] == bases[old["buffer"]] + old["offset"] // 16,
            "source scratch units",
        )

    original_maps = {m["words"][2]: m["words"] for m in b["map_records"]}
    need(set(original_maps) == set(ROLES), "source relocation coverage")
    commands, map_groups = {}, []
    source_header = source[q + 16 : q + 44]
    for i in range(STREAMS):
        code = bytearray(stream)
        row = (STREAMS - 1 - i) * TILE_ROWS
        records = []
        for slot, role in ROLES.items():
            key = tile_role(i, role) if role in TEMP_ROLES else role
            w = list(original_maps[slot])
            w[6] = ids[key]
            if role in TEMP_ROLES:
                buffer, offset, size = scratch[key]
                need(
                    offset % 16 == 0 and offset + size <= capacities[buffer],
                    "scratch map bounds",
                )
                word = bases[buffer] + offset // 16
            elif role in ROOT_ROLES:
                row_bytes = (F if role == "gate" else C) * 2
                w[4] = row * row_bytes
                need(
                    w[4] + TILE_ROWS * row_bytes <= bindings[role]["bytes"],
                    "root slice extent",
                )
                need(bindings[role]["word"] == 0, "root map placeholder")
                word = 0
            else:
                word = bindings[role]["word"]
            need(u32(code, slot) == 0, "symbolic relocation slot")
            set32(code, slot, word)
            records.append(pack(*w))
        group_id = ids[stream_role(i)]
        header = bytearray(source_header)
        checked_word(header, 4, 0, group_id)
        map_groups.append(sized(bytes(header) + b"".join(records)))
        commands[stream_role(i)] = bytes(code)
    maps = sized(pack(STREAMS, 0) + b"".join(map_groups))

    buffers = []
    for i, desc in b["buffers"].items():
        old = source[desc["offset"] : desc["offset"] + 48]
        record = bytearray(old)
        if i in capacities:
            set32(record, 16, capacities[i])
        buffers.append(bytes(record))
    need(len(buffers) == 10 and b["buffers"][9]["flag"] == 261, "source command buffer")
    for i in range(1, STREAMS):
        record = bytearray(buffers[9])
        checked_word(record, 8, 9, 9 + i)
        buffers.append(bytes(record))

    views = []
    for key in ordering.views:
        if key.startswith("command:"):
            i = int(key.rsplit(":", 1)[1])
            source_view = old_views[0]
            start = source_view["offset"]
            rec = bytearray(source[start : start + source_view["record_bytes"]])
            checked_word(rec, 8, 0, ids[key])
            checked_word(rec, 32, 9, 9 + i)
        else:
            role = key.rsplit(":", 1)[-1]
            old = bindings[role]
            source_view = old_views[old["view"]]
            start = source_view["offset"]
            rec = bytearray(source[start : start + source_view["record_bytes"]])
            checked_word(rec, 8, old["view"], ids[key])
            if key in scratch:
                buffer, offset, extent = scratch[key]
                checked_word(rec, 20, old["bytes"], extent)
                checked_word(rec, 32, old["buffer"], buffer)
                checked_word(rec, 44, old["view_offset"], offset)
                for pos in (108, 140):
                    rows = u32(rec, pos)
                    need(
                        rows * (8 if role in ("u", "d") else 1) == STREAMS * TILE_ROWS,
                        "source view rows",
                    )
                    set32(rec, pos, rows // STREAMS)
        views.append(bytes(rec))
    buffers_views = sized(
        pack(8 + 48 * len(buffers), len(buffers), 0)
        + b"".join(buffers)
        + sized(pack(len(views), 0) + b"".join(views))
        + source[end_tables - 5 : end_tables]
    )

    inner_io = bytearray(source[end_tables:embedded])
    for off, role in ((48, "gate"), (140, "x"), (244, "y")):
        checked_word(inner_io, off, bindings[role]["view"], ids[role])
    blobs = {v["view_id"]: v for v in b["embedded_blobs"]}
    for role in STATIC:
        old = blobs[bindings[role]["view"]]
        commands[role] = source[old["offset"] : old["offset"] + old["bytes"]]
    parts = []
    for role in ordering.blobs:
        data = commands[role]
        parts.append(pack(8, ids[role], 0, len(data) + 8, len(data), 0) + data)
    blob_table = sized(pack(len(parts), 0) + b"".join(parts))

    # This list has one leader plus one entry per command group in both
    # observed layouts. Keep the following (unrelated) record byte-identical.
    aux = [x[0] for x in iter_unpack("<I", source[after_embedded:end_block])]
    need(
        (aux[0], aux[13], aux[17], aux[18], aux[20], aux[21], aux[22])
        == (248, 96, 80, 72, 68, 40, 2)
        and aux[28:32] == [4, 1, 4, 5],
        "source group auxiliary framing",
    )
    additional = 16 * (STREAMS - 1)
    for index in (0, 13, 17, 18, 20, 21):
        aux[index] += additional
    aux[22] = STREAMS + 1
    aux[32:32] = [word for i in range(2, STREAMS + 1) for word in (4, i, 4, 5)]

    root_io = bytearray(source[end_block:footer])
    for record, role in zip(p["inputs"] + p["outputs"], ROOT_ROLES):
        checked_word(
            root_io,
            record["record_offset"] - end_block + 20,
            bindings[role]["view"],
            ids[role],
        )
    body = maps + buffers_views + bytes(inner_io) + blob_table + pack(*aux)
    block = pack(len(body) + 28, len(body) + 24) + source[60:84] + body
    header = bytearray(source[:52])
    foot = 52 + len(block) + len(root_io)
    checked_word(
        header, 16, b["buffers"][0]["declared_bytes"] // 256, capacities[0] // 256
    )
    for pos, value in (
        (0, foot + len(source[footer:]) - 4),
        (20, foot - 20),
        (32, foot - 32),
        (36, foot - 36),
        (40, 52 + len(block) - 44),
    ):
        set32(header, pos, value)
    linked = bytes(header) + block + root_io + source[footer:]
    result = extract(linked)
    need(
        result["static"] == original["static"] and len(result["groups"]) == STREAMS,
        "linked resources and streams",
    )
    return linked


def qualify_cache(source_cache, reference_cache, canonical=False):
    """Release only a known-vendor-equivalent payload with its original envelope."""
    _, single = cache_payload(source_cache)
    offset, reference = cache_payload(reference_cache)
    order = DEFAULT_ORDER if canonical else reference_order(reference)
    linked = link(single, order)
    if linked != reference:
        first = next(
            (i for i, (a, b) in enumerate(zip(linked, reference)) if a != b),
            min(len(linked), len(reference)),
        )
        raise ValueError(
            f"four-flow reference differs at byte {first}, lengths {len(linked)}/{len(reference)}"
        )
    return reference_cache[:offset] + linked
