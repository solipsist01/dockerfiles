"""Postprocess: films nakijken, opschonen, verplaatsen en doorgeven aan Tdarr."""
import json
import logging
import os
import shutil
import threading
import time
import uuid
from concurrent.futures import ThreadPoolExecutor

from flask import Flask, jsonify, render_template, request

import media
from media import Cancelled, CrossDevice, JobError
from tdarr import GONE, Tdarr

DATA = os.environ.get('POSTPROCESS_DATA', '/data')
ROOTS = [os.path.realpath(r) for r in os.environ.get('POSTPROCESS_ROOTS', '/media').split(':') if r]
MIN_AGE = float(os.environ.get('POSTPROCESS_MIN_AGE', '30'))
KEEP_JOBS = 200
log = logging.getLogger('postprocess')
log.setLevel(logging.INFO)
if not log.handlers:
    log.addHandler(logging.StreamHandler())

DEFAULT_CONFIG = {
    'sources': [{'name': 'HD Unsorted', 'path': '/media/HD Unsorted'}],
    'dests': [{'name': 'HD Movies', 'path': '/media/HD Movies'},
              {'name': 'Nederlands', 'path': '/media/Nederlands'},
              {'name': 'Tekenfilms', 'path': '/media/Tekenfilms'}],
    'cleanup': False,
}


def allowed(path):
    p = os.path.realpath(path)
    return any(p == r or p.startswith(r + '/') for r in ROOTS)


def save_json(name, obj):
    tmp = os.path.join(DATA, name + '.tmp')
    with open(tmp, 'w') as f:
        json.dump(obj, f, ensure_ascii=False, indent=1)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, os.path.join(DATA, name))


def load_json(name, default):
    path = os.path.join(DATA, name)
    if not os.path.exists(path):
        return default
    try:
        with open(path) as f:
            return json.load(f)
    except ValueError:
        os.replace(path, path + '.kapot')
        log.error('%s was onleesbaar en is opzij gezet', path)
        return default


