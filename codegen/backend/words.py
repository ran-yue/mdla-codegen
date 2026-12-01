"""Length-prefixed little-endian record primitives from the AOT20 linker."""

import struct


def pack(*words):
    return struct.pack(f"<{len(words)}I", *words)


def sized(payload):
    return pack(len(payload)) + payload
