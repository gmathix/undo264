#!/usr/bin/env python3
"""
Builds MVC (Multiview High) test streams out of ordinary x264 streams, without an MVC encoder.

Two kinds of non-base views:

  * "twin" views: the slices of another x264 stream, re-wrapped as coded slice extensions (NAL unit type 20).
    They do not use inter-view prediction (their slices only point at temporal references) but they exercise
    everything else: NAL header extension, subset SPS and PPS activation, per-view DPB, IDR handling, output order.
    Expected output of the view: the ffmpeg decoding of the stream it was taken from.

  * "copy" views: slices written by hand, every macroblock being a skip (P) or an explicit 16x16 prediction with
    zero motion (B) from one entry of a reference list, which the deblocking filter being off makes an exact copy
    of the picture that entry holds: the output of the view says which picture the entry was. The entry can be an
    inter-view reference (list initialization and ref_pic_list_mvc_modification, idc 4 and 5) or one of the
    pictures of the view itself, which says what its own DPB holds and in which order (idc 0, 1 and 2).
    Expected output of the view: the expected output of the picture that it copies, which ViewDpb (the reference
    picture marking of a view, G.8.3) and model_list() (G.8.2.1 and G.8.2.2) write down independently.

The base view and all the "twin" views have to be encoded with the same x264 settings (same SPS and PPS), only
the content may differ, as the views share parameter sets.

Run as a script to see a description of the scenarios, or through run_mvc_tests.py.
"""
import re, subprocess, sys, os, json

# ----------------------------------------------------------------------------- bits

class BitReader:
    def __init__(self, data): self.b = ''.join(f'{x:08b}' for x in data); self.p = 0
    def u(self, n):
        v = int(self.b[self.p:self.p+n] or '0', 2); self.p += n; return v
    def ue(self):
        z = 0
        while self.b[self.p] == '0': z += 1; self.p += 1
        self.p += 1
        return (1 << z) - 1 + self.u(z)
    def se(self):
        k = self.ue(); return (k + 1) // 2 if k & 1 else -(k // 2)

class BitWriter:
    def __init__(self): self.bits = []
    def u(self, n, v): self.bits += [(v >> i) & 1 for i in range(n - 1, -1, -1)]; return self
    def ue(self, v):
        x = v + 1; l = x.bit_length() - 1; self.u(l, 0); self.u(l + 1, x); return self
    def se(self, v): return self.ue(2 * v - 1 if v > 0 else -2 * v)
    def trailing(self):
        self.u(1, 1)
        while len(self.bits) % 8: self.bits.append(0)
        return self
    def bytes(self):
        assert len(self.bits) % 8 == 0
        return bytes(int(''.join(map(str, self.bits[i:i+8])), 2) for i in range(0, len(self.bits), 8))

def escape(rbsp):
    out = bytearray(); zeros = 0
    for x in rbsp:
        if zeros >= 2 and x <= 3: out.append(3); zeros = 0
        out.append(x); zeros = zeros + 1 if x == 0 else 0
    return bytes(out)

def unescape(payload):
    out = bytearray(); zeros = 0
    for x in payload:
        if zeros >= 2 and x == 3: zeros = 0; continue
        out.append(x); zeros = zeros + 1 if x == 0 else 0
    return bytes(out)

def nal(nal_type, ref_idc, rbsp, ext=None):
    """ext: 3 bytes of nal_unit_header_mvc_extension() for types 14 and 20 (part of what is escaped)"""
    return b'\x00\x00\x00\x01' + bytes([(ref_idc << 5) | nal_type]) + escape((ext or b'') + rbsp)

def mvc_ext(non_idr, priority, view_id, temporal, anchor, inter_view):
    v = (0 << 23) | (non_idr << 22) | (priority << 16) | (view_id << 6) | (temporal << 3) | (anchor << 2) | (inter_view << 1) | 1
    return v.to_bytes(3, 'big')

