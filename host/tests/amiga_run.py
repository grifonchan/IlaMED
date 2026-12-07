#!/usr/bin/env python3
"""Run an AmigaDOS boot directory in a headless, isolated Amiberry.

usage: amiga_run.py <hd_dir> [--timeout S] [--shot out.png] [--shot-delay S]
                    [--kick ROM] [--rtg]

<hd_dir> is mounted as DH0: and booted; its S/Startup-Sequence must end with
    echo "DONE" >>RESULT.TXT
The emulator gets its own HOME/XDG dirs (so it never touches the user's
Amiberry settings or control socket), SDL offscreen/dummy drivers and
headless=true, as in Amiberry's own test-suite. Only this process is killed.
--shot takes an emulator screenshot through the IPC socket before quitting
(after DONE, or after --shot-delay seconds if given).
"""
import argparse, atexit, os, re, shutil, socket, subprocess, sys, tempfile, threading, time

DEF_KICK = '/home/griffon/CondivisaVM/rom/amiga-os-310-a4000.rom'


# US keymap: char -> (rawkey, shift)
RAWKEY = {c: (0x01 + i, 0) for i, c in enumerate('1234567890')}
RAWKEY.update({c: (0x10 + i, 0) for i, c in enumerate('qwertyuiop')})
RAWKEY.update({c: (0x20 + i, 0) for i, c in enumerate('asdfghjkl')})
RAWKEY.update({c: (0x31 + i, 0) for i, c in enumerate('zxcvbnm')})
RAWKEY.update({'-': (0x0B, 0), '=': (0x0C, 0), ';': (0x29, 0), "'": (0x2A, 0), ',': (0x38, 0), '.': (0x39, 0),
               '/': (0x3A, 0), ' ': (0x40, 0), ':': (0x29, 1), '_': (0x0B, 1), '"': (0x2A, 1)})
