"""Alles wat met de bestanden zelf te maken heeft: uitlezen, muxen, controleren, verplaatsen."""
import errno
import json
import os
import re
import subprocess
import threading
import time

VIDEO_EXT = ('.mkv', '.mp4', '.m4v')
SIDECARS = ('.nl.srt', '.nld.srt', '.dut.srt')
TMP_RE = re.compile(r'^\.postprocess-[0-9a-f]+\.part$')
COPY_BLOCK = 8 * 1024 * 1024
ENV = dict(os.environ, LANG='C.UTF-8', LC_ALL='C.UTF-8')


class JobError(Exception):
    """Een fout die we letterlijk aan de gebruiker laten zien."""


class Cancelled(Exception):
    pass


class CrossDevice(Exception):
    pass


def is_dutch(track):
    if (track['lang'] or '').lower() in ('dut', 'nld') or (track['ietf'] or '').lower().split('-')[0] == 'nl':
        return True
    name = (track['name'] or '').lower()
    return track['lang'] in ('', 'und') and any(w in name for w in ('nederlands', 'dutch'))


def is_image_sub(codec):
    c = codec.lower()
    return 'vobsub' in c or 'pgs' in c


def probe(path):
    """Leest de sporen uit met mkvmerge -J."""
    p = subprocess.run(['mkvmerge', '-J', path], capture_output=True, text=True, errors='replace', timeout=120, env=ENV)
    try:
        d = json.loads(p.stdout)
    except ValueError:
        raise JobError('mkvmerge kan dit bestand niet lezen')
    c = d.get('container', {})
    if not c.get('recognized') or not c.get('supported'):
        errs = d.get('errors') or []
        raise JobError(errs[0] if errs else 'Dit is geen (geldig) videobestand')
    out = {'container': c.get('type', ''), 'duration': (c.get('properties', {}).get('duration') or 0) / 1e9, 'tracks': []}
    for t in d.get('tracks', []):
        q = t.get('properties', {})
        tr = {'id': t['id'], 'type': t['type'], 'codec': t.get('codec', ''), 'lang': q.get('language') or '',
              'ietf': q.get('language_ietf') or '', 'name': q.get('track_name') or '',
              'forced': bool(q.get('forced_track')), 'default': bool(q.get('default_track')),
              'dims': q.get('pixel_dimensions') or '', 'channels': q.get('audio_channels') or 0}
        tr['image'] = tr['type'] == 'subtitles' and is_image_sub(tr['codec'])
        tr['dutch'] = is_dutch(tr)
        out['tracks'].append(tr)
    return out


def find_sidecar(path):
    """<film>.nl.srt naast de film, hoofdletters maken niet uit."""
    folder, name = os.path.split(path)
    base = os.path.splitext(name)[0].lower()
    try:
        names = {n.lower(): n for n in os.listdir(folder)}
    except OSError:
        return None
    for s in SIDECARS:
        if base + s in names:
            return os.path.join(folder, names[base + s])
    return None


def srt_charset(path):
    with open(path, 'rb') as f:
        raw = f.read()
    if raw[:2] in (b'\xff\xfe', b'\xfe\xff'):
        return None         # UTF-16 met BOM herkent mkvmerge zelf
    try:
        raw.decode('utf-8')
        return None
    except UnicodeDecodeError:
        return 'WINDOWS-1252'


def mux_command(src, out, info, drop, srt):
    cmd = ['mkvmerge', '--gui-mode', '--ui-language', 'en_US', '-o', out]
    if drop:
        keep = [str(t['id']) for t in info['tracks'] if t['type'] == 'subtitles' and t['id'] not in drop]
        cmd += ['-s', ','.join(keep)] if keep else ['-S']
    cmd.append(src)
    if srt:
        cs = srt_charset(srt)
        if cs:
            cmd += ['--sub-charset', '0:' + cs]
        cmd += ['--language', '0:dut', '--track-name', '0:Nederlands', srt]
    return cmd