class Engine:
    def __init__(self):
        os.makedirs(DATA, exist_ok=True)
        self.lock = threading.RLock()
        self.wake = threading.Condition(self.lock)
        self.config = load_json('config.json', DEFAULT_CONFIG)
        self.jobs = load_json('jobs.json', [])          # oud -> nieuw
        self.probes = load_json('probe.json', {})
        self.probing = set()
        self.pool = ThreadPoolExecutor(2)
        self.proc = None
        self.tdarr = Tdarr(os.environ.get('TDARR_URL', 'http://tdarr:8265'))
        self.tdarr_error = None
        self.tdarr_kick = threading.Event()
        self.scanned = {}
        for j in self.jobs:
            if j['state'] in ('running', 'queued'):
                if j['state'] == 'running':
                    self.drop_tmp(j)
                    j['state'], j['error'] = 'error', 'Onderbroken door een herstart. Probeer het opnieuw.'
        threading.Thread(target=self.work_loop, daemon=True).start()
        threading.Thread(target=self.tdarr_loop, daemon=True).start()

    # ---- films -------------------------------------------------------------

    def films(self):
        out, seen = [], set()
        busy = {j['path']: j['id'] for j in self.jobs if j['state'] in ('queued', 'running')}
        live = set()
        for src in self.config['sources']:
            group = {'name': src['name'], 'path': src['path'], 'exists': os.path.isdir(src['path']), 'films': []}
            for folder, dirs, names in os.walk(src['path']):
                dirs[:] = sorted(d for d in dirs if not d.startswith('.'))
                for n in sorted(names, key=str.lower):
                    p = os.path.join(folder, n)
                    if n.startswith('.') or not n.lower().endswith(media.VIDEO_EXT) or p in seen:
                        continue
                    seen.add(p)
                    try:
                        st = os.stat(p)
                    except OSError:
                        continue
                    key = f'{st.st_size}:{st.st_mtime_ns}'
                    live.add(p)
                    srt = media.find_sidecar(p)
                    group['films'].append({
                        'path': p, 'name': n, 'folder': os.path.relpath(folder, src['path']) if folder != src['path'] else '',
                        'size': st.st_size, 'mtime': st.st_mtime, 'writing': time.time() - st.st_mtime < MIN_AGE,
                        'srt': os.path.basename(srt) if srt else None, 'job': busy.get(p), 'info': self.info(p, key)})
            out.append(group)
        with self.lock:
            for p in [p for p in self.probes if p not in live]:
                del self.probes[p]
        return out

    def info(self, path, key):
        with self.lock:
            hit = self.probes.get(path)
            if hit and hit['key'] == key:
                return hit['info']
            if path in self.probing:
                return None
            self.probing.add(path)
        self.pool.submit(self.do_probe, path, key)
        return None

    def do_probe(self, path, key):
        try:
            info = media.probe(path)
        except JobError as e:
            info = {'error': str(e), 'tracks': []}
        except Exception as e:
            info = {'error': f'Uitlezen mislukt: {e}', 'tracks': []}
        with self.lock:
            self.probes[path] = {'key': key, 'info': info}
            self.probing.discard(path)
            if not self.probing:
                save_json('probe.json', self.probes)

    # ---- opdrachten ----------------------------------------------------------

    def is_film(self, path):
        real = os.path.realpath(path)
        return allowed(path) and os.path.isfile(real) and real.lower().endswith(media.VIDEO_EXT) and any(
            real.startswith(os.path.realpath(s['path']) + '/') for s in self.config['sources'])

    def dest(self, path):
        for d in self.config['dests']:
            if d['path'] == path:
                if not os.path.isdir(path) or not allowed(path):
                    raise JobError(f'De map {path} bestaat niet')
                return d
        raise JobError('Kies eerst een bestemming')

    def target(self, path, dest, action):
        name = os.path.basename(path)
        if action == 'process':
            name = os.path.splitext(name)[0] + '.mkv'
        return os.path.join(dest, name)

    def check(self, path, dest, action):
        self.dest(dest)
        t = self.target(path, dest, action)
        same = os.path.exists(t) and os.path.samefile(t, path)
        exists = os.path.exists(t) and not same
        try:
            lib = self.tdarr.library_for(t)
            lib = {'name': lib.get('name'), 'hold': lib.get('holdFor') if lib.get('holdNewFiles') else 0} if lib else None
        except Exception:
            lib = False
        return {'target': t, 'exists': exists, 'same': same, 'exists_size': os.path.getsize(t) if exists else 0, 'library': lib}

    def add(self, d):
        path, action = d.get('path') or '', d.get('action')
        if action not in ('process', 'move') or not self.is_film(path):
            raise JobError('Deze film staat er niet meer')
        dest = self.dest(d.get('dest'))
        if media.age(path) < MIN_AGE:
            raise JobError('Dit bestand wordt nog geschreven. Probeer het over een halve minuut opnieuw.')
        c = self.check(path, dest['path'], action)
        if c['same'] and action == 'move':
            raise JobError('Deze film staat al in die map')
        if c['exists'] and not d.get('overwrite'):
            raise JobError('Op de bestemming staat al een bestand met deze naam')
        drop = d.get('drop')
        if drop is not None and not (isinstance(drop, list) and all(isinstance(x, int) for x in drop)):
            raise JobError('Ongeldige sporenkeuze')
        with self.lock:
            for j in self.jobs:
                if j['state'] in ('queued', 'running') and (j['path'] == path or j['target'] == c['target']):
                    raise JobError('Deze film staat al in de rij')
            job = {'id': uuid.uuid4().hex[:12], 'path': path, 'name': os.path.basename(path), 'action': action,
                   'dest': dest['path'], 'dest_name': dest['name'], 'target': c['target'], 'overwrite': bool(d.get('overwrite')),
                   'drop': drop, 'srt': bool(d.get('srt', True)), 'force': bool(d.get('force')), 'state': 'queued',
                   'phase': '', 'done': 0, 'total': os.path.getsize(path), 'eta': None, 'speed': 0, 'created': time.time(),
                   'started': None, 'finished': None, 'error': None, 'notes': [], 'tdarr': None, 'cancel': False}
            self.jobs.append(job)
            old = [j for j in self.jobs if j['state'] not in ('queued', 'running')]
            for j in old[:max(0, len(self.jobs) - KEEP_JOBS)]:
                self.jobs.remove(j)
            self.save_jobs()
            self.wake.notify_all()
        return job

    def save_jobs(self):
        with self.lock:
            save_json('jobs.json', self.jobs)

    def get(self, jid):
        for j in self.jobs:
            if j['id'] == jid:
                return j
        raise JobError('Deze opdracht bestaat niet meer')

    def cancel(self, jid):
        with self.lock:
            j = self.get(jid)
            if j['state'] == 'queued':
                j['state'], j['finished'] = 'cancelled', time.time()
            elif j['state'] == 'running':
                j['cancel'] = True
                if self.proc:
                    self.proc.terminate()
            self.save_jobs()

    def remove(self, jid):
        with self.lock:
            j = self.get(jid)
            if j['state'] in ('queued', 'running'):
                raise JobError('Annuleer de opdracht eerst')
            self.jobs.remove(j)
            self.save_jobs()

    def tmp_path(self, job):
        return os.path.join(job['dest'], f".postprocess-{job['id']}.part")

    def drop_tmp(self, job):
        tmp = self.tmp_path(job)
        if media.TMP_RE.match(os.path.basename(tmp)):
            media.unlink_quiet(tmp)

    def work_loop(self):
        while True:
            with self.lock:
                job = next((j for j in self.jobs if j['state'] == 'queued'), None)
                if not job:
                    self.wake.wait(60)
                    continue
                job['state'], job['started'] = 'running', time.time()
                self.save_jobs()
            try:
                self.run(job)
                job['state'] = 'done'
            except Cancelled:
                job['state'] = 'cancelled'
            except JobError as e:
                job['state'], job['error'] = 'error', str(e)
            except Exception as e:
                log.exception('opdracht %s', job['id'])
                job['state'], job['error'] = 'error', f'Onverwachte fout: {e}'
            if job['state'] != 'done':
                self.drop_tmp(job)
            job['finished'], job['eta'], job['phase'] = time.time(), None, ''
            log.info('%s %s -> %s: %s %s', job['action'], job['path'], job['target'], job['state'], job['error'] or '')
            self.save_jobs()
            self.tdarr_kick.set()

    def run(self, job):
        src, target, tmp = job['path'], job['target'], self.tmp_path(job)
        if not os.path.isfile(src):
            raise JobError('Het bronbestand is verdwenen')
        in_place = os.path.exists(target) and os.path.samefile(src, target)
        overwrite = job['overwrite'] or in_place
        if os.path.exists(target) and not overwrite:
            raise JobError('Op de bestemming staat al een bestand met deze naam')
        cancelled = lambda: bool(job.get('cancel'))
        begin = [time.time()]

        def progress(done, total):
            spent = time.time() - begin[0]
            job['done'], job['total'] = int(done), total
            if spent > 1 and done > 0:
                job['speed'] = done / spent
                job['eta'] = (total - done) / job['speed']

        def phase(name):
            job['phase'], job['eta'], begin[0] = name, None, time.time()

        def set_proc(p):
            self.proc = p
            if p and cancelled():
                p.terminate()

        def space():
            free, need = shutil.disk_usage(job['dest']).free, os.path.getsize(src)
            if free < need + 1024 ** 3:
                raise JobError(f'Te weinig ruimte: {need / 1e9:.1f} GB nodig en {free / 1e9:.1f} GB vrij')

        srt = media.find_sidecar(src)
        if job['action'] == 'process':
            phase('lezen')
            info = media.probe(src)
            subs = {t['id'] for t in info['tracks'] if t['type'] == 'subtitles'}
            images = {t['id'] for t in info['tracks'] if t['image']}
            drop = images if job['drop'] is None else set(job['drop']) & subs
            add = srt if job['srt'] else None
            if drop or add or not src.lower().endswith('.mkv'):
                space()
                phase('muxen')
                warns = media.mux(src, tmp, info, drop, add, progress, cancelled, set_proc)
                phase('controleren')
                media.verify(src, tmp, info, len(info['tracks']) - len(drop) + bool(add))
                media.fsync(tmp)
                media.copy_owner(src, tmp)
                if cancelled():
                    raise Cancelled()
                media.place(tmp, target, overwrite)
                if not in_place:
                    os.unlink(src)
                if drop:
                    job['notes'].append(f"{len(drop)} ondertitel{'s' if len(drop) != 1 else ''} verwijderd")
                if add:
                    job['notes'].append('Nederlandse ondertitel toegevoegd')
                if not src.lower().endswith('.mkv'):
                    job['notes'].append('Omgezet naar mkv')
                job['notes'] += ['Waarschuwing van mkvmerge: ' + w for w in warns[:3]]
                self.cleanup(src, add)
                return
            job['notes'].append('Er hoefde niets aan te gebeuren, alleen verplaatst')
            if in_place:
                return
        phase('verplaatsen')
        try:
            media.place(src, target, overwrite)
        except CrossDevice:
            space()
            phase('kopiëren')
            media.copy(src, tmp, progress, cancelled)
            media.copy_owner(src, tmp)
            media.place(tmp, target, overwrite)
            os.unlink(src)
        job['done'] = job['total']
        if srt:
            self.move_sidecar(job, srt, target)
        self.cleanup(src, None)

    def move_sidecar(self, job, srt, target):
        """Bij verplaatsen gaat een losse .nl.srt mee, anders raakt de film hem kwijt."""
        base = os.path.splitext(os.path.basename(job['path']))[0]
        new = os.path.splitext(target)[0] + os.path.basename(srt)[len(base):]
        try:
            if os.path.exists(new):
                raise JobError('bestaat al')
            try:
                media.place(srt, new, False)
            except CrossDevice:
                shutil.copy2(srt, new)
                os.unlink(srt)
            job['notes'].append('Losse .nl.srt is meeverhuisd')
        except Exception as e:
            job['notes'].append(f'De losse ondertitel is blijven staan ({e})')

    def cleanup(self, src, used_srt):
        """Alleen als het aan staat: de verwerkte .nl.srt weg, en de map als die nu echt leeg is."""
        if not self.config.get('cleanup'):
            return
        if used_srt:
            media.unlink_quiet(used_srt)
        folder = os.path.realpath(os.path.dirname(src))
        keep = {os.path.realpath(d['path']) for d in self.config['sources'] + self.config['dests']} | set(ROOTS)
        while folder not in keep and allowed(folder):
            try:
                os.rmdir(folder)        # lukt alleen bij een lege map
            except OSError:
                return
            folder = os.path.dirname(folder)

    # ---- tdarr -----------------------------------------------------------------

    def tdarr_loop(self):
        while True:
            self.tdarr_kick.wait(5)
            self.tdarr_kick.clear()
            try:
                self.tdarr_tick()
                self.tdarr_error = None
            except Exception as e:
                self.tdarr_error = f'Tdarr is niet bereikbaar ({e})'

    def tdarr_tick(self):
        now = time.time()
        todo = [j for j in list(self.jobs) if j['state'] == 'done' and now - j['finished'] < 14 * 86400
                and (j['force'] or not j['tdarr'] or j['tdarr']['state'] not in GONE)]
        if not todo:
            return
        workers, changed = self.tdarr.workers(), False
        for j in todo:
            path = j['target']
            s = self.tdarr.status(path, workers)
            if j['force']:
                if s['state'] in ('busy', 'nolib', 'missing', 'done', 'notneeded'):
                    j['force'], changed = False, True
                elif s['state'] == 'unseen':
                    # Nog niet opgemerkt door Tdarr: vraag erom en kom terug.
                    if now - self.scanned.get(path, 0) > 60:
                        self.scanned[path] = now
                        self.tdarr.scan(path, s)
                else:
                    self.tdarr.force(path)
                    s = self.tdarr.status(path, workers)
                    if s['state'] == 'queued' and s.get('bumped'):
                        j['force'], changed = False, True
            if s != j['tdarr']:
                changed = changed or not j['tdarr'] or s['state'] != j['tdarr']['state']
                j['tdarr'] = s
        if changed:
            self.save_jobs()

    def force(self, jid):
        with self.lock:
            j = self.get(jid)
            if j['state'] != 'done':
                raise JobError('Deze film is nog niet klaar')
            j['force'] = True
            self.scanned.pop(j['target'], None)
            self.save_jobs()
        self.tdarr_kick.set()

    # ---- instellingen ------------------------------------------------------------

    def set_config(self, d):
        new = {'cleanup': bool(d.get('cleanup'))}
        for kind in ('sources', 'dests'):
            rows, seen = [], set()
            for r in d.get(kind) or []:
                path = os.path.normpath(str(r.get('path') or '').strip())
                if not os.path.isabs(path) or not allowed(path):
                    raise JobError(f"{path} ligt niet onder {' of '.join(ROOTS)}")
                if not os.path.isdir(path):
                    raise JobError(f'De map {path} bestaat niet')
                if path in seen:
                    continue
                seen.add(path)
                rows.append({'name': (str(r.get('name') or '').strip() or os.path.basename(path))[:60], 'path': path})
            new[kind] = rows
        with self.lock:
            self.config = new
            save_json('config.json', new)

    def browse(self, path):
        path = os.path.normpath(path or ROOTS[0])
        if not allowed(path) or not os.path.isdir(path):
            raise JobError('Deze map bestaat niet')
        dirs = sorted((e.name for e in os.scandir(path) if e.is_dir() and not e.name.startswith('.')), key=str.lower)
        parent = os.path.dirname(path)
        return {'path': path, 'parent': parent if allowed(parent) else None, 'dirs': dirs}


