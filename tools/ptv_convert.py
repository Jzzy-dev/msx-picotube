#!/usr/bin/env python3
# PicoTube - tools/ptv_convert.py - video files to PicoTube movies for the
# microSD card: NAME.PTV (pictures and sound, by ptvenc), and with --mp3 also
# NAME.MP3 (the sound alone, for PicoAmp). Put them in /MOVIES on the card; on
# the MSX: F.
#
#   python3 ptv_convert.py film.mp4 [more files] [--out MOVIES] [--mode s8]
#                          [--fps 25] [--bright 0] [--still 0] [--kbps 96] [--wifi 64] [--mp3]
#
# Needs ffmpeg and ffprobe (on the PATH, or --ffmpeg DIR) and ptvenc (next to
# this script: ptvenc.exe on Windows).
#   --mode   s8   SCREEN 8, 256 fixed colours, in a 128 x 106 box (the default)
#            s5   SCREEN 5, 16 colours chosen per scene, 128 x 106
#            s5l  SCREEN 5 in 192 x 144
#   --fps    pictures a second in the file (25; the MSX shows what it can)
#   --bright -2 .. 3: darker / lighter, on top of the automatic contrast
#   --still  0 .. 3: how much a pixel may change before it gets a new colour
#   --start / --length  seconds: only a part (e.g. --start 60 --length 30)
#   --kbps   the sound's MP3 bit rate (96; 128 can crack over the WiFi; 64)
#   --wifi   at most so many KB a second, pictures and sound (64; 48; 0: no limit, the card only)
#   --mp3    also NAME.MP3, the sound on its own
import argparse, json, os, re, shutil, subprocess, sys, time

BOXES = {'s8': (8, 128, 106), 's5': (5, 128, 106), 's5l': (5, 192, 144)}


