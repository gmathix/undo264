#!/usr/bin/env python3
"""
End-to-end tests of MVC decoding on synthetic streams (see mvc_streams.py).

  run_mvc_tests.py [--undo264 PATH] [--altc264 PATH] [--keep DIR] [scenario ...]

Needs ffmpeg with libx264. For each scenario the expected output of every view is computed, undo264 is run with
--all-views, and its per-view output is compared to it. With --altc264 (https://github.com/ALT-C-TECHNOLOGY/altc264,
bit-exact on the MVC conformance streams) the same streams are also decoded by it as an independent check of the
streams and of the expectations, and its output is compared to undo264's.
"""
import argparse, os, subprocess, sys, tempfile, shutil
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mvc_streams as M

W, H, FRAMES = 96, 80, 12
FRAME_BYTES = W * H * 3 // 2
IDS = [10, 3, 7]          # view_id of the views, by view order index: ids and indices must not be mixed up

X264 = 'threads=1:keyint=250:bframes=2:cabac=1'

def encode(path, vf):
    cmd = ['ffmpeg', '-loglevel', 'error', '-y', '-f', 'lavfi', '-i', f'testsrc2=size={W}x{H}:rate=25',
           '-frames:v', str(FRAMES), '-vf', vf, '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-profile:v', 'high',
           '-x264-params', X264, '-f', 'h264', path]
    subprocess.run(cmd, check=True)

def decode_reference(path):
    raw = subprocess.run(['ffmpeg', '-loglevel', 'error', '-i', path, '-f', 'rawvideo', '-pix_fmt', 'yuv420p', '-'],
                         check=True, capture_output=True).stdout
    return [raw[i:i + FRAME_BYTES] for i in range(0, len(raw), FRAME_BYTES)]

# --------------------------------------------------------------------------- scenarios

def copy_p(plan):  return ('copy', {'kind': 'P', 'plan': plan})
def copy_b(plan):  return ('copy', {'kind': 'B', 'plan': plan})
NOMODS = [None, None]

SCENARIOS = {}

# two views, the second one is another stream: no inter-view prediction in use
SCENARIOS['twin2'] = dict(
    view_ids=IDS[:2], views=['base', ('twin', 0)],
    anchor_refs={1: ([IDS[0]], [IDS[0]])}, non_anchor_refs={1: ([IDS[0]], [IDS[0]])})

# three views, all streams, with an inter-view reference list that is never reached
SCENARIOS['twin3'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), ('twin', 1)],
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0], IDS[1]], [])}, non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[1]], [])})

# no prefix NAL units: inter_view_flag of the base view is inferred to be 1. The view_id of the base view is
# 0 here: what its view_id is without a prefix NAL unit (0, or view_id[0] of the subset SPS) is not something
# to depend on, decoders differ and a stream with a prefix NAL unit does not have the question
SCENARIOS['copy_p_noprefix'] = dict(
    view_ids=[0, IDS[1]], prefix=False, views=['base', copy_p(lambda au: {'mods': [[(5, 0)], None]} if au else {})],
    anchor_refs={1: ([0], [])}, non_anchor_refs={1: ([0], [])})

# P slices, inter-view reference put in front of the temporal ones with idc 5 (-1 + 1 = 0) / idc 4 (-1 - 1 = -2,
# which wraps around to 0 with 2 inter-view references: it takes at least 2 for idc 4 to be usable from the start)
SCENARIOS['copy_p_idc5'] = dict(
    view_ids=IDS[:2], views=['base', copy_p(lambda au: {'mods': [[(5, 0)], None]} if au else {})],
    anchor_refs={1: ([IDS[0]], [])}, non_anchor_refs={1: ([IDS[0]], [])})

SCENARIOS['copy_p_idc4'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_p(lambda au: {'mods': [[(4, 0)], None]} if au else {})],
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0], IDS[1]], [])}, non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0], IDS[1]], [])})

# no modification, 2 active references: [temporal, inter-view]; ref_idx 1 is the inter-view one. This is only
# true while the view has a single picture of its own (access unit 1): later on the list holds more temporal ones
def plan_append(au):
    if au == 0: return {}
    if au == 1: return {'num_active': (2, 1), 'ref_idx': 1}
    return {'mods': [[(5, 0)], None]}
SCENARIOS['copy_p_append'] = dict(
    view_ids=IDS[:2], views=['base', copy_p(plan_append)],
    anchor_refs={1: ([IDS[0]], [])}, non_anchor_refs={1: ([IDS[0]], [])})

def plan_order(au):
    # au 0: IDR, list = anchor refs in the order of the SPS. Others: modifications that walk the 2 inter-view refs
    # of non_anchor_ref_l0 = [3, 10] (view order indices 1, 0)
    table = [None, [(5, 0)], [(5, 1)], [(5, 0), (5, 0)], [(5, 0), (5, 1)], [(4, 0)], [(4, 0), (4, 0)], [(5, 1), (4, 0)]]
    if au == 0: return {}
    return {'mods': [table[1 + (au - 1) % (len(table) - 1)], None]}

# three views, the last one copies one of the two others depending on the list and its modifications
SCENARIOS['copy_p_order'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_p(plan_order)],
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0], IDS[1]], [])},          # IDR AU: [10, 3] -> base
    non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[1], IDS[0]], [])})      # others: [3, 10]

# the same, but anchor_pic_flag set on every 3rd access unit (not only the IDR): those use the anchor references,
# which are the other way round. The first entry after modifications must come from the right array.
def anchor_every_third(au, v): return au % 3 == 0
SCENARIOS['copy_p_anchor'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_p(plan_order)], anchor=anchor_every_third,
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0], IDS[1]], [])},
    non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[1], IDS[0]], [])})

