"""Read-only audit subset from AOT40 engine/compiler/legacy_envelope.py."""

import hashlib
import json
import shlex
import struct

MAGIC = {909741338: 6, 944962842: 7}


MAX = 128 * 1024 * 1024


def need(b, s):
    if not b:
        raise ValueError(s)


def sha(b):
    return hashlib.sha256(b).hexdigest()


def words(b, p, n):
    need(0 <= p <= len(b) and 0 <= n <= (len(b) - p) // 4, "word bounds")
    return struct.unpack_from("<" + "I" * n, b, p)


def decode(b):
    need(48 <= len(b) <= MAX, "size bounds")
    w = words(b, 0, 12)
    need(w[0] == len(b) - 4 and w[1:3] == (12, 8), "legacy envelope")
    need(w[3] in MAGIC, "unknown legacy magic")
    root = 20 + w[5]
    need(root == 32 + w[8] == 36 + w[9] and 48 <= root <= len(b) - 16, "footer links")
    # The field at byte 40 is an observed forward offset, not a claimed type.
    need(48 <= 40 + w[10] < root, "body link bounds")
    h = words(b, root, 4)
    records = []
    p = root + 16
    if h == (0, 8, 0, 0):
        need(p == len(b), "trailing data after empty footer")
    else:
        need(
            h[0] == 1 and h[1] == len(b) - root - 8 and 0 < h[2] <= 64 and h[3] == 0,
            "metadata footer header",
        )
        for _ in range(h[2]):
            n, ref, tag, z, a, c, z2, d, ln, z3 = words(b, p, 10)
            need(
                n >= 36 and n == ln + 36 and p + 4 + n <= len(b), "metadata record size"
            )
            need(
                (ref, z, z2, z3) == (8, 0, 0, 0)
                and (a, c, d) == (n - 16, n - 24, n - 28),
                "metadata record links",
            )
            raw = b[p + 40 : p + 40 + ln]
            try:
                text = raw.decode("utf-8")
            except UnicodeDecodeError:
                raise ValueError("metadata encoding")
            need("\x00" not in text, "metadata embedded NUL")
            if tag == 0x35EC:
                obj = json.loads(text)
                need(isinstance(obj, dict), "metadata JSON must be object")
                kind = "json"
            elif tag == 0x25EC:
                obj = shlex.split(text)
                kind = "compiler-options"
            else:
                obj = None
                kind = "unknown"
            records.append(
                {
                    "tag": hex(tag),
                    "kind": kind,
                    "offset": p + 40,
                    "length": ln,
                    "text": text,
                    "value": obj,
                }
            )
            p += 4 + n
        need(p == len(b), "metadata count/trailing bytes")
    opts = [r["value"] for r in records if r["kind"] == "compiler-options"]
    need(len(opts) <= 1, "duplicate compiler option records")
    opt = opts[0] if opts else []
    return {
        "bytes": len(b),
        "sha256": sha(b),
        "legacy_magic": hex(w[3]),
        "observed_format_family": MAGIC[w[3]],
        "header_words": list(w),
        "footer_offset": root,
        "footer_bytes": len(b) - root,
        "body_sha256": sha(b[:root]),
        "body_without_total_length_sha256": sha(b[4:root]),
        "records": records,
        "relax_fp32_marker": ("--relax-fp32" in opt) if opts else None,
        "options_arch": option(opt, "--arch"),
        "options_l1_kb": option(opt, "--l1-size-kb"),
        "qualification": "STRUCTURAL_ONLY_NOT_EXECUTABLE_QUALIFICATION",
    }


def option(opts, key):
    vals = []
    for i, x in enumerate(opts):
        if x == key:
            need(i + 1 < len(opts), "missing option value")
            vals.append(opts[i + 1])
        elif x.startswith(key + "="):
            vals.append(x.split("=", 1)[1])
    need(len(vals) <= 1, "ambiguous option " + key)
    return vals[0] if vals else None