def split_nals(data):
    """-> list of (type, ref_idc, rbsp) from an Annex B stream"""
    out = []
    for m in re.finditer(rb'\x00\x00\x01', data): pass
    pos = [m.start() for m in re.finditer(rb'\x00\x00\x01', data)]
    for i, p in enumerate(pos):
        end = pos[i + 1] if i + 1 < len(pos) else len(data)
        chunk = data[p + 3:end]
        while chunk.endswith(b'\x00') and i + 1 < len(pos): chunk = chunk[:-1]  # zero_byte of the next 4-byte start code
        out.append((chunk[0] & 31, (chunk[0] >> 5) & 3, unescape(chunk[1:])))
    return out

# ----------------------------------------------------------------------------- parameter sets

def parse_sps(rbsp):
    r = BitReader(rbsp)
    s = {'profile': r.u(8)}; r.u(8); s['level'] = r.u(8); s['id'] = r.ue()
    assert s['profile'] == 100, 'the base and twin views have to be High profile streams'
    if r.ue() == 3: raise SystemExit('4:4:4 not supported')
    r.ue(); r.ue(); r.u(1)
    assert r.u(1) == 0, 'scaling matrices not supported by this tool'
    s['log2_max_frame_num'] = r.ue() + 4
    s['poc_type'] = r.ue()
    assert s['poc_type'] == 0, 'encode with B-frames so that x264 uses POC type 0'
    s['log2_max_poc_lsb'] = r.ue() + 4
    s['max_refs'] = r.ue()
    s['gaps_flag_bit'] = r.p           # position of gaps_in_frame_num_value_allowed_flag in the RBSP
    r.u(1)
    s['w_mbs'] = r.ue() + 1; s['h_mbs'] = r.ue() + 1
    assert r.u(1) == 1
    s['num_mbs'] = s['w_mbs'] * s['h_mbs']
    return s

def make_subset_sps(sps_rbsp, view_ids, anchor_refs, non_anchor_refs, level, gaps_flag_bit=None):
    """sps_rbsp: RBSP of the SPS of the base view. anchor_refs[i] / non_anchor_refs[i] = ([l0 view_ids], [l1 view_ids]).
    gaps_flag_bit: position of gaps_in_frame_num_value_allowed_flag, to set it in the subset SPS (the non-base
    views may then have gaps in their frame_num, which does not say anything about the base view)"""
    bits = ''.join(f'{x:08b}' for x in sps_rbsp).rstrip('0')[:-1]       # drop rbsp_stop_one_bit and alignment
    bits = f'{128:08b}' + bits[8:]                                       # profile_idc = Stereo High / Multiview High
    w = BitWriter(); w.bits = [int(c) for c in bits]
    if gaps_flag_bit is not None: w.bits[gaps_flag_bit] = 1
    w.u(1, 1)                                                            # bit_equal_to_one
    w.ue(len(view_ids) - 1)
    for v in view_ids: w.ue(v)
    for table in (anchor_refs, non_anchor_refs):
        for i in range(1, len(view_ids)):
            for lst in table[i]:
                w.ue(len(lst))
                for v in lst: w.ue(v)
    w.ue(0); w.u(8, level); w.ue(0)                                      # one level value, one operation point
    w.u(3, 0); w.ue(len(view_ids) - 1)
    for v in view_ids: w.ue(v)
    w.ue(len(view_ids) - 1)
    w.u(1, 0); w.u(1, 0)                                                 # mvc_vui_parameters_present_flag, additional_extension2_flag
    return w.trailing().bytes()

def make_pps_copy(pps_id, sps_id):
    """PPS of the synthetic views: CAVLC, 1 active reference, deblocking control present"""
    w = BitWriter()
    w.ue(pps_id).ue(sps_id).u(1, 0).u(1, 0).ue(0)
    w.ue(0).ue(0).u(1, 0).u(2, 0).se(0).se(0).se(0)
    w.u(1, 1).u(1, 0).u(1, 0)
    return w.trailing().bytes()

