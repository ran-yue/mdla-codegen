"""Build an offline layout fixture with artificial words and pattern parameters."""

import json
import struct
from pathlib import Path

from backend.device_plan import need, parse
from backend.multiflow39 import (
    NAMED,
    OPAQUE_LOW16,
    OPAQUE_SCALE,
    ROLES,
    STATIC,
    extract,
    set32,
    u32,
)
from backend.resource_fields import VOP, Catalog

FIXTURES = Path(__file__).resolve().parent / "fixtures"
PACKETS = (
    (0, 56),
    (56, 124),
    (180, 72),
    (252, 80),
    (336, 56),
    (392, 36),
    (428, 64),
    (492, 104),
    (596, 80),
    (688, 56),
    (744, 112),
    (856, 104),
    (960, 80),
    (1040, 56),
    (1096, 124),
    (1220, 72),
    (1292, 80),
    (1376, 56),
    (1432, 36),
    (1468, 64),
    (1532, 104),
    (1636, 104),
)
STATIC_IDS = {"wu": 1, "bu": 2, "wd": 3, "bd": 4}
SCRATCH_BASE = {0: 0x1000, 8: 0x12000}
WHOLE_SCRATCH = {"u": (8, 0), "v": (8, 40 * 1024**2), "g": (8, 0), "d": (0, 0)}


def parameters(role):
    """Each tensor has a distinct four-element periodic test pattern."""
    pattern = struct.pack("<4e", 0.0, 0.5, -0.5, float(STATIC_IDS[role]))
    return pattern * (STATIC[role] // len(pattern))


def example_words(rows, scratch):
    """Construct test words from empty storage, including row-dependent fields."""
    commands = bytearray(1744)
    for sequence, (offset, length) in enumerate(PACKETS):
        # The fixture's artificial selector is 15 throughout.
        header = 0xA5000F00 | (sequence << 12) | (length // 4 - 1)
        set32(commands, offset, header)

    fields = Catalog.load().fields
    for frame, entries in NAMED.items():
        for kind, body_offset, name in entries:
            start = frame + 4 + body_offset
            set32(commands, start, VOP[kind])
            field = fields[kind][name]
            offset = start + field.word * 4
            old = u32(commands, offset)
            set32(commands, offset, (old & ~field.mask) | (rows << field.shift))

    for factor, offset in enumerate(OPAQUE_SCALE, 1):
        set32(commands, offset, factor * rows)
    for offset in OPAQUE_LOW16:
        set32(commands, offset, 0x12340000 | rows)

    for offset, role in ROLES.items():
        address_token = 0
        if role in scratch:
            buffer, byte_offset = scratch[role]
            address_token = SCRATCH_BASE[buffer] + byte_offset // 16
        elif role in STATIC_IDS:
            address_token = 0x340000 + STATIC_IDS[role] * 0x1000
        set32(commands, offset, address_token)
    return bytes(commands)


def single_stream_fixture():
    layout = json.loads((FIXTURES / "gh-framing.json").read_text(encoding="utf-8"))
    segments = []
    for record in layout["pieces"]:
        segments.append(bytes.fromhex(record["before"]))
        role = record["role"]
        segments.append(
            example_words(4096, WHOLE_SCRATCH)
            if role == "commands"
            else parameters(role)
        )
    segments.append(bytes.fromhex(layout["trailer"]))
    return b"".join(segments)


def substitute_reference_blobs(raw):
    """Build a synthetic oracle directly from an existing reference's own layout."""
    groups = extract(raw)["groups"]
    block = parse(raw)["blocks"][0]
    static_views = {
        binding["view"]: role
        for role, binding in groups[0]["bindings"].items()
        if role in STATIC
    }
    result = bytearray(raw)
    for blob in block["embedded_blobs"]:
        view = blob["view_id"]
        if blob["flag"] == 260:
            data = parameters(static_views[view])
        else:
            need(blob["flag"] == 261, "unknown embedded blob")
            group = groups[view]  # P6 and P10 command views equal their group IDs.
            bindings = group["bindings"]
            scratch = {
                r: (bindings[r]["buffer"], bindings[r]["offset"]) for r in WHOLE_SCRATCH
            }
            data = example_words(group["rows"], scratch)
        need(len(data) == blob["bytes"], "substitute blob length")
        start = blob["offset"]
        result[start : start + len(data)] = data
    return bytes(result)