def mux(src, out, info, drop, srt, on_progress, cancelled, set_proc):
    """Muxt naar `out`. Geeft de waarschuwingen terug; een echte fout wordt een JobError."""
    total = os.path.getsize(src)
    p = subprocess.Popen(mux_command(src, out, info, drop, srt), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, errors='replace', env=ENV)
    set_proc(p)
    warnings, errors, last = [], [], ''
    pct, ended = [0], threading.Event()

    def measure():
        # mkvmerge meldt zich maar af en toe; het groeiende bestand is preciezer. De fsync houdt
        # het eerlijk: anders zit alles nog in het geheugen en volgt er aan het eind een lange wacht.
        while not ended.wait(0.5):
            try:
                fsync(out)
                done = os.path.getsize(out)
            except OSError:
                done = 0
            if not ended.is_set():
                on_progress(min(max(done, pct[0] / 100 * total), total * 0.995), total)

    meter = threading.Thread(target=measure, daemon=True)
    meter.start()
    try:
        for line in p.stdout:
            line = line.strip()
            m = re.match(r'#GUI#progress (\d+)%', line)
            if m:
                pct[0] = int(m[1])
            elif line.startswith('#GUI#warning'):
                warnings.append(line[12:].strip())
            elif line.startswith('#GUI#error'):
                errors.append(line[10:].strip())
            elif line and not line.startswith('#GUI#'):
                last = line
        code = p.wait()
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
        ended.set()
        meter.join()
        set_proc(None)
    if cancelled():
        raise Cancelled()
    if code not in (0, 1) or errors:
        raise JobError('mkvmerge: ' + (errors[0] if errors else last or f'gestopt met code {code}'))
    return warnings


def verify(src, out, info, expected_tracks):
    """Pas als dit goed is mag het origineel weg."""
    new = probe(out)
    if len(new['tracks']) != expected_tracks:
        raise JobError(f"Controle mislukt: {len(new['tracks'])} sporen in plaats van {expected_tracks}. Het origineel staat er nog.")
    a, b = info['duration'], new['duration']
    if a and b < a - max(30, a * 0.01):
        raise JobError(f'Controle mislukt: het nieuwe bestand duurt {b:.0f} s in plaats van {a:.0f} s. Het origineel staat er nog.')
    if os.path.getsize(out) < 0.8 * os.path.getsize(src):
        raise JobError('Controle mislukt: het nieuwe bestand is veel kleiner dan het origineel. Het origineel staat er nog.')


def fsync(path):
    fd = os.open(path, os.O_RDONLY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def copy_owner(src, dst):
    st = os.stat(src)
    try:
        os.chmod(dst, st.st_mode & 0o777)
        os.chown(dst, st.st_uid, st.st_gid)
    except OSError:
        pass


def place(src, final, overwrite):
    """Zet src op zijn plek zonder ooit stilletjes iets te overschrijven."""
    try:
        if overwrite:
            os.replace(src, final)
            return
        try:
            os.link(src, final)     # faalt als er al iets staat, ook als dat net pas is gebeurd
        except OSError as e:
            if e.errno in (errno.EXDEV, errno.EEXIST):
                raise
            if os.path.lexists(final):
                raise FileExistsError(errno.EEXIST, 'bestaat al')
            os.rename(src, final)   # bestandssysteem zonder hardlinks
            return
        os.unlink(src)
    except FileExistsError:
        raise JobError('Op de bestemming staat al een bestand met deze naam')
    except OSError as e:
        if e.errno == errno.EXDEV:
            raise CrossDevice()
        raise


def copy(src, out, on_progress, cancelled):
    total, done = os.path.getsize(src), 0
    with open(src, 'rb') as a, open(out, 'wb') as b:
        while chunk := a.read(COPY_BLOCK):
            if cancelled():
                raise Cancelled()
            b.write(chunk)
            done += len(chunk)
            if done % (32 * COPY_BLOCK) == 0:
                b.flush()
                os.fsync(b.fileno())
            on_progress(done, total)
        b.flush()
        os.fsync(b.fileno())
    if os.path.getsize(out) != total or os.path.getsize(src) != total:
        raise JobError('De kopie is niet even groot als het origineel. Het origineel staat er nog.')
    st = os.stat(src)
    os.utime(out, ns=(st.st_atime_ns, st.st_mtime_ns))


def unlink_quiet(path):
    try:
        os.unlink(path)
    except OSError:
        pass


def age(path):
    return time.time() - os.path.getmtime(path)
