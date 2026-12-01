"""Verify the hardware GELU returns, recorded GEGLU runs and P3 weight placement."""
import argparse
from collections import Counter
import gzip
import hashlib
import json
from pathlib import Path
import statistics

from exact_gelu import verified

EVIDENCE = Path(__file__).resolve().parent / 'evidence'
SAMPLE_BYTES = 4096 * 640 * 2
DOMAIN_ELEMENTS = 2621440


def require(ok, message):
    if not ok:
        raise ValueError(message)


def load(path):
    return json.loads(path.read_bytes())


def records(path, tag):
    lines = path.read_text(encoding='utf8').splitlines()
    require(lines[-1] == 'EXIT 0' and 'SELECT mtk-mdla' in lines, f'{path}: device or exit')
    return [dict(token.split('=', 1) for token in line.split()[1:]) for line in lines
            if line.startswith(tag + ' ')]


def domain_output(table, order):
    pieces = bytearray()
    for sequence in range(63488):
        index = (sequence * 193 + 71) % 63488 if order else sequence
        word = index + (1024 if index >= 31744 else 0)
        pieces.extend(table[2*word:2*word+2])
    repeats, rest = divmod(DOMAIN_ELEMENTS, 63488)
    return pieces * repeats + pieces[:2*rest]


def check_domain(directory, table, captured):
    log = directory / ('domain.txt' if captured else 'pure.log')
    rows = records(log, 'DOMAIN')
    require([(r['order'], r['elements'], r['mismatches']) for r in rows] ==
            [('0', '63488', '0'), ('1', '63488', '0')], 'domain or device result')
    for order in range(2):
        if captured:
            with gzip.open(directory / f'domain-{order}.u16le.gz', 'rb') as stream:
                observed = stream.read()
        else:
            observed = (directory / f'sample{order}.bin').read_bytes()
        require(observed == domain_output(table, order), f'entire device tile {order} vs formula')
    print(f'{directory.name}: both captured output tiles match ({DOMAIN_ELEMENTS:,} binary16 words each)')


def check_gh(path, profile=False):
    rows = records(path, 'GH')
    for row in rows:
        require((row['elements'], row['mismatches'], row['chunks']) == ('2621440', '0', '4'),
                f'{path}: four gates and whole output')
    samples = [row['sample'] for row in rows if row['kind'] == ('profile' if profile else 'verify')]
    require(samples == (['0'] if profile else ['0', '1']), f'{path}: reference samples')
    return rows