# ----------------------------------------------------------------------------- slices

def base_slice_info(rbsp, sps):
    r = BitReader(rbsp)
    first_mb = r.ue(); st = r.ue(); pps = r.ue(); fn = r.u(sps['log2_max_frame_num'])
    return first_mb, st, pps, fn

def slice_poc_lsb(rbsp, sps, idr):
    r = BitReader(rbsp); r.ue(); r.ue(); r.ue(); r.u(sps['log2_max_frame_num'])
    if idr: r.ue()
    return r.u(sps['log2_max_poc_lsb'])

def copy_slice(sps, pps_id, kind, idr, frame_num, poc_lsb, num_active, mods, ref_idx=0, mmcos=None):
    """kind 'P' or 'B'. mods = [mods_l0, mods_l1], each a list of (idc, value) or None
    (value = abs_diff_view_idx_minus1 for idc 4/5, abs_diff_pic_num_minus1 for idc 0/1, long_term_pic_num for 2).
    mmcos: None for sliding window marking, or the list of memory_management_control_operations of
    dec_ref_pic_marking(), each a tuple (op, args...) as ViewDpb.store() takes them.
    Every macroblock predicts from RefPicList0[ref_idx] (P) / RefPicList1[ref_idx] (B) with a null motion vector."""
    w = BitWriter()
    w.ue(0).ue(5 if kind == 'P' else 6).ue(pps_id).u(sps['log2_max_frame_num'], frame_num)
    if idr: w.ue(0)
    w.u(sps['log2_max_poc_lsb'], poc_lsb)
    if kind == 'B': w.u(1, 1)                                  # direct_spatial_mv_pred_flag
    w.u(1, 1).ue(num_active[0] - 1)                            # num_ref_idx_active_override_flag, l0
    if kind == 'B': w.ue(num_active[1] - 1)
    for l in range(1 if kind == 'P' else 2):                   # ref_pic_list_mvc_modification()
        m = mods[l]
        if not m: w.u(1, 0)
        else:
            w.u(1, 1)
            for idc, val in m: w.ue(idc).ue(val)
            w.ue(3)
    if idr:
        w.u(1, 0).u(1, 0)                                      # dec_ref_pic_marking: IDR
    elif not mmcos:
        w.u(1, 0)                                              # adaptive_ref_pic_marking_mode_flag: sliding window
    else:
        w.u(1, 1)
        for op in mmcos:                                       # 7.3.3.3, the arguments of each operation
            w.ue(op[0])
            if op[0] in (1, 3): w.ue(op[1])                    # difference_of_pic_nums_minus1
            if op[0] == 2:      w.ue(op[1])                    # long_term_pic_num
            if op[0] == 3:      w.ue(op[2])                    # long_term_frame_idx
            if op[0] == 6:      w.ue(op[1])                    # long_term_frame_idx
            if op[0] == 4:      w.ue(op[1])                    # max_long_term_frame_idx_plus1
        w.ue(0)                                                # end of the operations
    w.se(0)                                                    # slice_qp_delta
    w.ue(1)                                                    # disable_deblocking_filter_idc
    n_act = num_active[0] if kind == 'P' else num_active[1]
    def te(v):
        if n_act == 2: w.u(1, 1 - v)                           # te(v) with a range of 1 is one inverted bit
        elif n_act > 2: w.ue(v)
    if kind == 'P' and ref_idx == 0 and n_act == 1:
        w.ue(sps['num_mbs'])                                   # mb_skip_run: every macroblock is a P_Skip
    else:
        for _ in range(sps['num_mbs']):
            w.ue(0)                                            # mb_skip_run = 0
            w.ue(0 if kind == 'P' else 2)                      # P_L0_16x16 / B_L1_16x16
            te(ref_idx)
            w.se(0).se(0)                                      # mvd
            w.ue(0)                                            # coded_block_pattern = 0 (inter)
    return w.trailing().bytes()