SHIFTED = ':_"'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('hd')
    ap.add_argument('--timeout', type=float, default=120)
    ap.add_argument('--shot')
    ap.add_argument('--shot-delay', type=float)
    ap.add_argument('--kick', default=os.environ.get('KICKSTART', DEF_KICK))
    ap.add_argument('--rtg', action='store_true', help='add UAE RTG board (needs P96 on the HD)')
    ap.add_argument('--dh0', metavar='DIR', help='with --os32: a COPY of this system directory is DH0: instead of the hardfile (e.g. a FamiOS install)')
    ap.add_argument('--os32', metavar='VHD', help='AmigaOS 3.2 A1200/040+RTG setup: a COPY of this hardfile is DH0:, <hd_dir> becomes TEST: and boots first')
    ap.add_argument('--xvfb', action='store_true', help='render into a private Xvfb instead of SDL offscreen (needed for RTG: Amiberry derives P96 modes from the host display modes); implied by --os32')
    ap.add_argument('--ipc', action='append', default=[], help='extra IPC command sent at the end (debug)')
    ap.add_argument('--script', help='interaction script run while waiting: lines "sleep S", "key RAW" (Amiga rawkey, hex ok), "shot FILE", "ipc CMD"')
    a = ap.parse_args()
    # never run next to someone else's emulator (other projects serialise on it)
    busy = subprocess.run(['pgrep', '-a', '-x', 'amiberry'], capture_output=True, text=True).stdout.strip()
    if busy:
        sys.exit('amiga_run: another Amiberry is running, not starting:\n' + busy)
    hd = os.path.abspath(a.hd)
    work = tempfile.mkdtemp(prefix='ilamed_ab_')
    cfg = os.path.join(work, 'test.uae')
    opts = [
        'use_gui=no', f'kickstart_rom_file={a.kick}', 'chipset=aga',
        'cpu_model=68030', 'fpu_model=68882', 'cpu_speed=max', 'cpu_compatible=false',
        'cycle_exact=false', 'cpu_cycle_exact=false', 'cpu_memory_cycle_exact=false',
        'blitter_cycle_exact=false', 'immediate_blits=true', 'cachesize=8192',
        'chipmem_size=4', 'z3mem_size=64', f'filesystem2=rw,DH0:TEST:{hd},0',
        'sound_output=interrupts',   # Paula IRQs emulated (audio.device needs them), no host audio
    ]
    if a.rtg:
        opts += ['gfxcard_size=16', 'gfxcard_type=ZorroIII']
    model = 'A4000'
    if a.os32:
        # mirrors the user's AmigaOS3.2-040.uae, but the hardfile is a private copy
        vhd = os.path.join(work, os.path.basename(a.os32))
        if a.dh0:
            vhd = os.path.join(work, 'dh0')
            shutil.copytree(a.dh0, vhd, symlinks=True)
            atexit.register(shutil.rmtree, vhd, True)      # a copy of someone's system: not left in /tmp
        else:
            shutil.copyfile(a.os32, vhd)
        model = 'A1200'
        opts = [
            'use_gui=no', 'kickstart_rom_file=/home/griffon/CondivisaVM/rom/A1200.47.115.rom',
            'chipset=aga', 'chipset_compatible=A1200', 'ide=a600/a1200',
            'cpu_type=68040', 'cpu_model=68040', 'fpu_model=68040', 'cpu_speed=max',
            'cpu_compatible=false', 'cycle_exact=false', 'cpu_cycle_exact=false',
            'cpu_memory_cycle_exact=false', 'blitter_cycle_exact=false', 'cachesize=16384',
            'chipmem_size=4', 'fastmem_size=0', 'z3mem_size=128', 'cpu_24bit_addressing=false',
            'gfxcard_size=16', 'gfxcard_type=ZorroIII', 'rtg_nocustom=true', 'rtg_modes=0x112',
            'uaeboard=full+indirect', 'gfxcard_hardware_sprite=true', 'gfxcard_multithread=true',
            f'filesystem2=rw,DH0:DH0:{vhd},6' if a.dh0 else f'hardfile2=rw,DH0:{vhd},32,1,2,512,0,,uae0',
            f'filesystem2=rw,TEST:TEST:{hd},10',
            'sound_output=interrupts', 'sound_frequency=44100',
        ]
    # ILA_SOUND=exact: the user's real-time audio path (with SDL's "disk" driver: the host audio
    # goes to <work>/audio.raw instead of the speakers)
    snd = os.environ.get('ILA_SOUND')
    if snd:
        opts = [o for o in opts if not o.startswith('sound_output=')] + [f'sound_output={snd}']
    # ILA_UAE_OPTS="key=val;key=val": extra emulator options (e.g. amiberry.midiout_device_name=aseqdump)
    opts += [o for o in os.environ.get('ILA_UAE_OPTS', '').split(';') if o]
    with open(cfg, 'w') as f:
        f.write('\n'.join(opts) + '\n')
    env = dict(os.environ)
    env.update({'HOME': work, 'XDG_RUNTIME_DIR': work,
                'XDG_CONFIG_HOME': os.path.join(work, 'config'),
                'XDG_DATA_HOME': os.path.join(work, 'data'),
                'AMIBERRY_HOME_DIR': os.path.join(work, 'home'),
                'SDL_VIDEO_DRIVER': 'offscreen', 'SDL_VIDEODRIVER': 'offscreen',
                'SDL_AUDIO_DRIVER': 'dummy', 'SDL_AUDIODRIVER': 'dummy'})
    env.pop('AMIBERRY_CONFIG_DIR', None)
    if snd:
        env['SDL_AUDIO_DRIVER'] = env['SDL_AUDIODRIVER'] = 'disk'
        env['SDL_DISKAUDIOFILE'] = env['SDL_AUDIO_DISK_OUTPUT_FILE'] = os.path.join(work, 'audio.raw')   # SDL2 / SDL3 names
    xvfb = None
    if a.xvfb or a.os32:
        # private virtual X server: invisible, but with real display modes
        rfd, wfd = os.pipe()
        xvfb = subprocess.Popen(['Xvfb', '-displayfd', str(wfd), '-screen', '0', '1920x1080x24',
                                 '-nolisten', 'tcp', '-noreset'], pass_fds=(wfd,),
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        os.close(wfd)
        disp = os.read(rfd, 64).decode().strip()
        os.close(rfd)
        env['DISPLAY'] = ':' + disp
        env.pop('WAYLAND_DISPLAY', None)
        env['SDL_VIDEO_DRIVER'] = env['SDL_VIDEODRIVER'] = 'x11'
    result = os.path.join(hd, 'RESULT.TXT')
    if os.path.exists(result):
        os.remove(result)

    out = []
    extra = [] if os.environ.get('ILA_NO_HEADLESS') else ['-s', 'headless=true']
    sopts = [x for o in opts if not o.startswith('use_gui') for x in ('-s', o)]
    proc = subprocess.Popen(['amiberry', '--model', model, *sopts, *extra, '-G', '--log'],
                            env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            stdin=subprocess.DEVNULL)

    def drain():
        for raw in proc.stdout:
            out.append(raw.decode(errors='replace'))
    threading.Thread(target=drain, daemon=True).start()

    def endpoint():
        for line in out:
            m = re.search(r'IPC: Listening on (\S+)', line)
            if m:
                return m.group(1)
        return None

    def ipc(cmd):
        ep = endpoint()
        if not ep:
            return None
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(15)
        try:
            s.connect(ep)
            s.sendall((cmd + '\n').encode())
            buf = b''
            while not buf.endswith(b'\n'):
                c = s.recv(65536)
                if not c:
                    break
                buf += c
            return buf.decode(errors='replace').strip()
        except OSError as e:
            return f'ERR {e}'
        finally:
            s.close()

    t0 = time.monotonic()
    done = False
    if a.script:
        for line in open(a.script):
            line = line.strip()
            if not line or line.startswith('#'):
                continue
            cmd, _, arg = line.partition(' ')
            if cmd == 'sleep':
                time.sleep(float(arg))
            elif cmd == 'key':
                code = int(arg, 0)
                print(f'key {arg}: {ipc(f"SEND_KEY\t{code}\t1")} / {ipc(f"SEND_KEY\t{code}\t0")}')
                time.sleep(0.15)
            elif cmd in ('keydown', 'keyup'):
                code = int(arg, 0)
                print(f'{cmd} {arg}: {ipc(f"SEND_KEY\t{code}\t{1 if cmd == "keydown" else 0}")}')
                time.sleep(0.1)
            elif cmd == 'mouse':             # mouse DX DY BUTTONS (relative, like SEND_MOUSE)
                dx, dy, bt = arg.split()
                print(f'mouse {arg}: {ipc(f"SEND_MOUSE\t{dx}\t{dy}\t{bt}")}')
                time.sleep(0.1)
            elif cmd in ('moveto', 'click'):  # absolute screen position (pointer homed top-left first)
                x, y = (int(v) for v in arg.split())
                # deltas are summed per emulated frame and clamped (~127): one step per frame
                for _ in range(25):
                    ipc('SEND_MOUSE\t-100\t-100\t0'); time.sleep(0.04)
                while x or y:
                    dx, dy = max(-100, min(100, x)), max(-100, min(100, y))
                    ipc(f'SEND_MOUSE\t{dx}\t{dy}\t0'); time.sleep(0.04)
                    x -= dx; y -= dy
                time.sleep(0.2)
                if cmd == 'click':
                    ipc('SEND_MOUSE\t0\t0\t1'); time.sleep(0.15); ipc('SEND_MOUSE\t0\t0\t0')
                print(f'{cmd} {arg}')
                time.sleep(0.2)
            elif cmd == 'type':               # type TEXT (US keymap)
                for ch in arg:
                    code, sh = RAWKEY[ch.lower()] if ch.lower() in RAWKEY else (None, 0)
                    if code is None:
                        print(f'type: no key for {ch!r}'); continue
                    if ch.isupper() or ch in SHIFTED:
                        sh = 1
                    if sh: ipc('SEND_KEY\t96\t1')
                    ipc(f'SEND_KEY\t{code}\t1'); time.sleep(0.05); ipc(f'SEND_KEY\t{code}\t0')
                    if sh: ipc('SEND_KEY\t96\t0')
                    time.sleep(0.08)
                print(f'type {arg!r}')
            elif cmd == 'waitfile':           # waitfile PATH TEXT TIMEOUT: wait until the file contains TEXT
                path, text, tmo = arg.rsplit(' ', 2)[0], arg.rsplit(' ', 2)[1], float(arg.rsplit(' ', 2)[2])
                path = os.path.join(hd, path)
                tw = time.monotonic()
                while time.monotonic() - tw < tmo and proc.poll() is None:
                    if os.path.exists(path) and text in open(path, errors='replace').read():
                        break
                    time.sleep(0.5)
                print(f'waitfile {path} {text!r}: {time.monotonic() - tw:.1f}s')
            elif cmd == 'shot':
                print(f'shot {arg}: {ipc("SCREENSHOT\t" + os.path.abspath(arg))}')
            elif cmd == 'xshot':              # xshot FILE: the private Xvfb's screen (IPC shots of an RTG screen can come out black)
                if xvfb:
                    r = subprocess.run(['import', '-display', env['DISPLAY'], '-window', 'root', os.path.abspath(arg)], capture_output=True)
                    print(f'xshot {arg}: {"OK" if r.returncode == 0 else r.stderr.decode(errors="replace").strip()}')
                else:
                    print('xshot: no Xvfb (use --xvfb)')
            elif cmd == 'ipc':
                print(f'ipc {arg}: {ipc(arg.replace(chr(92) + "t", chr(9)))}')
    while time.monotonic() - t0 < a.timeout and proc.poll() is None:
        if os.path.exists(result) and 'DONE' in open(result, errors='replace').read():
            done = True
            break
        if a.shot and a.shot_delay and time.monotonic() - t0 >= a.shot_delay:
            break
        time.sleep(0.5)
    elapsed = time.monotonic() - t0
    for c in a.ipc:
        print(f'ipc {c!r}: {ipc(c.replace("\\t", "\t"))}')
    if a.shot:
        r = ipc(f'SCREENSHOT\t{os.path.abspath(a.shot)}')
        print(f'screenshot: {r}')
    if proc.poll() is None:
        ipc('QUIT')
        try:
            proc.wait(5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
    if xvfb:
        xvfb.terminate()
        try:
            xvfb.wait(5)
        except subprocess.TimeoutExpired:
            xvfb.kill()
    with open(os.path.join(hd, 'amiberry.log'), 'w') as f:
        f.write(''.join(out))
    keep = os.environ.get('ILA_AUDIO_OUT')                # ILA_SOUND=exact: keep what the emulated Amiga played (raw s16 stereo)
    if keep and os.path.exists(os.path.join(work, 'audio.raw')): shutil.copy(os.path.join(work, 'audio.raw'), keep)
    shutil.rmtree(work, ignore_errors=True)
    print(f'amiga_run: {elapsed:.1f}s {"DONE" if done else "NOT DONE"}')
    if os.path.exists(result):
        sys.stdout.write(open(result, errors='replace').read())
    sys.exit(0 if done else 1)


main()
