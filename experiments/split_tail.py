"""Partition the archived GH tail's down-projection output channels in its AG38 input graph."""
import argparse
import hashlib
import math
from pathlib import Path
import struct

ORIGINAL = '09d3aac4a70e114fdb62e7edcb124019ca5590a942a86ee7e913daa608e26769'
EXPECTED = {
    2:'42f9ea8129fddc6afd7b4c04481277f8044c3d78d9e55eaa5c291db10f20ee8c',
    4:'ebbf425b2c391d5b8cd7381c0bd8396466355f67b61edc2bf765cf8a28a9489b',
}
MAGIC = 0x38334741
ITEM_BYTES = {1:4, 3:4, 4:4, 6:1, 8:2, 9:1}


def split_graph(raw, parts):
    if parts not in EXPECTED or hashlib.sha256(raw).hexdigest() != ORIGINAL:
        raise ValueError('requires the original GH input graph and two or four output partitions')
    _, _, tensors, ops, _, output = struct.unpack_from('<6I', raw)
    old = []
    for i in range(tensors):
        typ, rank, a, b, c, role, size, pos = struct.unpack_from('<8I', raw, 24+32*i)
        payload = raw[pos:pos+size*(2 if role==2 else 1)] if role in (1,2) else b''
        old.append((typ, (a,b,c)[:rank], role, payload))
    new, operations = [], []

    def tensor(typ, shape, role=0, payload=b''):
        new.append((typ, shape, role, payload))
        return len(new)-1

    def emit(kind, ins, typ, shape):
        out = tensor(typ, shape)
        operations.append((kind, tuple(ins), out))
        return out

    width = 640//parts
    weights, biases = [], []
    for i in range(parts):
        low, high = i*width, (i+1)*width
        weights.append(tensor(8, (1,width,2560), 1, old[3][3][low*5120:high*5120]))
        biases.append(tensor(8, (width,), 1, old[5][3][low*2:high*2]))
    mapped = {i:tensor(*v) for i,v in enumerate(old) if v[2] in (1,2) and i not in (3,5)}
    partial = {}
    for op in range(ops):
        row = struct.unpack_from('<9I', raw, 24+32*tensors+36*op)
        kind, count, outputs = row[:3]
        if outputs != 1:
            raise ValueError('unexpected graph operation')
        ins, out = row[3:3+count], row[7]
        typ, shape = old[out][:2]
        if kind == 102 and ins[1] == 3:
            partial[out] = [emit(kind, [mapped[ins[0]], w, mapped[ins[2]], mapped[ins[3]]],
                                 typ, shape[:-1]+(width,)) for w in weights]
        elif kind == 0 and ins[1] == 5:
            results = [emit(kind, [v, b, mapped[ins[2]]], typ, shape[:-1]+(width,))
                       for v,b in zip(partial[ins[0]],biases)]
            axis = tensor(1, (), 1, struct.pack('<i', 2))
            span = width
            while len(results)>1:
                span *= 2
                results = [emit(2, [a,b,axis], typ, shape[:-1]+(span,))
                           for a,b in zip(results[::2],results[1::2])]
            mapped[out] = results[0]
        else:
            mapped[out] = emit(kind, [mapped[i] for i in ins], typ, shape)
    final = mapped[output]
    base = 24+32*len(new)+36*len(operations)
    header = bytearray(struct.pack('<6I', MAGIC,1,len(new),len(operations),2,final))
    payload = bytearray()
    for i,(typ,shape,role,data) in enumerate(new):
        pos = 0
        if role in (1,2):
            payload.extend(bytes((-(base+len(payload)))%4))
            pos = base+len(payload)
            payload.extend(data)
        header.extend(struct.pack('<8I', typ,len(shape),*(shape+(0,)*(3-len(shape))),
                                  3 if i==final else role, math.prod(shape)*ITEM_BYTES[typ],pos))
    for kind,ins,out in operations:
        header.extend(struct.pack('<9I', kind,len(ins),1,*(ins+(0,)*(4-len(ins))),out,0))
    result = header+payload
    if len(partial)!=4 or hashlib.sha256(result).hexdigest()!=EXPECTED[parts]:
        raise ValueError('re-encoded variant differs from the measured graph')
    return result


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--parts', type=int, choices=(2,4), required=True)
    args = p.parse_args()
    data = split_graph(args.source.read_bytes(), args.parts)
    with args.output.open('xb') as out:
        out.write(data)
    print(EXPECTED[args.parts], args.output)
