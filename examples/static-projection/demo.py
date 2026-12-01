"""Reproduce the AOT33 Q projection from an AOT31 dynamic program (stdlib only)."""

from argparse import ArgumentParser
from array import array
from hashlib import sha256
import json
from pathlib import Path
import struct
import sys
from zipfile import ZipFile


HERE = Path(__file__).resolve().parent
M, N, K = 4096, 640, 640


def words(*items):
    return struct.pack(f"<{len(items)}I", *items)


def write_word(storage, offset, value):
    struct.pack_into("<I", storage, offset, value)


def read_word(storage, offset):
    return struct.unpack_from("<I", storage, offset)[0]


def record(payload):
    return words(len(payload)) + payload


def digest(data):
    return sha256(data).hexdigest()


def verify(label, data, expected):
    actual = digest(data)
    if actual != expected:
        raise ValueError(f"{label}: expected {expected}, got {actual}")
    print(f"{label}: {actual}")


def little_endian_bits(items):
    result = array("H", items)
    if sys.byteorder != "little":
        result.byteswap()
    return result.tobytes()


def synthetic_weights():
    return little_endian_bits(0x3000 + (i & 1023) for i in range(N * K))


def pack_weights(logical):
    """Emit 4 lanes, 16-row output tiles, 8-column input tiles, then 4 rows."""
    packed = bytearray()
    for lane in range(4):
        for n_tile in range(N // 16):
            for k_tile in range(K // 8):
                for row_in_lane in range(4):
                    row = n_tile * 16 + lane * 4 + row_in_lane
                    start = 2 * (row * K + k_tile * 8)
                    packed.extend(logical[start:start + 16])
    return bytes(packed)


def reference_output(sample):
    """The signed one-hot activation selects a column; no FP rounding is needed."""
    rows = []
    for r in range(K):
        column = (r + sample * M) % K
        sign = (r & 1) << 15
        rows.append(little_endian_bits(sign ^ (0x3000 + ((n * K + column) & 1023))
                                       for n in range(N)))
    return b"".join(rows[r % K] for r in range(M))


def set_field(command, base, word, shift, width, value):
    mask = ((1 << width) - 1) << shift
    pos = base + word * 4
    write_word(command, pos, (read_word(command, pos) & ~mask) | (value << shift))


def lower(seed, packed, early):
    """Specialize the original AOT32 lowering to the hash-pinned AOT31 seed."""
    # The hash gate in main fixes the input record layout. Keep opaque bytes.
    command = bytearray(seed[1525:1893])
    load, weight, conv = 60, 116, 184
    set_field(command, load, 0, 6, 3, 1)             # wt_src = static
    set_field(command, load, 10, 9, 1, int(early))    # wt_early_start_en
    set_field(command, weight, 2, 0, 32, N * K // 128)  # wt_bank_pitch
    set_field(command, weight, 1, 0, 32, 0)           # symbolic wt_baddr
    set_field(command, conv, 1, 0, 1, 1)             # dde_ob_2xacc
    set_field(command, conv, 1, 10, 1, int(early))    # dde_early_start_enable_w
    set_field(command, conv, 1, 12, 1, 0)            # dde_dynamic_wt_en

    tables = bytearray(seed[272:1185])
    write_word(tables, 384 - 272 + 28, 260)           # input buffer -> static
    weight_view = 1014 - 272
    for field in (72, 76, 80):
        write_word(tables, weight_view + field, 0)
    for shape in (100, 132):
        start = weight_view + shape
        tables[start:start + 16] = words(N, 1, 1, K)
    # Drop the inner weight binding. Keep the activation and output bindings.
    inner = record(words(100, 1, 0) + seed[1185 + 108:1489])
    blobs = record(words(2, 0) + words(8, 3, 0, len(packed) + 8, len(packed), 0)
                   + packed + words(8, 0, 0, len(command) + 8, len(command), 0)
                   + command)
    body = seed[84:272] + tables + inner + blobs + seed[1893:2145]
    block = words(len(body) + 28, len(body) + 24) + seed[60:84] + body
    # Root input count shrinks from 2 to 1. The old root entries are 80 bytes.
    tail = words(192, 92, 88, 1) + seed[2145 + 16:2145 + 100] + seed[2145 + 180:2429]
    header = bytearray(seed[:52])
    footer = seed[2429:]
    footer_pos = len(header) + len(block) + len(tail)
    for pos, val in ((0, footer_pos + len(footer) - 4), (20, footer_pos - 20),
                     (32, footer_pos - 32), (36, footer_pos - 36),
                     (40, len(header) + len(block) - 44)):
        write_word(header, pos, val)
    return bytes(header) + block + tail + footer


def bind(symbolic, recipe):
    """Apply the historical allocator's reported view bijection and weight word."""
    renaming = recipe["view_renaming"]
    if sorted(renaming) != list(range(4)):
        raise ValueError("expected a bijection of four views")
    result = bytearray(symbolic)
    begin = 540
    end = begin
    views = {}
    for _ in renaming:
        size = read_word(symbolic, end) + 4
        view = bytearray(symbolic[end:end + size])
        new_id = renaming[read_word(view, 8)]
        write_word(view, 8, new_id)
        views[new_id] = view
        end += size
    result[begin:end] = b"".join(views[i] for i in range(4))
    # Command group, three maps, two inner I/Os, two blobs, two root I/Os.
    for pos in (104, 152, 200, 248, 1185 + 48, 1185 + 152,
                1433 - 20, 820657 - 20, 821297 + 20, 821393 + 20):
        write_word(result, pos, renaming[read_word(symbolic, pos)])
    write_word(result, 820657 + 120, recipe["weight_relocation_word"])
    return bytes(result)


def compare_capture(archive, name, expected):
    if archive.read(name) != expected:
        raise ValueError(f"{name}: capture differs from host result")
    print(f"{name}: capture identical ({len(expected):,} bytes)")


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--capture", type=Path, help="optional original AOT33 phone-result ZIP")
    args = parser.parse_args()
    oracle = json.loads((HERE / "oracle.json").read_text(encoding="utf-8"))
    seed = (HERE / "q-dynamic.dla").read_bytes()
    verify("dynamic seed", seed, oracle["seed"])
    logical = synthetic_weights()
    packed = pack_weights(logical)
    verify("logical FP16 weights", logical, oracle["logical_weights"])
    verify("packed FP16 weights", packed, oracle["packed_weights"])
    with_capture = {}
    for name, recipe in oracle["programs"].items():
        symbolic = lower(seed, packed, name == "Q-ON")
        verify(f"{name} symbolic", symbolic, recipe["symbolic_sha256"])
        bound = bind(symbolic, recipe)
        verify(f"{name} bound", bound, recipe["bound_sha256"])
        with_capture[name + ".dla"] = bound
        with_capture[name + "-bound.dla"] = bound
    for sample, expected in enumerate(oracle["device_output_sha256"]):
        output = reference_output(sample)
        verify(f"signed one-hot output {sample}", output, expected)
        for name in oracle["programs"]:
            with_capture[f"{name}-raw-{sample}.f16le"] = output
    if args.capture:
        with ZipFile(args.capture) as archive:
            for name, expected in with_capture.items():
                compare_capture(archive, name, expected)


if __name__ == "__main__":
    main()
