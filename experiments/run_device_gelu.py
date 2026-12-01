"""Run the finite-domain GELU probe on an authorized Android device with its installed Adapter."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

from exact_gelu import verified
from verify import check_domain


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--adb', default='adb', help='path to Android platform-tools adb')
    p.add_argument('--serial', help='select one device if more than one is attached')
    p.add_argument('--bin-dir', required=True, type=Path, help='output of native/build.py')
    p.add_argument('--out', required=True, type=Path, help='new host directory for returned logs and binary tiles')
    args = p.parse_args()
    binary = args.bin_dir/'tiled_probe'
    if not binary.is_file():
        p.error(f'missing {binary}')
    prefix = [args.adb] + (['-s', args.serial] if args.serial else [])

    def adb(*argv, check=True, **kw):
        return subprocess.run([*prefix, *map(str, argv)], check=check, **kw)

    table, network = verified()
    args.out.mkdir(parents=True, exist_ok=False)
    remote = adb('shell', 'mktemp', '-d', '/data/local/tmp/mdla-gelu.XXXXXX',
                 stdout=subprocess.PIPE, text=True).stdout.strip()
    if not re.fullmatch(r'/data/local/tmp/mdla-gelu\.[a-zA-Z0-9]+', remote):
        raise RuntimeError(f'unexpected mktemp output: {remote!r}')
    print(f'Fresh Android work directory: {remote}', flush=True)
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp)
        (stage/'table.bin').write_bytes(table)
        (stage/'gelu.qlayers').write_bytes(network)
        for file in [binary, stage/'table.bin', stage/'gelu.qlayers']:
            adb('push', file, f'{remote}/{file.name}')
    adb('shell', 'chmod', '700', remote+'/tiled_probe')
    for mode, log in [('compile', 'compile.log'), ('execute', 'pure.log')]:
        result = adb('shell', remote+'/tiled_probe', remote, 'gh4', '4', mode, check=False,
                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (args.out/f'{mode}.console.txt').write_bytes(result.stdout)
        pulled = adb('pull', remote+'/pure.log', args.out/log, check=False)
        if result.returncode or pulled.returncode:
            raise SystemExit(f'{mode} failed: device exit {result.returncode}, log pull {pulled.returncode}. '
                             f'See {args.out} and {remote}.')
    for i in range(2):
        adb('pull', f'{remote}/sample{i}.bin', args.out/f'sample{i}.bin')
    check_domain(args.out, table, captured=False)


if __name__ == '__main__':
    main()