def fit(sw, sh, bw, bh):
    # as vs_fit (pico/vstream.c): the picture in the box, width a multiple of 4
    if sw <= 0 or sh <= 0:
        return bw & ~3, (bh * 3 // 4) & ~1
    ww, hh = bw, bw * sh // sw
    if hh > bh:
        hh, ww = bh, bh * sw // sh
    return max(16, ww & ~3), max(8, hh & ~1)


def tool(name, where):
    exe = name + ('.exe' if os.name == 'nt' else '')
    for d in [where, os.path.dirname(os.path.abspath(__file__))]:
        if d and os.path.isfile(os.path.join(d, exe)):
            return os.path.join(d, exe)
    found = shutil.which(name)
    if not found:
        sys.exit('%s not found (install it, or say where: --ffmpeg DIR / --ptvenc FILE)' % name)
    return found


def probe(ffprobe, path):
    r = subprocess.run([ffprobe, '-v', 'error', '-show_entries',
                        'stream=codec_type,width,height,sample_aspect_ratio:format=duration',
                        '-of', 'json', path], capture_output=True, text=True)
    if r.returncode:
        sys.exit('ffprobe: %s' % r.stderr.strip())
    j = json.loads(r.stdout)
    v = next((s for s in j.get('streams', []) if s.get('codec_type') == 'video'), None)
    if not v:
        sys.exit('%s: no video' % path)
    audio = any(s.get('codec_type') == 'audio' for s in j.get('streams', []))
    w, h = int(v['width']), int(v['height'])
    sar = v.get('sample_aspect_ratio', '1:1')
    m = re.match(r'(\d+):(\d+)$', sar or '')
    if m and int(m.group(1)) and int(m.group(2)):
        w = w * int(m.group(1)) // int(m.group(2))      # (as it is shown)
    return w, h, float(j.get('format', {}).get('duration', 0) or 0), audio


def safe_name(path):
    base = os.path.splitext(os.path.basename(path))[0]
    base = re.sub(r'[^A-Za-z0-9 ._()\-!&,]', '_', base).strip(' .') or 'movie'
    return base[:60]


def main():
    ap = argparse.ArgumentParser(description='Video files to PicoTube movies (NAME.PTV + NAME.MP3)')
    ap.add_argument('files', nargs='+')
    ap.add_argument('--out', default='MOVIES')
    ap.add_argument('--mode', choices=BOXES, default='s8')
    ap.add_argument('--fps', type=float, default=25)
    ap.add_argument('--bright', type=int, default=0, choices=range(-2, 4))
    ap.add_argument('--still', type=int, default=0, choices=range(0, 4))
    ap.add_argument('--start', type=float, default=0)
    ap.add_argument('--length', type=float, default=0)
    ap.add_argument('--wifi', type=int, default=64, help='at most so many KB a second (64 for the WiFi, 48 a weak one; 0: no limit, the card only)')
    ap.add_argument('--kbps', type=int, default=96, choices=[64, 96, 128])
    ap.add_argument('--mp3', action='store_true', help='also NAME.MP3, the sound on its own')
    ap.add_argument('--ffmpeg', default=None, help='the folder with ffmpeg and ffprobe')
    ap.add_argument('--ptvenc', default=None, help='the ptvenc program')
    a = ap.parse_args()

    ffmpeg, ffprobe = tool('ffmpeg', a.ffmpeg), tool('ffprobe', a.ffmpeg)
    ptvenc = a.ptvenc or tool('ptvenc', None)
    os.makedirs(a.out, exist_ok=True)
    screen, bw, bh = BOXES[a.mode]
    cut = (['-ss', str(a.start)] if a.start else []) + (['-t', str(a.length)] if a.length else [])

    for src in a.files:
        t0 = time.time()
        sw, sh, dur, audio = probe(ffprobe, src)
        if a.start:
            dur = max(0, dur - a.start)
        if a.length:
            dur = min(dur, a.length)
        w, h = fit(sw, sh, bw, bh)
        name = safe_name(src)
        ptv, mp3 = os.path.join(a.out, name + '.PTV'), os.path.join(a.out, name + '.MP3')
        print('%s: %dx%d -> %s %dx%d, %.0f s, %g pictures a second' % (src, sw, sh, a.mode, w, h, dur, a.fps))
        tmp = ptv + '.mp3.tmp'
        if audio:
            # the sound first (no tags), into the movie's 'A' packets
            r = subprocess.run([ffmpeg, '-v', 'error', '-y'] + cut + ['-i', src, '-vn', '-ac', '2', '-ar', '44100',
                                '-c:a', 'libmp3lame', '-b:a', '%dk' % a.kbps, '-id3v2_version', '0',
                                '-write_xing', '0', '-f', 'mp3', tmp])
            if r.returncode:
                sys.exit('%s: the sound did not convert' % src)
        dec = subprocess.Popen([ffmpeg, '-v', 'error'] + cut + ['-i', src, '-an', '-vf',
                                'fps=%g,scale=%d:%d:flags=area,format=rgb24' % (a.fps, w, h),
                                '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], stdout=subprocess.PIPE)
        enc = subprocess.run([ptvenc, '-o', ptv, '-s', str(screen), '-w', str(w), '-h', str(h),
                              '-bw', str(bw), '-bh', str(bh), '-fps', '%g' % a.fps, '-t', name,
                              '-T', str(int(dur * 1000)), '-b', str(a.bright), '-still', str(a.still)]
                             + (['-a', tmp] if audio else []) + (['-r', str(a.wifi)] if a.wifi > 0 else []), stdin=dec.stdout)
        dec.stdout.close()
        dec.wait()
        if enc.returncode or dec.returncode:
            sys.exit('%s: the pictures did not convert' % src)
        if audio and a.mp3:
            os.replace(tmp, mp3)
        else:
            if os.path.exists(tmp):
                os.remove(tmp)
            if os.path.exists(mp3):
                os.remove(mp3)        # (an older one: the movie has its sound now)
        print('  %s (%d KB%s)%s in %.0f s' % (ptv, os.path.getsize(ptv) // 1024, ', with its sound' if audio else ', no sound',
              ' + %s (%d KB)' % (mp3, os.path.getsize(mp3) // 1024) if audio and a.mp3 else '', time.time() - t0))


if __name__ == '__main__':
    main()