def create_app():
    app = Flask(__name__)
    app.json.sort_keys = False
    engine = app.engine = Engine()

    @app.before_request
    def only_json():
        # Een andere website kan geen JSON-verzoek namens jou sturen, een formulier wel.
        if request.method != 'GET' and not request.is_json:
            return jsonify(error='Alleen JSON'), 415

    @app.errorhandler(JobError)
    def job_error(e):
        return jsonify(error=str(e)), 400

    @app.after_request
    def headers(r):
        r.headers['X-Frame-Options'] = 'DENY'
        r.headers['X-Content-Type-Options'] = 'nosniff'
        r.headers['Cache-Control'] = 'no-cache'
        return r

    @app.get('/')
    def index():
        v = int(max(os.path.getmtime(os.path.join(app.static_folder, f)) for f in ('app.js', 'style.css')))
        return render_template('index.html', v=v)

    @app.get('/healthz')
    def healthz():
        return 'ok'

    @app.get('/api/state')
    def state():
        with engine.lock:
            jobs = [dict(j) for j in reversed(engine.jobs)]
        return jsonify(now=time.time(), config=engine.config, jobs=jobs, tdarr_error=engine.tdarr_error)

    @app.get('/api/films')
    def films():
        return jsonify(engine.films())

    @app.get('/api/check')
    def check():
        a = request.args
        if a.get('action') not in ('process', 'move') or not engine.is_film(a.get('path', '')):
            raise JobError('Deze film staat er niet meer')
        return jsonify(engine.check(a['path'], a.get('dest'), a['action']))

    @app.post('/api/jobs')
    def add():
        return jsonify(engine.add(request.get_json()))

    @app.post('/api/jobs/<jid>/<what>')
    def act(jid, what):
        fn = {'cancel': engine.cancel, 'force': engine.force, 'remove': engine.remove}.get(what)
        if not fn:
            return jsonify(error='Onbekend'), 404
        fn(jid)
        return jsonify(ok=True)

    @app.post('/api/config')
    def config():
        engine.set_config(request.get_json())
        return jsonify(engine.config)

    @app.get('/api/browse')
    def browse():
        return jsonify(engine.browse(request.args.get('path')))

    return app
