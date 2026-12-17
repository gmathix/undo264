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

def copy_p(plan, frame_num=None):  return ('copy', {'kind': 'P', 'plan': plan, 'frame_num': frame_num} if frame_num else {'kind': 'P', 'plan': plan})
def copy_b(plan):                  return ('copy', {'kind': 'B', 'plan': plan})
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
    view_ids=[0, IDS[1]], prefix=False, views=['base', copy_p(lambda au, dpb: {'mods': [[(5, 0)], None]} if au else {})],
    anchor_refs={1: ([0], [])}, non_anchor_refs={1: ([0], [])})

# P slices, inter-view reference put in front of the temporal ones with idc 5 (-1 + 1 = 0) / idc 4 (-1 - 1 = -2,
# which wraps around to 0 with 2 inter-view references: it takes at least 2 for idc 4 to be usable from the start)
SCENARIOS['copy_p_idc5'] = dict(
    view_ids=IDS[:2], views=['base', copy_p(lambda au, dpb: {'mods': [[(5, 0)], None]} if au else {})],
    anchor_refs={1: ([IDS[0]], [])}, non_anchor_refs={1: ([IDS[0]], [])})

SCENARIOS['copy_p_idc4'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_p(lambda au, dpb: {'mods': [[(4, 0)], None]} if au else {})],
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0], IDS[1]], [])}, non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0], IDS[1]], [])})

# no modification, 2 active references: [temporal, inter-view]; ref_idx 1 is the inter-view one. This is only
# true while the view has a single picture of its own (access unit 1): later on the list holds more temporal ones
def plan_append(au, dpb):
    if au == 0: return {}
    if au == 1: return {'num_active': (2, 1), 'ref_idx': 1}
    return {'mods': [[(5, 0)], None]}
SCENARIOS['copy_p_append'] = dict(
    view_ids=IDS[:2], views=['base', copy_p(plan_append)],
    anchor_refs={1: ([IDS[0]], [])}, non_anchor_refs={1: ([IDS[0]], [])})

def plan_order(au, dpb):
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

# a view that is not an inter-view reference (inter_view_flag = 0) is skipped when the lists are built, so the
# first entry of the two inter-view references of view 2 is not the first one of its list (G.8.2.1 NOTE 1).
# No modification here: idc 4/5 index the inter-view references of the subset SPS (G.8.2.2.3), where the skipped
# view keeps its position, and pointing at it is what the spec forbids rather than something to check
def plan_noref(au, dpb):
    if au == 0: return {}                                 # IDR: the list is the inter-view references alone
    return {'num_active': (2, 1), 'ref_idx': 1}           # [T:au-1, V:10]
SCENARIOS['copy_p_noref'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_p(plan_noref)],
    inter_view_flag={IDS[1]: 0},
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[1], IDS[0]], [])}, non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[1], IDS[0]], [])})

# B slices predicted from list 1: [3] while list 0 has [10]. Modifications on both lists
def plan_b(au, dpb):
    if au == 0: return {}
    return {'mods': [[(5, 0)], [(5, 0)]]}
SCENARIOS['copy_b_l1'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_b(plan_b)],
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0]], [IDS[1]])}, non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0]], [IDS[1]])})

# B slices, list 1 with 2 inter-view refs [10, 3] and ref_idx 1 (3) with no modification at the IDR access unit
def plan_b2(au, dpb):
    if au == 0: return {'num_active': (1, 2), 'ref_idx': 1}
    return {'mods': [[(5, 0)], [(5, 0), (5, 1)]], 'num_active': (1, 2), 'ref_idx': 1}
SCENARIOS['copy_b_two'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_b(plan_b2)],
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0]], [IDS[0], IDS[1]])}, non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0]], [IDS[0], IDS[1]])})

# ---- decoded reference picture marking inside a non-base view (G.8.3) ----------------------------------------
#
# The marking of a view only applies to that view, so every one of these scenarios also checks that the base
# view, which is decoded from the same stream, comes out untouched. Unless they say otherwise the slices read
# the inter-view reference, which is the one entry of the list whose content is different at every access unit:
# a picture of the view then holds the picture of the base view of its own access unit, and a slice that reads
# a temporal entry instead says which picture of the view that entry is.

def nref(dpb): return len(dpb.st) + len(dpb.lt)   # how many reference pictures the view has at this point

# Sliding window marking: the view keeps its max_num_ref_frames most recent pictures and drops the one with the
# smallest FrameNumWrap. Every access unit reads the entry right after the temporal ones, which says how many
# of them there are, and a few of them read a temporal entry instead, which says in which order they are
# (descending PicNum, 8.2.4.2.1). Both are wrong as soon as a picture is kept or dropped when it should not be.
WINDOW_READS = {3: 0, 7: 1, 11: 2}
def plan_window(au, dpb):
    n = nref(dpb)
    return {'num_active': (n + 1, 1), 'ref_idx': WINDOW_READS.get(au, n), 'mmcos': None}
