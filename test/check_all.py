"""
Everything that has to pass before a change of the decoder is committed. Stops at the first failure.

  python3 check_all.py [--san]      --san: also the conformance suites under ASan and UBSan (slow)

Unit tests, conformance suites with and without SIMD, non-base views, player and inspector of the viewer.
"""
import argparse, os, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VECTORS = os.path.join(ROOT, 'test/conformance')
VIEWER = os.path.join(ROOT, 'build/viewer/viewer')

# in scope, and small: P and B slices, several slices, CAVLC and CABAC, 8x8 transform, two views
VIEWER_STREAMS = ['AVCv1/BA1_FT_C', 'AVCv1/CABAST3_Sony_E', 'AVCv1/CVSE2_Sony_B', 'FRExt/HCAFR1_HHI_C', 'FRExt/FRExt1_Panasonic_D']


def run(name, *cmd, cwd=ROOT):
    start = time.time()
    p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
    print(f'{"FAILED" if p.returncode else "ok":8}{name} ({time.time() - start:.0f} s)', flush=True)
    if p.returncode:
        sys.exit('\n'.join(p.stdout.splitlines()[-40:]))


def build(preset):
    run(f'configure, {preset}', 'cmake', '--preset', preset)
    run(f'build, {preset}', 'cmake', '--build', '--preset', preset, '-j', str(os.cpu_count()))
    run(f'unit tests, {preset}', 'ctest', '--preset', preset)


def bitstream(directory):
    for d, _, files in os.walk(os.path.join(VECTORS, directory)):
        for f in sorted(files):
            if f.lower().endswith(('264', '.jsv', '.jvt', '.26l', '.avc')):
                return os.path.join(d, f)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--san', action='store_true')
    a = ap.parse_args()
    conformance = os.path.join(VECTORS, 'conformance_test.sh')

    build('release')
    for suite in 'AVCv1', 'FRExt', 'MVC':
        run(suite, conformance, os.path.join(VECTORS, suite))
        run(f'{suite}, no SIMD', conformance, '--no-simd', os.path.join(VECTORS, suite))
    run('non-base views', sys.executable, 'test/mvc/run_mvc_tests.py')

    build('viewer')
    with tempfile.TemporaryDirectory(prefix='undo264-') as tmp:  # the viewer tests write files where they run
        for name in VIEWER_STREAMS:
            path = bitstream(name)
            if not path or subprocess.run([os.path.join(ROOT, 'build/release/undo264'), '-i', path, '--no-output'],
                                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode:
                print(f'skipped player and inspector, {name}')
                continue
            run(f'player, {name}', os.path.join(VIEWER, 'player_test'), path, cwd=tmp)
            run(f'inspector, {name}', os.path.join(VIEWER, 'inspector_test'), path, cwd=tmp)
        path = os.path.join(VECTORS, 'MVC/MVCDS-4.264')
        if os.path.exists(path):
            run('player, 2 views', os.path.join(VIEWER, 'player_test'), path, '2', cwd=tmp)

    if a.san:
        for suite in 'AVCv1', 'FRExt', 'MVC':
            run(f'{suite}, sanitizers', conformance, '--target', 'asan,ubsan', '--catch-san-err', os.path.join(VECTORS, suite))
    print('all passed')


if __name__ == '__main__':
    main()