# a view that is not an inter-view reference (inter_view_flag = 0) is skipped when the lists are built
SCENARIOS['copy_p_noref'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_p(lambda au: {'mods': [[(5, 0)], None]} if au else {})],
    inter_view_flag={IDS[1]: 0},
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[1], IDS[0]], [])}, non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[1], IDS[0]], [])})

# B slices predicted from list 1: [3] while list 0 has [10]. Modifications on both lists
def plan_b(au):
    if au == 0: return {}
    return {'mods': [[(5, 0)], [(5, 0)]]}
SCENARIOS['copy_b_l1'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_b(plan_b)],
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0]], [IDS[1]])}, non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0]], [IDS[1]])})

# B slices, list 1 with 2 inter-view refs [10, 3] and ref_idx 1 (3) with no modification at the IDR access unit
def plan_b2(au):
    if au == 0: return {'num_active': (1, 2), 'ref_idx': 1}
    return {'mods': [[(5, 0)], [(5, 0), (5, 1)]], 'num_active': (1, 2), 'ref_idx': 1}
SCENARIOS['copy_b_two'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_b(plan_b2)],
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0]], [IDS[0], IDS[1]])}, non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0]], [IDS[0], IDS[1]])})

# --------------------------------------------------------------------------- expectations

def expected_views(sc, info, streams):
    """frames[v] = list of expected output frames (output order) of each view"""
    n = info['num_pictures']
    order = sorted(range(n), key=lambda a: info['pocs'][a])
    rank = {a: i for i, a in enumerate(order)}
    log = {(e['view'], e['au']): e for e in info['copy_log']}
    vid_to_idx = {v: i for i, v in enumerate(sc['view_ids'])}

    def content(v, au):
        kind = sc['views'][v]
        if kind == 'base': return ('s', 0, au)
        if kind[0] == 'twin': return ('s', kind[1] + 1, au)
        e = log[(v, au)]['entry']
        assert e is not None, f'view {v} au {au}: the model has no picture where the slice looks'
        typ, ref = e.split(':')
        return content(vid_to_idx[int(ref)], au) if typ == 'V' else content(v, int(ref))

    out = []
    for v in range(len(sc['views'])):
        frames = [None] * n
        for au in range(n):
            _, s, a = content(v, au)
            frames[rank[au]] = streams[s][rank[a]]
        out.append(frames)
    return out

# --------------------------------------------------------------------------- main

def split_frames(path):
    data = open(path, 'rb').read() if os.path.exists(path) else b''
    return [data[i:i + FRAME_BYTES] for i in range(0, len(data), FRAME_BYTES)]

def compare(name, got, want):
    if len(got) != len(want):
        return f'{len(got)} frames, expected {len(want)}'
    bad = [i for i in range(len(want)) if got[i] != want[i]]
    return f'frames {bad} differ' if bad else None

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--undo264', default=os.path.join(os.path.dirname(__file__), '../../build/release/undo264'))
    ap.add_argument('--altc264')
    ap.add_argument('--keep')
    ap.add_argument('scenarios', nargs='*')
    a = ap.parse_args()

    tmp = a.keep or tempfile.mkdtemp(prefix='mvc_tests_')
    os.makedirs(tmp, exist_ok=True)
    clips = [('base', 'null'), ('twin0', 'hue=h=100'), ('twin1', 'negate')]
    paths, streams = [], []
    for name, vf in clips:
        p = os.path.join(tmp, name + '.264'); encode(p, vf); paths.append(p); streams.append(decode_reference(p))
        assert len(streams[-1]) == FRAMES

    failed = 0
    for name in (a.scenarios or SCENARIOS):
        sc = SCENARIOS[name]
        nviews = len(sc['views'])
        twins = [paths[1 + k] for k in range(sum(1 for v in sc['views'] if v != 'base' and v[0] == 'twin'))]
        stream = os.path.join(tmp, name + '.264')
        info = M.build(sc, paths[0], twins, stream)
        want = expected_views(sc, info, streams)

        results = []
        out = os.path.join(tmp, name + '.yuv')
        for f in [out] + [os.path.join(tmp, f'{name}_view{k}.yuv') for k in range(1, nviews)]:
            if os.path.exists(f): os.remove(f)
        r = subprocess.run([a.undo264, '--all-views', '-i', stream, '-o', out], capture_output=True, text=True)
        got = [split_frames(out)] + [split_frames(os.path.join(tmp, f'{name}_view{k}.yuv')) for k in range(1, nviews)]
        problems = []
        if r.returncode != 0: problems.append(f'undo264 exit code {r.returncode}')
        for v in range(nviews):
            e = compare(name, got[v], want[v])
            if e: problems.append(f'view {v}: {e}')

        if a.altc264:
            outs = [os.path.join(tmp, f'{name}_altc{v}.yuv') for v in range(nviews)]
            r2 = subprocess.run([a.altc264, 'decode', stream] + outs, capture_output=True, text=True)
            for v in range(nviews):
                e = compare(name, split_frames(outs[v]), want[v])
                if e: problems.append(f'altc264 view {v}: {e}  (the stream or the expectation is wrong)')

        status = 'ok  ' if not problems else 'FAIL'
        failed += bool(problems)
        print(f'{status} {name}' + ('' if not problems else ': ' + '; '.join(problems)))
        if problems and r.stderr: print('      ' + r.stderr.strip().splitlines()[-1][:200])

    if not a.keep: shutil.rmtree(tmp)
    sys.exit(1 if failed else 0)

main()
