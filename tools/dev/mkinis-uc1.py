#!/usr/bin/env python3
"""Write the boot inis (Engine/Config/{,web/,android/}Default.ini and DefUser.ini) from UC1's disc inis.

The disc's Default.ini/DefUser.ini (cooked as System/DefaultXbox.ini, DefUserXbox.ini) are taken as they are, with:
- the Xbox drivers mapped to this port's (XboxDrv.XboxClient -> SDL2Drv.SDL2Client, D3DDrv -> OpenGLDrv,
  XBoxAudio.XBoxAudioSubsystem -> UC1ALAudio.UC1ALAudioSubsystem, XboxDrv.XboxLoadSaveManager -> Engine.LoadSaveManager);
- the disc's [XBoxAudio.XBoxAudioSubsystem] values as [UC1ALAudio.UC1ALAudioSubsystem] (AmbientFactor, which no class
  reads, left out), followed by the port's own keys of that section in the current Default.ini;
- [URL] Port 7777 for the game (UT2003's and UC2's port; the Xbox's 1000 is a privileged port on Linux);
- [Engine.GameEngine] TitleUpdate=True first (the Xbox Live Title Update's behaviour; False runs the disc's);
- this port's own sections added (drivers, ufront, UC1Movie), each set's taken from its current Default.ini (the web
  and Android sets keep their GL4ESDrv render device);
- the [ConfigVersion] section first;
- in DefUser.ini's [Engine.Input], the keyboard and the mouse bound to the pad's commands and the number keys to the
  weapon groups (KEYBOARD), on keys the disc leaves empty or binds to the debug keyboard's typing line.
The [Engine.Input] pad bindings (Joy1-Joy16, JoyX, JoyY, JoyU, JoyV) stay as the disc has them.

  mkinis-uc1.py <cooked UC1 System dir> [<config version>]   (default: the version Default.ini has now)
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CONFIG = os.path.join(HERE, '..', '..', 'Engine', 'Config')
# Sections this port adds, copied from the current Default.ini.
PORT_SECTIONS = ['SDL2Drv.SDL2Client', 'SDL2Drv.MenuPadKeys', 'ALAudio.ALAudioSubsystem', 'WebRTCDrv.WebRTCNetDriver',
                 'OpenGLDrv.OpenGLRenderDevice', 'OpenGL4Drv.OpenGL4RenderDevice', 'PixoDrv.PixoRenderDevice', 'Engine.NullRenderDevice',
                 'GL4ESDrv.GL4ESRenderDevice', 'ufront.Shadows', 'ufront.AutoFOV', 'UC1Movie']
# The keyboard and the mouse: the pad's commands (the D-pad's moves, so that double-tap dodges work as on the D-pad),
# on UT2003's PC keys where it had one (F1 scores, F2 personal stats, V voice menu, the wheel down for the next weapon,
# End center view), and the number keys for the weapon groups 1 to 10 (0 is group 10).
# The mouse's motion is the right stick (SDL2Drv), so MouseX and MouseY stay unbound.
KEYBOARD = [('%d' % (g % 10), 'SwitchWeapon %d' % g) for g in range(1, 11)] + [
    ('W', 'MoveForward'), ('S', 'MoveBackward'), ('A', 'StrafeLeft'), ('D', 'StrafeRight'),
    ('Up', 'MoveForward'), ('Down', 'MoveBackward'), ('Left', 'StrafeLeft'), ('Right', 'StrafeRight'),
    ('Space', 'Jump'), ('LeftMouse', 'Fire'), ('RightMouse', 'AltFire'), ('MiddleMouse', 'CenterView'),
    ('End', 'CenterView'), ('MouseWheelDown', 'NextWeapon'), ('MouseWheelUp', 'PrevWeapon'), ('E', 'NextWeapon'),
    ('Q', 'PrevWeapon'), ('V', 'VoiceMenu'), ('F1', 'ShowScores'), ('Tab', 'ShowScores'), ('F2', 'ShowPersonalStats'),
    ('Escape', 'ShowMenu'), ('B', 'NextFreeVoiceChannel'),
]
# Disc sections replaced by the port's.
DROP_SECTIONS = ['XboxDrv.XboxClient', 'D3DDrv.D3DRenderDevice']
# The disc's audio section, renamed for the port's audio device; keys no class reads are left out.
AUDIO_SECTION = ('XBoxAudio.XBoxAudioSubsystem', 'UC1ALAudio.UC1ALAudioSubsystem', ['AmbientFactor'])
# The port's keys of that section when the current Default.ini has none yet (its Backends stays the compiled,
# per-platform default).
AUDIO_PORT_KEYS = ['OutputDevice=', 'WaveFile=', 'MaxVoices=48', 'UseEFX=True', 'UseHRTF=False', 'CueLog=True']


def sections(text):
    """[(name, [lines])] in file order; lines without the header."""
    out = []
    cur = None
    for line in text.splitlines():
        m = re.match(r'^\[(.+)\]\s*$', line)
        if m:
            cur = (m.group(1), [])
            out.append(cur)
        elif cur is not None:
            cur[1].append(line)
    return out


def render(secs):
    text = []
    for name, lines in secs:
        while lines and not lines[-1].strip():
            lines = lines[:-1]
        text.append('[%s]' % name)
        text += lines
        text.append('')
    return '\n'.join(text) + '\n'


def write_set(sysdir, version, setdir):
    disc = sections(open(os.path.join(sysdir, 'DefaultXbox.ini'), encoding='latin-1').read())
    port = dict(sections(open(os.path.join(setdir, 'Default.ini'), encoding='latin-1').read()))
    renderdevice = [l for l in port['Engine.Engine'] if l.startswith('RenderDevice=')][0]
    out = [('ConfigVersion', ['Version=%s' % version])]
    for name, lines in disc:
        if name in DROP_SECTIONS:
            continue
        if name == 'Engine.Engine':
            new = []
            for l in lines:
                k = l.split('=', 1)[0]
                if k == 'RenderDevice' and 'D3DDrv' in l:
                    l = renderdevice
                elif k == 'AudioDevice':
                    l = 'AudioDevice=UC1ALAudio.UC1ALAudioSubsystem'
                elif k == 'ViewportManager':
                    l = 'ViewportManager=SDL2Drv.SDL2Client'
                elif k == 'LoadSaveManager':
                    l = 'LoadSaveManager=Engine.LoadSaveManager'
                new.append(l)
            lines = new
        if name == AUDIO_SECTION[0]:
            disc_keys = [l.split('=', 1)[0] for l in lines if '=' in l]
            extra = [l for l in port.get(AUDIO_SECTION[1], AUDIO_PORT_KEYS)
                     if '=' in l and l.split('=', 1)[0] not in disc_keys]
            name = AUDIO_SECTION[1]
            lines = [l for l in lines if l.split('=', 1)[0] not in AUDIO_SECTION[2] and l.strip()] + extra
        if name == 'Engine.GameEngine':
            lines = ['TitleUpdate=True'] + [l for l in lines if not l.startswith('TitleUpdate=')]
        if name == 'URL':
            lines = [('EXEName=uc1-bin' if l.startswith('EXEName=') else
                      'Port=7777' if l.startswith('Port=') else l) for l in lines]
        out.append((name, lines))
        if name == 'IpDrv.TcpNetDriver':
            out.append(('WebRTCDrv.WebRTCNetDriver', port['WebRTCDrv.WebRTCNetDriver']))
    for name in PORT_SECTIONS:
        if name not in [n for n, _ in out]:
            out.append((name, port[name]))
    open(os.path.join(setdir, 'Default.ini'), 'w', newline='').write(render(out))
    user = sections(open(os.path.join(sysdir, 'DefUserXbox.ini'), encoding='latin-1').read())
    keys = dict(KEYBOARD)
    for name, lines in user:
        if name == 'Engine.Input':
            for i, l in enumerate(lines):
                k = l.split('=', 1)[0]
                if k in keys and (l == k + '=' or l == k + '=type'):
                    lines[i] = '%s=%s' % (k, keys[k])
    open(os.path.join(setdir, 'DefUser.ini'), 'w', newline='').write(
        render([('ConfigVersion', ['Version=%s' % version])] + user))


def main():
    sysdir = sys.argv[1]
    if len(sys.argv) > 2:
        version = sys.argv[2]
    else:
        m = re.search(r'^Version=(\d+)', open(os.path.join(CONFIG, 'Default.ini')).read(), re.M)
        version = m.group(1)
    for sub in ('', 'web', 'android'):
        write_set(sysdir, version, os.path.join(CONFIG, sub))


if __name__ == '__main__':
    main()
