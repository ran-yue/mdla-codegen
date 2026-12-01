"""Build the Android shell binaries using the Android NDK host clang."""
import argparse
import hashlib
import os
from pathlib import Path
import platform
import struct
import subprocess


HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ndk', type=Path, default=os.environ.get('ANDROID_NDK_HOME'),
                        help='NDK installation directory (default: ANDROID_NDK_HOME)')
    parser.add_argument('--out', type=Path, required=True, help='new output directory')
    args = parser.parse_args()
    if args.ndk is None:
        parser.error('pass --ndk or set ANDROID_NDK_HOME')
    host = {'Windows': 'windows-x86_64', 'Darwin': 'darwin-x86_64',
            'Linux': 'linux-x86_64'}.get(platform.system())
    if host is None:
        parser.error('unsupported NDK host')
    compiler = args.ndk.expanduser().resolve() / 'toolchains/llvm/prebuilt' / host / 'bin'
    compiler /= 'clang.exe' if platform.system() == 'Windows' else 'clang'
    if not compiler.is_file():
        parser.error(f'clang missing at {compiler}')
    out = args.out.expanduser().resolve()
    out.mkdir(parents=True, exist_ok=False)
    options = ['--target=aarch64-linux-android31', '-march=armv8.2-a+fp16', '-std=c11',
               '-O2', '-fPIE', '-pie', '-Wall', '-Wextra', '-Werror']
    for name in ('pipeline', 'tiled_probe', 'paired_tail', 'compile_tail', 'pair_codegen'):
        binary = out / name
        subprocess.run([str(compiler), *options, str(HERE / f'{name}.c'),
                        '-o', str(binary), '-ldl', '-llog', '-lm'], check=True)
        data = binary.read_bytes()
        if data[:6] != b'\x7fELF\x02\x01' or struct.unpack_from('<HH', data, 16) != (3, 183):
            raise ValueError(f'{name} is not an AArch64 ELF64 PIE')
        print(name, len(data), hashlib.sha256(data).hexdigest(), flush=True)


if __name__ == '__main__':
    main()
