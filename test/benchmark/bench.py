"""
Speed of undo264 on the benchmark streams, in user cycles and instructions (perf), against FFmpeg on one thread.

  python3 bench.py                  all the streams, lowest of 3 runs
  bench.py -s slow -s bunny -n 1    only the streams whose name contains one of these
  bench.py --save NAME              keeps the results in performance/bench/NAME.json
  bench.py --against NAME           shows the difference with saved results
  bench.py --ref                    also measures FFmpeg (build/ffmpeg-ref, see CLAUDE_PERF.md)
  bench.py -j 4                     instructions only, 4 streams at once: they hardly depend on what else is running,
                                    cycles do. Enough to know if a small change goes the right way

Everything runs on one CPU (--cpu). Cycles are only worth something on a quiet machine.
"""
import argparse, json, os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SAVED = os.path.join(ROOT, 'performance', 'bench')
FH5 = 'horizon5-trailer/'
STREAMS = {
    'main-slow':      FH5 + 'main/x264/slow.264',
    'high-slow':      FH5 + 'high/x264/slow.264',
    'high-veryslow':  FH5 + 'high/x264/veryslow.264',
    'original':       FH5 + 'original.264',
    'no-deblock':     FH5 + 'high/x264/no-deblock.264',
    'nvenc-medium':   FH5 + 'main/nvenc/nvenc-medium.264',
    'baseline-intra': FH5 + 'baseline-intra.264',
    'bunny':          'bigbuckbunny.264',
}


def measure(cmd, runs, cpu):
    """lowest number of cycles and instructions of the runs, in billions"""
    best = {}
    for _ in range(runs):
        prefix = ['taskset', '-c', str(cpu)] if cpu is not None else []
        p = subprocess.run(prefix + ['perf', 'stat', '-x', ';', '-e', 'cycles:u,instructions:u', '--'] + cmd,
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        if p.returncode:
            sys.exit(f'{" ".join(cmd)} failed ({p.returncode}):\n{p.stderr}')
        for line in p.stderr.splitlines():
            f = line.split(';')
            if len(f) > 2 and f[2].split(':')[0] in ('cycles', 'instructions'):
                name = f[2].split(':')[0]
                best[name] = min(best.get(name, 1e9), int(f[0]) / 1e9)
    return best


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('-s', '--stream', action='append', help='part of the name of a stream')
    ap.add_argument('-n', '--runs', type=int, default=3)
    ap.add_argument('-j', '--jobs', type=int, default=1)
    ap.add_argument('--cpu', type=int, default=2)
    ap.add_argument('--bin', default=os.path.join(ROOT, 'build/release/undo264'))
    ap.add_argument('--args', default='', help='more arguments for undo264, --no-simd for example')
    ap.add_argument('--ffmpeg', default=os.path.join(ROOT, 'build/ffmpeg-ref/ffmpeg'))
    ap.add_argument('--ref', action='store_true')
    ap.add_argument('--save')
    ap.add_argument('--against')
    a = ap.parse_args()

    names = [n for n in STREAMS if not a.stream or any(s in n for s in a.stream)]
    old = json.load(open(os.path.join(SAVED, a.against + '.json'))) if a.against else {}
    alone = a.jobs == 1
    cpu, runs = (a.cpu, a.runs) if alone else (None, 1)

    def run(name):
        path = os.path.join(ROOT, 'videos/h264', STREAMS[name])
        r = {'undo264': measure([a.bin, '-i', path, '--no-output'] + a.args.split(), runs, cpu)}
        if a.ref:
            r['ffmpeg'] = measure([a.ffmpeg, '-v', 'error', '-threads', '1', '-i', path, '-f', 'null', '-'], runs, cpu)
        return r

    keys = ['cycles', 'instructions'] if alone else ['instructions']
    print(f'{"":15}' + ''.join(f'{"G " + k:>16}' + (f'{"change":>9}' if old else '') for k in keys)
          + (''.join(f'{"FFmpeg":>9}{"ratio":>7}' for _ in keys) if a.ref else ''))
    results = {}
    with ThreadPoolExecutor(a.jobs) as pool:
        for name, r in zip(names, pool.map(run, names)):
            results[name] = r
            line = f'{name:15}'
            for k in keys:
                line += f'{r["undo264"][k]:16.2f}'
                if old:
                    before = old.get(name, {}).get('undo264', {}).get(k)
                    line += f'{100 * (r["undo264"][k] / before - 1):+8.1f}%' if before else f'{"":9}'
            if a.ref:
                for k in keys:
                    line += f'{r["ffmpeg"][k]:9.2f}{r["undo264"][k] / r["ffmpeg"][k]:7.2f}'
            print(line, flush=True)

    if a.save:
        os.makedirs(SAVED, exist_ok=True)
        if not alone:
            for r in results.values():
                for v in r.values():
                    v.pop('cycles', None)
        with open(os.path.join(SAVED, a.save + '.json'), 'w') as f:
            json.dump(results, f, indent=1)


if __name__ == '__main__':
    main()