SCENARIOS['copy_p_window'] = dict(
    view_ids=IDS[:2], views=['base', copy_p(plan_window)],
    anchor_refs={1: ([IDS[0]], [])}, non_anchor_refs={1: ([IDS[0]], [])})

# MMCOs: 1 (a short-term picture becomes unused), 3 (a short-term picture becomes long-term), 6 (the current
# picture becomes long-term), 2 (a long-term picture becomes unused) and 4 (MaxLongTermFrameIdx drops one).
# The long-term pictures are read through their LongTermPicNum (modification_of_pic_nums_idc 2) and through
# their position in the initial list, which has them after the short-term ones by ascending LongTermFrameIdx.
# An access unit with no entry below reads the inter-view reference, right after the temporal ones, which is
# where it is only if the ones that the marking made unused are really gone.
MMCO_PLAN = {
    #  au: (the mmcos of the slice,  what it reads instead of the inter-view reference)
    1:  ([(6, 0)],                   None),          # the picture of au 1 becomes long-term, LongTermFrameIdx 0
    2:  (None,                       ('lt', 0)),     # read it where the initial list puts it, after the others
    3:  ([(1, 2)],                   None),          # PicNum 3 - (2+1) = 0: the picture of au 0 becomes unused
    5:  ([(1, 2), (3, 1, 1)],        None),          # PicNum 2 unused, then PicNum 3 becomes long-term, idx 1
    6:  (None,                       ('ltnum', 1)),  # read the picture of au 3 through its LongTermPicNum
    7:  ([(2, 0)],                   None),          # the long-term picture with idx 0 (au 1) becomes unused
    8:  (None,                       ('ltnum', 1)),  # the one with idx 1 (au 3) is still there
    9:  ([(4, 1)],                   None),          # MaxLongTermFrameIdx = 0: au 3 (idx 1) becomes unused
}
def plan_mmco(au, dpb):
    mmcos, read = MMCO_PLAN.get(au, (None, None))
    n = nref(dpb)
    plan = {'num_active': (n + 1, 1), 'ref_idx': n, 'mmcos': mmcos}   # by default the inter-view reference
    if read is None: return plan
    kind, val = read
    if kind == 'lt':      plan['ref_idx'] = len(dpb.st) + val   # the long-term entries come after the others
    elif kind == 'ltnum': plan.update(mods=[[(2, val)], None], ref_idx=0, num_active=(2, 1))
    return plan
SCENARIOS['copy_p_mmco'] = dict(
    view_ids=IDS[:2], views=['base', copy_p(plan_mmco)],
    anchor_refs={1: ([IDS[0]], [])}, non_anchor_refs={1: ([IDS[0]], [])})

# a gap in the frame_num of a non-base view: the view fills it with "non-existing" pictures, which are
# short-term references of that view and take a position in its lists until the sliding window drops them
GAP_AU, GAP = 4, 3     # the frame_num of the view jumps by GAP at access unit GAP_AU
def gap_frame_num(au): return au + GAP - 1 if au >= GAP_AU else au
def plan_gap(au, dpb):
    n = nref(dpb)                                        # the pictures that fill the gap are among them
    return {'num_active': (n + 1, 1), 'ref_idx': n}      # the inter-view reference, after all of them
SCENARIOS['copy_p_gap'] = dict(
    view_ids=IDS[:2], views=['base', copy_p(plan_gap, gap_frame_num)], gaps_in_frame_num=True,
    anchor_refs={1: ([IDS[0]], [])}, non_anchor_refs={1: ([IDS[0]], [])})

# the same marking, with a view in between that is a stream of its own: the two non-base views keep their
# own DPB, their own frame_num and their own long-term indices
SCENARIOS['copy_p_mmco3'] = dict(
    view_ids=IDS, views=['base', ('twin', 0), copy_p(plan_mmco)],
    anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0]], [])}, non_anchor_refs={1: ([IDS[0]], []), 2: ([IDS[0]], [])})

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
        return entry_content(v, au, e)

    def entry_content(v, au, name):
        typ, ref = name.split(':')
        if typ == 'V': return content(vid_to_idx[int(ref)], au)
        # a picture that fills a gap in frame_num holds nothing: a slice must never read one
        if typ == 'X': return ('nonexisting', v, int(ref))
        return content(v, int(ref))

    # a scenario says something only if the entry that a slice reads holds a picture that no other entry of
    # the same list holds: otherwise reading the entry next to it would go unnoticed
    for e in info['copy_log']:
        read = e['entry']
        assert not read.startswith('X:'), \
            f"scenario error: view {e['view']} au {e['au']} reads {read}, a picture that fills a gap in frame_num"
        for other in e['entries']:
            if other is None or other == read: continue
            assert entry_content(e['view'], e['au'], other) != entry_content(e['view'], e['au'], read), \
                (f"scenario error: view {e['view']} au {e['au']} reads {read} of {e['entries']}, which holds the "
                 f"same picture as {other}: the test would not see the decoder read the wrong entry")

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

if __name__ == '__main__':
    main()
