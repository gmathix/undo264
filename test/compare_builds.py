"""
Checks that two builds of undo264 do the same thing on every stream of the conformance suites, or on the ones given: same
pictures in all the views, same --dump-info, same exit code. Much faster than the conformance suites, and it also covers the
picture info, the other views and the streams that stop with an error. It does not replace them: it only finds what changed.

  python3 compare_builds.py <reference undo264> <new undo264> [--args='--no-simd'] [-j 8] [stream or directory ...]
"""
import argparse, hashlib, os, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXTENSIONS = ('264', '.jsv', '.jvt', '.26l', '.avc')


def streams(paths):
    for path in paths:
        if os.path.isfile(path):
            yield path
        for d, _, files in os.walk(path):
            yield from (os.path.join(d, f) for f in sorted(files) if f.lower().endswith(EXTENSIONS))


def digest(path):
    h = hashlib.md5()
    with open(path, 'rb') as f:
        while block := f.read(1 << 20):
            h.update(block)
    return h.hexdigest()


def decode(binary, stream, args):
    """digest of every output, and the exit code"""
    with tempfile.TemporaryDirectory(prefix='undo264-') as tmp:
        cmd = [binary, '-i', stream, '-o', os.path.join(tmp, 'o.yuv'), '--all-views', '--dump-info', os.path.join(tmp, 'info')]
        p = subprocess.run(cmd + args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return {'exit code': p.returncode} | {f: digest(os.path.join(tmp, f)) for f in sorted(os.listdir(tmp))}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('reference')
    ap.add_argument('new')
    ap.add_argument('paths', nargs='*', default=[os.path.join(ROOT, 'test/conformance', d) for d in ('AVCv1', 'FRExt', 'MVC')])
    ap.add_argument('--args', default='', help='more arguments for both builds')
    ap.add_argument('-j', '--jobs', type=int, default=os.cpu_count())
    a = ap.parse_args()

    def compare(stream):
        old, new = (decode(b, stream, a.args.split()) for b in (a.reference, a.new))
        return stream, old['exit code'], [k for k in sorted(old.keys() | new.keys()) if old.get(k) != new.get(k)]

    todo, different, decoded = sorted(set(streams(a.paths))), 0, 0
    with ThreadPoolExecutor(a.jobs) as pool:
        for stream, code, diff in pool.map(compare, todo):
            decoded += code == 0
            if diff:
                different += 1
                if different <= 20: print(f'DIFFERENT {stream}: {", ".join(diff)}')
    print(f'{len(todo)} streams ({decoded} decoded without an error by the reference), {different} different')
    sys.exit(1 if different or not todo else 0)


if __name__ == '__main__':
    main()