# ----------------------------------------------------------------------------- the model of one view

class ViewDpb:
    """Independent restatement of the decoded reference picture marking (8.2.5, applied to one view by G.8.3)
    for what the scenarios need: frames only, and every picture of a copy view is a reference picture.

    Entries are (picNum or LongTermFrameIdx, name), name being the content of the picture ('T:<au>')."""

    def __init__(self, max_refs):
        self.max_refs = max(max_refs, 1)
        self.st = []        # short-term, [(PicNum, name)]
        self.lt = []        # long-term,  [(LongTermFrameIdx, name)]

    def idr(self):
        self.st, self.lt = [], []

    def gap(self, prev_pic_num, pic_num, max_frame_num):
        """8.2.5.2: the frame_num values that the view skipped get a "non-existing" short-term picture each,
        marked with the sliding window. They take a position in the lists but must never be read."""
        fn = (prev_pic_num + 1) % max_frame_num
        while fn != pic_num % max_frame_num:
            self.store(fn, 'X:%d' % fn, None)
            fn = (fn + 1) % max_frame_num

    def initial_p_list(self):
        """8.2.4.2.1: short-term by descending PicNum, then long-term by ascending LongTermPicNum"""
        return [(('st', n), name) for n, name in sorted(self.st, reverse=True)] + \
               [(('lt', i), name) for i, name in sorted(self.lt)]

    def store(self, pic_num, name, mmcos):
        """8.2.5.3 (sliding window, mmcos None) or 8.2.5.4 (the given memory_management_control_operations)"""
        if mmcos is None:
            if len(self.st) + len(self.lt) >= self.max_refs and self.st:
                self.st.remove(min(self.st))
            self.st.append((pic_num, name))
            return
        current_is_lt = False
        for op in mmcos:
            if op[0] == 1:                                             # a short-term picture is unused
                self.st = [e for e in self.st if e[0] != pic_num - (op[1] + 1)]
            elif op[0] == 2:                                           # a long-term picture is unused
                self.lt = [e for e in self.lt if e[0] != op[1]]
            elif op[0] == 3:                                           # a short-term picture becomes long-term
                target = [e for e in self.st if e[0] == pic_num - (op[1] + 1)]
                assert target, 'scenario error: MMCO 3 on a picture that is not a short-term reference'
                self.st = [e for e in self.st if e not in target]
                self.lt = [e for e in self.lt if e[0] != op[2]]
                self.lt.append((op[2], target[0][1]))
            elif op[0] == 4:                                           # MaxLongTermFrameIdx
                self.lt = [e for e in self.lt if e[0] <= op[1] - 1]
            elif op[0] == 6:                                           # the current picture is long-term
                self.lt = [e for e in self.lt if e[0] != op[1]]
                self.lt.append((op[1], name))
                current_is_lt = True
            else:
                raise AssertionError('MMCO %d is not in the model' % op[0])
        if not current_is_lt:
            self.st.append((pic_num, name))


