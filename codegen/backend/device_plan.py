"""Read-only audit subset from AOT40 engine/compiler/device_plan.py."""

import collections
import struct

from .legacy_envelope import MAX, need, sha, words
from .legacy_envelope import decode as envelope

FLAG_NAMES = {
    257: "Input",
    258: "Output",
    259: "Temporary",
    260: "Static",
    261: "unknown_261",
}


def parse(b: bytes):
    env = envelope(b)
    limit = env["footer_offset"]
    family = env["observed_format_family"]

    def w(p, n=1):
        need(0 <= p <= limit and 0 <= n <= (limit - p) // 4, "body word bounds")
        return words(b, p, n)

    def one(p):
        return w(p)[0]

    def stop(p, end):
        l = one(p) + 4
        need(l >= 4 and p + l <= end, "record length bounds")
        return p + l

    root = 40 + one(40)
    n = one(44)
    need(1 <= n <= 4096 and one(48) == 0 and 52 <= root < limit, "subgraph header")
    i = 52
    blocks = []
    for g in range(n):
        end = stop(i, root + 4)
        h = w(i, 8)
        need(
            h[1] == h[0] - 4
            and h[2] == 8
            and h[4] == 0
            and h[5] == 8
            and h[6] in (0, 1)
            and h[7] == 0,
            "subgraph framing",
        )
        q = i + 32
        r = stop(q, end)
        m = w(q, 3)
        ng = m[1]
        need(1 <= ng <= 4096 and m[2] == 0, "map table framing")
        # Multiple map groups occur in real multi-core artifacts; do not confuse
        # group count with subgraph count or assume a single physical core.
        maps = []
        mp = q + 12
        for mg in range(ng):
            me = stop(mp, r)
            mh = w(mp, 8)
            nm = mh[6]
            need(
                0 <= nm <= 100000
                and me == mp + 32 + 48 * nm
                and mh[1] == 8
                and mh[3] == 0
                and mh[4] == mh[5] + 4
                and mh[7] == 0,
                "map group framing",
            )
            for j in range(nm):
                p = mp + 32 + 48 * j
                v = w(p, 12)
                need(v[0] == 44 and v[1] == 4, "map record format")
                maps.append({"group_index": mg, "offset": p, "words": list(v)})
            mp = me
        need(mp == r, "map group table end")
        r_end = stop(r, end)
        rh = w(r, 4)
        nb = rh[2]
        need(
            0 < nb <= 100000 and rh[3] == 0 and rh[1] == 8 + 48 * nb,
            "buffer table framing",
        )
        k = r + 16
        vstart = k + 48 * nb
        need(vstart + 12 <= r_end, "buffer table bounds")
        buffers = {}
        for j in range(nb):
            p = k + 48 * j
            v = w(p, 12)
            need(
                v[:4] == (44, 4, j, 8) and v[5] == 0 and v[6] == 1,
                "buffer record format",
            )
            # Upper 32 bits zero in observed corpus; reject unverified large-buffer variant.
            buffers[j] = {
                "id": j,
                "offset": p,
                "declared_bytes": v[4],
                "flag": v[7],
                "observed_role": FLAG_NAMES.get(v[7], "unknown"),
                "tail_words": list(v[8:]),
            }
        ve = stop(vstart, r_end)
        vh = w(vstart, 3)
        nv = vh[1]
        need(0 < nv <= 200000 and vh[2] == 0, "tensor view table framing")
        p = vstart + 12
        views = {}
        for j in range(nv):
            e = stop(p, ve)
            v = w(p, 10)
            need(
                e - p in (142, 166)
                and (v[1], v[3], v[4], v[6], v[7], v[9]) == (8, 0, 8, 0, 8, 0),
                "tensor view framing",
            )
            tid = v[2]
            bid = v[8]
            size = v[5]
            need(
                tid not in views
                and bid in buffers
                and size <= buffers[bid]["declared_bytes"],
                "tensor-to-buffer link/bounds",
            )
            # Two 4-D vectors verified against YAML and runtime layout. For internal
            # views their physical meanings are not assumed. 142B views use another form.
            shape1 = shape2 = None
            if e - p == 166:
                need(
                    w(p + 84, 4) == (28, 24, 4, 0) and w(p + 116, 4) == (28, 24, 4, 0),
                    "shape vector framing",
                )
                shape1 = list(w(p + 100, 4))
                shape2 = list(w(p + 132, 4))
            views[tid] = {
                "id": tid,
                "offset": p,
                "record_bytes": e - p,
                "declared_bytes": size,
                "buffer_id": bid,
                "shape_vector_a": shape1,
                "shape_vector_b": shape2,
            }
            p = e
        need(p == ve and ve + 5 == r_end, "view table end")
        # The following framed list precedes embedded binary data. Its internal
        # semantics are left unknown; use length only to locate next table.
        bt = stop(r_end, end)
        be = stop(bt, end)
        bh = w(bt, 3)
        num = bh[1]
        need(0 <= num <= 100000 and bh[2] == 0, "embedded data table header")
        bp = bt + 12
        blobs = []
        seen_blobs = set()
        for j in range(num):
            need(bp + 24 <= be, "embedded record header bounds")
            v = w(bp, 6)
            tid = v[1]
            sz = v[4]
            need(
                (v[0], v[2], v[3], v[5]) == (8, 0, sz + 8, 0)
                and bp + 24 + sz <= be
                and tid in views
                and tid not in seen_blobs,
                "embedded record framing/link",
            )
            view = views[tid]
            buf = buffers[view["buffer_id"]]
            need(
                buf["flag"] in (260, 261)
                and sz == view["declared_bytes"] == buf["declared_bytes"],
                "embedded record size/role",
            )
            seen_blobs.add(tid)
            blobs.append(
                {
                    "view_id": tid,
                    "buffer_id": buf["id"],
                    "flag": buf["flag"],
                    "offset": bp + 24,
                    "bytes": sz,
                    "sha256": sha(b[bp + 24 : bp + 24 + sz]),
                }
            )
            bp += 24 + sz
        need(bp == be, "embedded table end")
        # One embedded blob per observed static/261 buffer. Fail closed on
        # unknown variant; preserve record identity but not the original bytes.
        need(
            collections.Counter(x["buffer_id"] for x in blobs)
            == collections.Counter(
                x["id"] for x in buffers.values() if x["flag"] in (260, 261)
            ),
            "embedded table coverage",
        )
        blocks.append(
            {
                "index": g,
                "offset": i,
                "bytes": end - i,
                "tag": h[3],
                "observed_header_flag": h[6],
                "map_group_count": ng,
                "map_records": maps,
                "buffers": buffers,
                "views": views,
                "embedded_blobs": blobs,
                "unparsed_body_bytes": end - r_end,
                "unparsed_after_embedded_bytes": end - be,
            }
        )
        i = end
    need(i == root + 4, "subgraph list end")
    # Root lists: two relative links point one word before the output list;
    # verified against exact count and bounds, not treated as a general format.
    hh = w(root, 6)
    ni = hh[4]
    p = root + 24
    need(
        hh[0] == 0 and hh[3] + 4 == hh[2] and hh[5] == 0 and 1 <= ni <= 4096,
        "root input table header",
    )
    record_size = 44 if family == 6 else 80

    def read_io(p, n):
        result = []
        for idx in range(n):
            e = stop(p, limit)
            v = w(p, record_size // 4)
            need(
                e - p == record_size and v[1:5] == (1, 0, record_size - 16, 8),
                "root I/O record framing",
            )
            tid = v[5]
            g = v[-3]
            need(
                g < len(blocks) and tid in blocks[g]["views"],
                "root I/O tensor reference",
            )
            t = blocks[g]["views"][tid]
            result.append(
                {
                    "index": idx,
                    "block_index": g,
                    "view_id": tid,
                    "buffer_id": t["buffer_id"],
                    "declared_bytes": t["declared_bytes"],
                    "shape_vector_a": t["shape_vector_a"],
                    "shape_vector_b": t["shape_vector_b"],
                    "record_offset": p,
                }
            )
            p = e
        return result, p

    ins, p = read_io(p, ni)
    need(p == root + 12 + hh[2], "input list relative links")
    oh = w(p, 4)
    no = oh[2]
    need(1 <= no <= 4096 and oh[1] == oh[0] - 4 and oh[3] == 0, "output list header")
    outs, end = read_io(p + 16, no)
    need(end == p + 4 + oh[0] and end == root + 4 + hh[1] + 4, "output list links")
    # Observed trailing root section: 8B empty or 84B with additional metadata.
    tail = b[end:limit]
    if len(tail) == 8:
        need(tail == struct.pack("<2I", 8, 0), "empty root tail")
    elif len(tail) == 84:
        need(w(end, 7) == (84, 1, 0, 72, 8, 0x15EC, 0), "unknown root auxiliary record")
    else:
        raise ValueError("unknown root auxiliary layout")
    return {
        "sha256": env["sha256"],
        "bytes": len(b),
        "family": family,
        "footer_offset": limit,
        "metadata": env["records"],
        "subgraph_count": n,
        "blocks": blocks,
        "inputs": ins,
        "outputs": outs,
        "root_aux_bytes": len(tail),
        "status": "STRUCTURAL_OBSERVATION_ONLY",
    }


def cache_payload(b):
    """Find unique length-consistent legacy suffix, read-only; not a cache serializer."""
    need(len(b) <= MAX, "cache exceeds bounded decoder")
    magic = bytes.fromhex("1afd5238")
    hits = []
    start = 0
    while (p := b.find(magic, start)) != -1:
        start = p + 4
        if p < 12:
            continue
        o = p - 12
        v = words(b, o, 4)
        if v[1:3] == (12, 8) and v[0] + 4 == len(b) - o:
            hits.append(o)
    need(len(hits) == 1, "ambiguous or missing length-consistent cache suffix")
    return hits[0], b[hits[0] :]
