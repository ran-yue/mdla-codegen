"""Named NP7 V5_0 fields, restricted observed MLP command layouts.
No executable DLA writer. All resource units/ordering remain unqualified.
"""

import json
import struct
from dataclasses import dataclass
from pathlib import Path

from .device_plan import need

ROOT = Path(__file__).resolve().parents[1]
SIZES = {
    "CFG_FLOW": 48,
    "CFLD_CFG": 20,
    "CBLD_CFG": 56,
    "CBLD_ACT": 36,
    "CBLD_WT": 28,
    "CONV_CFG": 68,
    "STE_CFG": 76,
}
VOP = {
    "CFG_FLOW": 1,
    "CFLD_CFG": 1,
    "CBLD_CFG": 1,
    "CBLD_ACT": 2,
    "CBLD_WT": 5,
    "CONV_CFG": 1,
    "STE_CFG": 1,
}


@dataclass(frozen=True)
class Field:
    word: int
    shift: int
    width: int

    @property
    def mask(self):
        return ((1 << self.width) - 1) << self.shift


class Catalog:
    def __init__(self, raw):
        need(set(raw) == set(SIZES), "catalog types")
        self.fields = {}
        self.masks = {}
        for typ, fs in raw.items():
            masks = [0] * (SIZES[typ] // 4)
            fields = {}
            for name, f in fs.items():
                v = Field(f["word"], f["shift"], f["width"])
                need(
                    0 <= v.word < len(masks)
                    and 0 <= v.shift < 32
                    and 1 <= v.width <= 32 - v.shift,
                    "field range",
                )
                need(not masks[v.word] & v.mask, "overlap")
                masks[v.word] |= v.mask
                fields[name] = v
            self.fields[typ] = fields
            self.masks[typ] = masks

    @classmethod
    def load(cls, path=ROOT / "fixtures/geometry-fields.json"):
        return cls(json.loads(Path(path).read_text()))

    def decode(self, typ, body):
        need(typ in SIZES and len(body) == SIZES[typ], "body length")
        w = struct.unpack("<" + "I" * (len(body) // 4), body)
        need(w[0] & 15 == VOP[typ], "op_index")
        return {
            n: (w[f.word] & f.mask) >> f.shift for n, f in self.fields[typ].items()
        }, tuple(x & ~m for x, m in zip(w, self.masks[typ]))

    def encode_words(self, typ, values, opaque):
        """Independent field packing; returns abstract words, not a runnable program."""
        fs = self.fields[typ]
        need(set(values) == set(fs), "incomplete fields")
        need(len(opaque) == len(self.masks[typ]), "opaque words")
        w = list(opaque)
        for i, v in enumerate(w):
            need(
                type(v) is int and 0 <= v <= 0xFFFFFFFF and not v & self.masks[typ][i],
                "opaque overlap",
            )
        for n, f in fs.items():
            v = values[n]
            need(type(v) is int and 0 <= v < 1 << f.width, "value range " + n)
            w[f.word] |= v << f.shift
        need(w[0] & 15 == VOP[typ], "opcode")
        return tuple(w)
