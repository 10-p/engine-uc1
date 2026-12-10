#!/usr/bin/env python3
"""check.py <scenario> <game.log>: check the input test channel's log of a scenario against UC1's pad behaviour.

The scenario's "log mark <name>" lines split the log; each check reads the SDL2Input lines of one part. Prints one
line per check and exits 1 when one fails.
"""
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
    t = events(p.get('trigger-1', []), 1)
    check(t == ['Joy8 Press', 'Joy8 Release'], 'right trigger: no press at 30/255, press at 31', str(t))
    s = [l for l in p.get('stick-0', []) if l.startswith('event') and 'key=JoyX' in l]
    vals = sorted(set(float(re.search(r'delta=(\S+)', l).group(1)) for l in s))
    check(0.5 in vals and not any(0 < v < 0.4 for v in vals), 'merge: the stick is sent at 0.5, not under 0.4', str(vals))
    r = p.get('rumble', [])
    check(any('rumble port=0 effect=Damage strength=1.00,1.00 time=0.20,0.20' in l for l in r), 'rumble: Damage')
    # The first menu hides the level, and UC1 keeps the motors off under such a menu.
    check(not any(re.match(r'motors port=0 left=65535', l) for l in r), 'rumble: off under a menu that hides the level')


def main():
    scen, log = sys.argv[1], sys.argv[2]
    p = parts(log)
    {'pads-menu': pads_menu}[scen](p)
    print('%d failed' % len(FAILED))
    sys.exit(1 if FAILED else 0)


if __name__ == '__main__':
    main()