def model_list(temporal, inter_view, mods, num_active, cur_pic_num, max_frame_num):
    """Independent restatement of G.8.2.1 + G.8.2.2 for what the scenarios need.

    temporal:    the initial list of the temporal references, as ViewDpb.initial_p_list() returns it
    inter_view:  the inter-view references in the order of the subset SPS, None where the view component is
                 not there or is not an inter-view reference (its entry is skipped, G.8.2.1 NOTE 1, but it
                 keeps its position, which is what picViewIdxLX of G.8.2.2.3 indexes)
    Returns the names of the final list, num_active long."""
    iv = [(('iv', j), name) for j, name in enumerate(inter_view) if name is not None]
    lst = (temporal[:num_active] + iv)[:num_active]
    lst = list(lst) + [None] * (num_active - len(lst))
    pred_view, pred_pic_num = -1, cur_pic_num
    max_view_idx = len(inter_view) - 1
    idx = 0
    for idc, val in (mods or []):
        if idc in (4, 5):                                             # G.8.2.2.3
            d = val + 1
            pred_view = pred_view - d if idc == 4 else pred_view + d
            if idc == 4 and pred_view < 0: pred_view += max_view_idx + 1
            if idc == 5 and pred_view > max_view_idx: pred_view -= max_view_idx + 1
            assert 0 <= pred_view <= max_view_idx, 'scenario error: picViewIdxLX out of range (%d)' % pred_view
            assert inter_view[pred_view] is not None, \
                'scenario error: the stream points at an inter-view reference that is not there'
            entry = (('iv', pred_view), inter_view[pred_view])
        elif idc in (0, 1):                                           # G.8.2.2.1
            d = val + 1
            no_wrap = pred_pic_num - d if idc == 0 else pred_pic_num + d
            if idc == 0 and no_wrap < 0: no_wrap += max_frame_num
            if idc == 1 and no_wrap >= max_frame_num: no_wrap -= max_frame_num
            pred_pic_num = no_wrap
            pic_num = no_wrap - max_frame_num if no_wrap > cur_pic_num else no_wrap
            match = [e for e in temporal if e[0] == ('st', pic_num)]
            assert match, 'scenario error: no short-term reference with PicNum %d' % pic_num
            entry = match[0]
        elif idc == 2:                                                # G.8.2.2.2
            match = [e for e in temporal if e[0] == ('lt', val)]
            assert match, 'scenario error: no long-term reference with LongTermPicNum %d' % val
            entry = match[0]
        else:
            raise AssertionError('modification_of_pic_nums_idc %d is not in the model' % idc)

        lst = lst[:idx] + [entry] + lst[idx:]
        idx += 1
        lst = lst[:idx] + [e for e in lst[idx:] if e is None or e[0] != entry[0]]
        lst = (lst + [None] * num_active)[:num_active]
    return [e if e is None else e[1] for e in lst]

# ----------------------------------------------------------------------------- stream assembly

def read_stream(path):
    nals = split_nals(open(path, 'rb').read())
    sps = next(n for n in nals if n[0] == 7); pps = next(n for n in nals if n[0] == 8)
    pics = [n for n in nals if n[0] in (1, 5)]
    return sps, pps, pics

