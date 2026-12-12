#!/usr/bin/env python3
"""check.py <scenario> <game.log>: check the input test channel's log of a scenario against UC1's pad behaviour.

The scenario's "log mark <name>" lines split the log; each check reads the SDL2Input lines of one part. Prints one
line per check and exits 1 when one fails.
"""
import math
import re
import sys

LINE = re.compile(r'^\w+: (?:SDL2Input: )?(.*)$')


def parts(path):
    out, cur = {}, None
    for raw in open(path, errors='replace'):
        if 'SDL2Input' not in raw:
            continue
        m = re.search(r'SDL2Input: (.*)$', raw.rstrip())
        if not m:
            continue
        text = m.group(1)
        mk = re.match(r'test: log mark (\S+)', text)
        if mk:
            cur = mk.group(1)
            out[cur] = []
            continue
        if cur:
            out[cur].append(text)
    return out


def events(lines, port=None):
    ev = []
    for l in lines:
        m = re.match(r'event vp=(\d+) port=(\d+) key=(\S+) action=(\S+) delta=(\S+)', l)
        if m and m.group(4) != 'Axis' and (port is None or int(m.group(2)) == port):
            ev.append('%s %s' % (m.group(3), m.group(4)))
    return ev


FAILED = []


def check(ok, what, detail=''):
    print('%s %s %s' % ('ok  ' if ok else 'FAIL', what, detail))
    if not ok:
        FAILED.append(what)


def pads_menu(p):
    check(events(p.get('press-a-0', []), 0) == ['Joy1 Press', 'Joy1 Release'], 'A on pad 0: Joy1 press, release',
          str(events(p.get('press-a-0', []))))
    b = p.get('press-b-1', [])
    check(events(b, 1) == ['Joy2 Press', 'Joy2 Release'], 'B on pad 1: Joy2 press, release', str(events(b)))
    check(any(re.match(r'merge vp=0 pad \d+ -> 1', l) for l in b), 'merge: pad 1 takes the viewport')
    h = events(p.get('hold-down-0', []), 0)
    holds = h.count('Joy10 Hold')
    check(h[:1] == ['Joy10 Press'] and h[-1:] == ['Joy10 Release'] and 3 <= holds <= 5,
          'held D-pad down: press, holds after 0.2 s then every 0.1 s, release', str(h))
    t = [e for e in events(p.get('trigger-1', []), 1) if not e.endswith('Hold')]
    check(t == ['Joy8 Press', 'Joy8 Release'], 'right trigger: no press at 30/255, press at 31', str(t))
    s = [l for l in p.get('stick-0', []) if l.startswith('event') and 'key=JoyX' in l]
    vals = sorted(set(float(re.search(r'delta=(\S+)', l).group(1)) for l in s))
    check(0.5 in vals and not any(0 < v < 0.4 for v in vals), 'merge: the stick is sent at 0.5, not under 0.4', str(vals))
    r = p.get('rumble', [])
    check(any('rumble port=0 effect=Damage strength=1.00,1.00 time=0.20,0.20' in l for l in r), 'rumble: Damage')
    # The first menu hides the level, and UC1 keeps the motors off under such a menu.
    check(not any(re.match(r'motors port=0 left=65535', l) for l in r), 'rumble: off under a menu that hides the level')


def viewports(lines, tag):
    out = {}
    for l in lines:
        m = re.match(r'vp %s (\d+) split=(\d+) pad=(-?\d+) state=(\d+) rect=(-?\d+),(-?\d+),(\d+),(\d+)' % tag, l)
        if m:
            out[int(m.group(1))] = tuple(int(x) for x in m.groups()[1:])
    frame = None
    for l in lines:
        m = re.match(r'vps %s n=\d+ frame=(\d+)x(\d+)' % tag, l)
        if m:
            frame = (int(m.group(1)), int(m.group(2)))
    return out, frame