def paired(path):
    rows = records(path, 'PAIRED')
    require(len(rows) == 28, f'{path}: round count')
    times = [[], []]
    wins = 0
    for index, round_id in enumerate(range(-2, 12)):
        pair = rows[2*index:2*index+2]
        order = index%2
        arms = {}
        for slot, row in enumerate(pair):
            arm = int(row['arm'])
            require(int(row['round']) == round_id and int(row['sample']) == (index//2)%2 and
                    arm == (order ^ slot) and row['different'] == '0', f'{path}: paired protocol')
            arms[arm] = int(row['tail'])
            if round_id >= 0:
                times[arm].append([int(row[field])/1e6 for field in ('tail', 'wall')])
        if round_id >= 0 and arms[1] < arms[0]:
            wins += 1
    medians = [[statistics.median(col) for col in zip(*arm)] for arm in times]
    print(f'{path.stem}: tail {medians[0][0]:.3f} / {medians[1][0]:.3f} ms, '
          f'wall {medians[0][1]:.3f} / {medians[1][1]:.3f} ms; arm 1 tail wins {wins}/12')


def slot(tensor):
    return (tensor['memory type'], tensor['buffer id'],
            int(tensor['offset in buffer'], 16), tensor['size'])


def placement(name, parts):
    area = EVIDENCE / name
    memory = load(area/'mdla_memory_info.json')
    plan = load(area/'dla_info.json')['graphs'][0]['subgraphs'][0]['codes']
    actual = load(area/'execution_result.json')['inferences'][0]['codes']
    require(len(memory) == len(plan) == len(actual) == 4, 'four core profiles')
    block_size = 3276800 // parts
    copies, weights = [], []
    windows = {}
    for core, (mem, command, trace) in enumerate(zip(memory, plan, actual)):
        require(core == mem['core'], 'core ordering')
        maps = {f['id']:f['opIndices'] for f in command['flows']}
        pmus = {f['id']:f['pmu'] for f in trace['flows']}
        last_end = last_event = 0
        for f in mem['flows']:
            flow = f['flow']
            ops = f['ops']
            if flow not in pmus:
                require(not ops, 'nonempty memory flow missing from P3')
                continue
            pmu = pmus[flow]
            end = pmu['endCycle']
            event = next(x['value'] for x in pmu['events'] if x['event'] == 0x1802)
            windows[core,flow] = (end-last_end, event-last_event)
            last_end, last_event = end, event
            for op in ops:
                if op['size'] != block_size or op['compute kind'] != 'BATCH_MATMUL':
                    continue
                if op['tensor type'] == 'input1' and op['buffer type'] == 'Static':
                    dst, = [slot(t) for t in ops if t['tensor type'] == 'output']
                    require(op['memory type'] == 'DRAM' and core == 0 and dst[3] == block_size, 'source transfer')
                    copies.append((core, flow, dst))
                elif op['tensor type'] == 'input weight':
                    weights.append((core, flow, slot(op)))
                require(op['tflite id'] in maps[flow], 'memory/P3 flow mapping')
    space = 'DRAM' if parts == 4 else 'L1'
    require(len(copies) == parts and len(weights) == parts*4, 'copy/consumer count')
    copied = {region for _,_,region in copies}
    require(len(copied) == parts and all(x[0] == space for x in copied), 'distinct placements')
    for core in range(4):
        require(Counter(value for c,_,value in weights if c == core) == Counter(copied), 'consumer slots')
    require(all(windows[c,f][0] > 0 and windows[c,f][1] > 0 for c,f,_ in weights),
            'active consumer windows')
    require(max(f for _,f,_ in copies) < min(f for c,f,_ in weights if c == 0),
            'copy flows precede consumers on core 0')
    if parts > 1:
        relocs = {(r['core'],r['flow'],r['selector'],r['relative']): r
                  for r in load(area/'weight-relocations.json')}
        views = {}
        for c, f, region in copies:
            src, dst = relocs[c,f,1,24], relocs[c,f,4,20]
            require((src['view'] == dst['view']) == (parts == 4), 'copy views')
            views[region] = dst['view']
        for c, f, region in weights:
            require(relocs[c,f,1,64]['view'] == views[region], 'consumer binding')
    else:
        single = load(area/'weight-views.json')
        view = single['l1_view']['id']
        require(single['l1_view']['declared_bytes'] == block_size and
                [r['consumer_weight_views'] for r in single['relocation_check']] == [[view]]*4 and
                single['relocation_check'][0]['copy_destination_views'] == [view], 'whole-weight view')
    copy_detail = ', '.join(f'0x{region[2]:x} (P3 cycles {windows[c,f][0]}, '
                            f'event 0x1802 delta {windows[c,f][1]})' for c,f,region in copies)
    print(f'{name}: {parts} x {block_size:,} B in {space}; {len(weights)} consumer bindings; {copy_detail}')
    check_gh(area/'profile.txt', profile=True)
    return check_gh(area/'pipeline.txt')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device-output', type=Path, help='also check fresh gh4/4 pure.log and sample0/1.bin')
    parser.add_argument('--gh-output', type=Path, help='also compare fresh GH-output-0/1.bin to recorded digests')
    args = parser.parse_args()
    table, network = verified()
    print(f'GELU: {len(network):,} network bytes, 63,488 finite encodings checked against the formula')
    compile_log = EVIDENCE/'gelu/compile.txt'
    lines = compile_log.read_text(encoding='utf8').splitlines()
    require([line for line in lines if line.startswith('SUPPORT ')] ==
            [f'SUPPORT {i} 1' for i in range(25)] and lines[-1] == 'EXIT 0', 'GELU compilation')
    check_domain(EVIDENCE/'gelu', table, True)
    check_gh(EVIDENCE/'gelu/pipeline.txt')
    replay = EVIDENCE.parents[1] / 'evidence/release-replay'
    new_compile = (replay/'gelu-compile.log').read_text(encoding='utf8').splitlines()
    require([line for line in new_compile if line.startswith('SUPPORT ')] ==
            [f'SUPPORT {i} 1' for i in range(25)] and new_compile[-1] == 'EXIT 0', 'release gate build')
    domain = records(replay/'gelu-domain.log', 'DOMAIN')
    require([(r['order'], r['elements'], r['mismatches']) for r in domain] ==
            [('0', '63488', '0'), ('1', '63488', '0')], 'release gate run')
    whole = [r for r in check_gh(replay/'gh-l1.log') if r['kind'] == 'timed']
    require(len(whole) == 8, 'release GH timed rounds')
    print(f"Release replay: eight full-layer runs, median "
          f"{statistics.median(int(r['wall_ns']) for r in whole)/1e6:.3f} ms")
    if args.device_output:
        check_domain(args.device_output, table, False)
    if args.gh_output:
        hashes = load(EVIDENCE/'identities.json')['gh_sha256']
        for i, expected in enumerate(hashes):
            raw = (args.gh_output / f'GH-output-{i}.bin').read_bytes()
            require(len(raw) == SAMPLE_BYTES and hashlib.sha256(raw).hexdigest() == expected,
                    f'GH sample {i} differs')
    for name, parts in [('one-block', 1), ('two-blocks', 2), ('four-blocks', 4)]:
        rows = placement(name, parts)
        timed = [r for r in rows if r['kind'] == 'timed']
        if name == 'one-block':
            require(len(timed) == 8, 'eight timed whole-layer runs')
            print('one-block standalone: ' + ', '.join(
                f'{key} {statistics.median(int(r[key+"_ns"]) for r in timed)/1e6:.3f} ms'
                for key in ('gate', 'tail', 'wall')))
    for path in sorted((EVIDENCE/'paired').glob('*.txt')):
        paired(path)
    print('PASS')


if __name__ == '__main__':
    main()
