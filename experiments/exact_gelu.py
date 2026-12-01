"""Generate an exact finite-binary16 GELU oracle and the three quantized pointwise layers."""
import argparse
from collections import Counter
import math
import hashlib
from pathlib import Path
import struct

HERE = Path(__file__).resolve().parent


def spline(values, byte):
    deltas = [b-a for a, b in zip(values, values[1:])]
    jumps = [(d >= 128) - (d <= -128) for d in deltas]
    slopes = [d-255*j for d, j in zip(deltas, jumps)]
    coeff = Counter({(byte, 'ramp', 0): slopes[0]})
    for k, (a, b) in enumerate(zip(slopes, slopes[1:]), 1):
        if b != a:
            coeff[byte, 'ramp', k] += b-a
    for k, step in enumerate(jumps, 1):
        if step:
            coeff[byte, 'step', k] += step
    return coeff, values[0]


def channels(table, plane):
    source = [[(w >> (8*plane)) & 255 for w in row] for row in table]
    base = [min(row) if plane else 0 for row in source]
    patterns = [tuple(y-b for y in row) for row, b in zip(source, base)]
    yield plane, *spline(base, 1)
    for row in sorted(set(patterns)):
        if not any(row):
            continue
        mask = [int(x == row) for x in patterns]
        coeff, bias = spline(row, 0)
        for i, (left, right) in enumerate(zip(mask, mask[1:]), 1):
            if left != right:
                coeff[1, 'step', i] += right-left
        yield plane, coeff, bias+255*(mask[0]-1)


def encode(weights, biases, zero_point):
    result = bytearray(struct.pack('<3I', len(weights[0]), len(weights), zero_point))
    for row in weights:
        result.extend(v + zero_point for v in row)
    return result + struct.pack('<'+'i'*len(biases), *biases)


def make(table_bytes):
    words = struct.unpack('<65536H', table_bytes)
    table = [words[start:start+256] for start in range(0,65536,256)]
    middle = [*channels(table, 0), *channels(table, 1)]
    keys = sorted({k for _, coeff, _ in middle for k, value in coeff.items() if value})
    index = {key: i for i, key in enumerate(keys)}
    first, biases = [], []
    for side, kind, k in keys:
        weight = 1 if kind == 'ramp' else 255
        pair = [0, 0]
        pair[side] = weight
        first.append(pair)
        biases.append((-k+int(kind=='step'))*weight)
    hidden = []
    for _, coeff, _ in middle:
        row = [0]*len(keys)
        for key, value in coeff.items():
            if value:
                row[index[key]] = value
        hidden.append(row)
    final = [[int(plane==side) for plane, _, _ in middle] for side in (0, 1)]
    return bytes(b'QCV1' + encode(first, biases, 0) + encode(hidden, [b for _, _, b in middle], 128)
                 + encode(final, [0,0], 0))


TABLE_SHA = '9d8be1fb077de11451c4b37f90bf4ae3e8fa69e69c33da8d5cb67099311fc85e'
LAYERS_SHA = '2db22b5281fdb2c3c8a63acf02d5956af5f1fa24e5ace01c74d7823b483bcbec'


def make_table():
    """Round the reference GELU to binary16 once. Keep nonfinite words as padding."""
    result = bytearray()
    for word in range(65536):
        bits = struct.pack('<H', word)
        if word & 0x7c00 == 0x7c00:
            result.extend(bits)
        else:
            x, = struct.unpack('<e', bits)
            result.extend(struct.pack('<e', 0.5 * x * math.erfc(-x / math.sqrt(2))))
    return bytes(result)


def read_layers(network):
    if network[:4] != b'QCV1':
        raise ValueError('invalid Q8 network')
    pos = 4
    layers = []
    for n, m in [(2, 520), (520, 183), (183, 2)]:
        inputs, outputs, zero = struct.unpack_from('<III', network, pos)
        if (inputs, outputs) != (n, m):
            raise ValueError('unexpected layer dimensions')
        pos += 12
        weights = [tuple((i, w - zero) for i, w in enumerate(network[p:p+n]) if w != zero)
                   for p in range(pos, pos+n*m, n)]
        pos += n*m
        biases = struct.unpack_from(f'<{m}i', network, pos)
        pos += 4*m
        layers.append(list(zip(weights, biases)))
    if pos != len(network):
        raise ValueError('extra bytes after network')
    return layers


def evaluate(network):
    """Execute the decoded integer layers over every input word using separable first-layer terms."""
    first, middle, final = read_layers(network)
    features = []
    for terms, bias in first:
        ((side, weight),) = terms
        features.append((side, [min(255, max(0, weight*v + bias)) for v in range(256)]))
    hidden = []
    for terms, bias in middle:
        low, high = [bias]*256, [0]*256
        for feature, coeff in terms:
            side, values = features[feature]
            sums = (low, high)[side]
            for v, value in enumerate(values):
                sums[v] += coeff*value
        hidden.append((low, high))

    result = bytearray(2*65536)
    for plane, (terms, bias) in enumerate(final):
        for hi in range(256):
            sums = [bias]*256
            for feature, coeff in terms:
                low, high = hidden[feature]
                offset = high[hi]
                for lo, value in enumerate(low):
                    v = value + offset
                    if v > 0:
                        sums[lo] += coeff * min(255, v)
            start = hi*512 + plane
            result[start:start+512:2] = bytes(min(255, max(0, x)) for x in sums)
    return bytes(result)


def verified():
    table = make_table()
    network = make(table)
    for name, data, expected in [('table', table, TABLE_SHA), ('network', network, LAYERS_SHA)]:
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError(f'{name} differs from the device experiment')
    if evaluate(network) != table:
        raise ValueError('decoded network differs from the oracle')
    return table, network


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True, help='create a fresh directory for Android inputs')
    args = parser.parse_args()
    table, network = verified()
    args.out.mkdir(parents=True, exist_ok=False)
    (args.out / 'table.bin').write_bytes(table)
    (args.out / 'gelu.qlayers').write_bytes(network)
    print(f'Verified and wrote {len(table)} oracle bytes and {len(network)} Q8 network bytes.')