def split(p):
    j = p.get('join', [])
    check(any(re.match(r'join port=1: Start', l) for l in j), 'Start on a pad no player has asks to join')
    vps, frame = viewports(p.get('fullscreen', []) + p.get('join', []) + p.get('own-pad', []), 'joined')
    check(len(vps) == 2 and frame is not None, 'two viewports after the join', str(vps))
    if len(vps) == 2 and frame:
        w, h = frame
        check(vps[0] == (0, 0, 0, 0, 0, w, h // 2), 'player one: the top half', str(vps[0]))
        check(vps[1] == (1, 1, 0, 0, h // 2, w, h - h // 2), 'player two (pad 1): the bottom half', str(vps[1]))
    o = p.get('own-pad', [])
    check(events(o, 1) == ['Joy1 Press', 'Joy1 Release'] and all('vp=1 port=1' in l for l in o if 'port=1' in l and l.startswith('event')),
          "pad 1's events reach player two only", str(events(o, 1)))
    check(all('vp=0 port=0' in l for l in o if 'port=0' in l and l.startswith('event')), "pad 0's events reach player one only")
    k = p.get('keyboard', [])
    ax = [float(re.search(r'aBaseY=(\S+)', l).group(1)) for l in k if l.startswith('axes vp=0')]
    # SSE float math (64-bit) lands one float step from the x87 result: the tolerance covers it.
    check(bool(ax) and all(abs(a - 87381.336) < 0.02 or abs(a - 174762.672) < 0.02 for a in ax if a),
          "W is the D-pad's MoveForward for player one (87381 a tick)", str(ax[:4]))
    f = p.get('fullscreen', [])
    fs, frame = viewports(f, 'fullscreen')
    check(len(fs) == 2 and fs[0][3:] == (0, 0) + ((frame[0], frame[1]) if frame else ()) and fs[1][5:] == (0, 0),
          'FULLSCREENVIEWPORT 0: player one alone', str(fs))
    sp, _ = viewports(f, 'split')
    check(len(sp) == 2 and sp[1][4] > 0, 'FULLSCREENVIEWPORT -1: the split layout again', str(sp))
    lost = p.get('lost', [])
    check(any('test: exec XCLIENT CONTROLLER_CONNECTED 1' in l for l in lost), 'lost: the channel asked')
    log = open(sys.argv[2], errors='replace').read()
    seg = log[log.find('log mark lost'):log.find('log mark end')]
    check('player 1 lost the pad on port 1' in seg and 'menu vp=1 open XInterfaceCommon.MenuLostController (1)' in seg,
          "lost: player two's pad goes, its lost-controller menu opens with the port")
    answers = re.findall(r'CONTROLLER_CONNECTED 1\n(?:.*\n)*?\w+: (TRUE|FALSE)', seg)
    check(answers[:2] == ['FALSE', 'TRUE'], 'XCLIENT CONTROLLER_CONNECTED: FALSE without the pad, TRUE with it', str(answers))


def split_layout(n, w, h):
    """UC1's rectangles of n players (TU 0x00028960), in the order of their pads: (x, y, w, h)."""
    hw, hh = w // 2, h // 2
    if n == 2:
        return [(0, 0, w, hh), (0, hh, w, h - hh)]
    if n == 3:
        return [(0, 0, w, hh), (0, hh, hw, h - hh), (hw, hh, w - hw, h - hh)]
    return [(0, 0, hw, hh), (0, hh, hw, h - hh), (hw, hh, w - hw, h - hh), (hw, 0, w - hw, hh)]


SHOWN = re.compile(r'\[AutoFOV\] shown viewport=(\d+) rect=(\d+),(\d+) (\d+)x(\d+) base=(\S+) effective=(\S+) '
                   r'horizontal=(\S+) vertical=(\S+) ui=(\d+),(\d+) (\d+)x(\d+)')


def split4(p):
    for tag, n in (('two', 2), ('three', 3), ('four', 4)):
        lines = p.get(tag, [])
        vps, frame = viewports(lines, tag)
        mv = [re.search(r'maxviewports=(-?\d+)', l) for l in lines if l.startswith('vps %s ' % tag)]
        check(mv[:1] and mv[0] and mv[0].group(1) == '4', '%s players: the level takes four (MaxViewports)' % n,
              str([m.group(0) for m in mv if m]))
        check(len(vps) == n and frame is not None, '%s players: %s viewports' % (n, n), str(vps))
        if len(vps) == n and frame:
            want = split_layout(n, *frame)
            got = [vps[i][3:] for i in range(n)]
            check(got == want, '%s players: UC1\'s layout by pad' % n, str(got))
    log = open(sys.argv[2], errors='replace').read()
    seg = log[:log.find('log mark end')]
    shown = {}
    for m in SHOWN.finditer(seg):
        shown[int(m.group(1))] = [float(x) for x in m.groups()[1:]]
    vps, frame = viewports(p.get('four', []), 'four')
    check(len(shown) >= 4 and frame is not None, 'four players: a shown line per view (-UFRONTLOG)', str(sorted(shown)))
    if len(shown) < 4 or not frame:
        return
    w, h = frame
    fw, fh = min(w, h * 4 / 3), min(h, w * 3 / 4)
    for i in range(4):
        x, y, vw, vh, base, eff, hor, ver, ux, uy, uw, uh = shown[i]
        t = math.tan(math.radians(hor / 2)) / math.tan(math.radians(ver / 2))
        check(abs(t / (vw / vh) - 1) < 0.01, 'view %d: square pixels' % (i + 1), '%.3f vs %.3f' % (t, vw / vh))
        full = max(base, math.degrees(2 * math.atan(math.tan(math.radians(base / 2)) * (w / h) / (4 / 3))))
        check(abs(hor - full) < 0.5, "view %d: the window's horizontal FOV" % (i + 1), '%.2f vs %.2f' % (hor, full))
        centred = abs((ux - x) - (x + vw - ux - uw)) <= 1 and abs((uy - y) - (y + vh - uy - uh)) <= 1
        check(centred and abs(uw - vw * fw / w) <= 1 and abs(uh - vh * fh / h) <= 1,
              "view %d: the HUD is its share of the 4:3 rectangle, centred in the view" % (i + 1),
              'ui %d,%d %dx%d in %d,%d %dx%d' % (ux, uy, uw, uh, x, y, vw, vh))


def remap(v, scale, exp, ratemax):
    v /= 32768.0
    neg = v < 0
    v = abs(v)
    out = v * scale + v ** exp
    return (-out if neg else out) * ratemax / (1 + scale)


def mouse(p):
    # The shipped look curve ([Engine.XBoxPlayerInput] HScale 0, HExponent 1, HLookRateMax 1500, V* 0/1/750), the
    # default view (DefaultFOV 85) and MouseDegreesPerCount 0.06: Remap(axis) = rate * 0.06 * 65536/360 / (0.32 * 85).
    k = 0.06 * 65536 / 360 / (0.32 * 85)
    for part, axis, curve, counts in (('slow', 'aBaseX', (0, 1, 1500), 3), ('fast', 'aBaseX', (0, 1, 1500), 400),
                                      ('up', 'aBaseZ', (0, 1, 750), 6)):
        lines = p.get(part, [])
        rows = []
        for l in lines:
            m = re.match(r'axes vp=0 dt=(\S+) .*%s=(\S+)' % axis, l)
            if m and float(m.group(2)):
                rows.append((float(m.group(1)), float(m.group(2))))
        ok = bool(rows)
        for dt, a in rows:
            want = counts / dt * k
            got = remap(a, *curve)
            ok = ok and abs(got - want) <= 0.01 * want + 0.5
        check(ok, 'mouse %s: the turn rate is the mouse rate times MouseDegreesPerCount, with no cap' % part,
              str([(round(dt, 4), round(remap(a, *curve), 2), round(counts / dt * k, 2)) for dt, a in rows[:3]]))
    fast = [float(re.search(r'aBaseX=(\S+)', l).group(1)) for l in p.get('fast', []) if l.startswith('axes vp=0')]
    fast = [a for a in fast if a]
    check(bool(fast) and all(a > 32768 for a in fast), "mouse fast: past the stick's full tilt", str(fast[:3]))


def rumble(p):
    def motors(part):
        return [tuple(int(x) for x in m.groups()) for m in
                (re.match(r'motors port=0 left=(\d+) right=(\d+)', l) for l in p.get(part, [])) if m]
    for part, on in (('damage', (65535, 65535)), ('lightning', (65535, 32767)), ('unknown', (32767, 32767))):
        m = motors(part)
        check(m[:1] == [on] and m[-1:] == [(0, 0)], 'rumble %s: %s, then off when its time ends' % (part, on), str(m))
    n = motors('noise')
    check(n[:1] == [(13107, 13107)] and (0, 0) not in n, 'rumble ShieldNoise: 0.2 until stopped', str(n[:3]))
    check(motors('stop')[-1:] == [(0, 0)], 'rumble stop', str(motors('stop')))


def travel(p):
    log = open(sys.argv[2], errors='replace').read()
    seg = log[log.find('log mark travel'):]
    check('Critical' not in seg, 'travel: no critical error while the level changes')
    check(re.search(r'ScriptLog: URL: Entry\?', seg) is not None, 'travel: the loading vignette got the new URL')
    check('log mark arrived' in log, 'travel: the game runs on in the new level')
    a = p.get('arrived', [])
    check(any(re.match(r'vp game 0 .* actor=(?!None)', l) for l in a), "travel: player one has the new level's player")
    check(events(a, 0) == ['Joy1 Press', 'Joy1 Release'], "travel: the pad reaches the new level's player", str(events(a, 0)))
    check(any(re.match(r'vps game n=1 frame=\S+ fullscreen=-1', l) for l in a),
          "travel: the new level starts with the split layout (the relaunch's client init)")
    r = p.get('rumble', [])
    check(any(re.match(r'motors port=0 left=65535 right=65535', l) for l in r), 'travel: the pad rumbles in the new level')
    vps, frame = viewports(p.get('join', []), 'joined')
    check(len(vps) == 2 and vps[1][5] > 0 and vps[1][6] > 0, 'travel: a player joining after the travel is drawn', str(vps))


def main():
    scen, log = sys.argv[1], sys.argv[2]
    p = parts(log)
    {'pads-menu': pads_menu, 'split': split, 'split4': split4, 'mouse': mouse, 'rumble': rumble,
     'travel': travel}[scen](p)
    print('%d failed' % len(FAILED))
    sys.exit(1 if FAILED else 0)


if __name__ == '__main__':
    main()