def build(scenario, base_path, twin_paths, out_path):
    """scenario: dict with
         view_ids: [..] view_id of each view (index = view order index)
         views: ['base', ('twin', i), ('copy', {...}), ...]
         anchor_refs / non_anchor_refs: per view index -> ([l0 ids], [l1 ids])
         prefix: emit prefix NAL units for the base view
       Returns the expected output of each view as a description (see run_mvc_tests.py)."""
    (sps_n, pps_n, base_pics) = read_stream(base_path)
    sps = parse_sps(sps_n[2])
    twins = [read_stream(p) for p in twin_paths]
    for t in twins:
        assert t[0][2] == sps_n[2] and t[1][2] == pps_n[2], 'twin streams need the same SPS and PPS as the base view'
        assert len(t[2]) == len(base_pics)
    n = len(base_pics)
    vids = scenario['view_ids']
    nviews = len(vids)
    ssps = make_subset_sps(sps_n[2], vids, scenario['anchor_refs'], scenario['non_anchor_refs'], sps['level'],
                           sps['gaps_flag_bit'] if scenario.get('gaps_in_frame_num') else None)
    out = bytearray()
    out += nal(7, 3, sps_n[2]) + nal(15, 3, ssps) + nal(8, 3, pps_n[2]) + nal(8, 3, make_pps_copy(1, 0))

    # POC of the base view pictures (decoding order) for the copy views
    pocs = [slice_poc_lsb(p[2], sps, p[0] == 5) for p in base_pics]
    # the DPB of each copy view, to model the temporal part of its lists and its reference marking
    dpbs = {v: ViewDpb(sps['max_refs']) for v in range(1, nviews) if scenario['views'][v][0] == 'copy'}
    prev_pic_num = {v: 0 for v in dpbs}
    max_frame_num = 1 << sps['log2_max_frame_num']
    copy_log = []
    for au in range(n):
        btype, bref, brbsp = base_pics[au]
        idr = btype == 5
        if scenario.get('prefix', True):
            out += nal(14, bref, b'', mvc_ext(0 if idr else 1, 0, vids[0], 0, 1 if idr else 0, scenario.get('inter_view_flag', {}).get(vids[0], 1)))
        out += nal(btype, bref, brbsp)
        for v in range(1, nviews):
            kind = scenario['views'][v]
            anchor = scenario.get('anchor', lambda au, v: au == 0)(au, v)
            if kind[0] == 'twin':
                t, tref, trbsp = twins[kind[1]][2][au]
                out += nal(20, tref, trbsp, mvc_ext(0 if t == 5 else 1, 0, vids[v], 0, 1 if t == 5 else 0, scenario.get('inter_view_flag', {}).get(vids[v], 1)))
            else:
                cfg = kind[1]
                au_idr = idr
                lists = []
                for l in range(2):
                    ids = (scenario['anchor_refs'] if anchor else scenario['non_anchor_refs'])[v][l]
                    # a view component that is not an inter-view reference (inter_view_flag = 0) is not appended
                    # to the list, but it keeps its position in the inter-view references of the subset SPS
                    lists.append(['V:%d' % i if scenario.get('inter_view_flag', {}).get(i, 1) else None for i in ids])
                # an IDR view component has no temporal reference, G.8.2.1 only gives it inter-view ones
                if au_idr: dpbs[v].idr()

                # frame_num, which a scenario may make jump to leave a gap behind (8.2.5.2). It is settled
                # before the plan of the slice, which sees the DPB the gap left
                pic_num = 0 if au_idr else cfg.get('frame_num', lambda a: a)(au) % max_frame_num
                if not au_idr and pic_num != (prev_pic_num[v] + 1) % max_frame_num:
                    dpbs[v].gap(prev_pic_num[v], pic_num, max_frame_num)
                prev_pic_num[v] = pic_num

                # the plan of the slice, which may depend on what the view has in its DPB at this point
                plan = cfg['plan'](au, dpbs[v])
                num_active = plan.get('num_active', (1, 1))
                mods = plan.get('mods', [None, None])
                ref_idx = plan.get('ref_idx', 0)
                mmcos = plan.get('mmcos')
                rb = copy_slice(sps, 1, cfg['kind'], au_idr, pic_num, pocs[au], num_active, mods, ref_idx, mmcos)
                out += nal(20, 1, rb, mvc_ext(0 if au_idr else 1, 0, vids[v], 0, 1 if anchor else 0, 1))

                # for a B slice the temporal part of the list is not the one below (8.2.4.2.3 sorts it by POC):
                # the B scenarios must not depend on it, they put an inter-view reference at the entry they read
                temporal = [] if au_idr else dpbs[v].initial_p_list()
                l = 0 if cfg['kind'] == 'P' else 1
                final = model_list(temporal, lists[l], mods[l], num_active[l], pic_num, max_frame_num)
                copy_log.append({'view': v, 'au': au, 'anchor': bool(anchor), 'list': l, 'ref_idx': ref_idx,
                                 'entry': final[ref_idx], 'entries': final})
                # the picture is a reference picture of its view: it is marked once it is decoded
                dpbs[v].store(pic_num, 'T:%d' % au, None if au_idr else mmcos)
    open(out_path, 'wb').write(bytes(out))
    return {'num_pictures': n, 'copy_log': copy_log, 'pocs': pocs}
