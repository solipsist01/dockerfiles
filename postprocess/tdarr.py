"""Praat met Tdarr: staat een film in de rij, hoe ver is hij, en voordringen."""
import json
import os
import time
import urllib.request

# Toestanden waarna er niets meer verandert. 'missing' hoort er niet bij: Tdarr haalt het bestand
# aan het eind heel even weg om het nieuwe neer te zetten.
GONE = ('done', 'notneeded', 'error', 'nolib')


class Tdarr:
    def __init__(self, url):
        self.url = url.rstrip('/')
        self._libs, self._libs_at = [], 0

    def call(self, path, data=None):
        body = json.dumps({'data': data}).encode() if data is not None else None
        r = urllib.request.Request(f'{self.url}/api/v2/{path}', data=body, headers={'Content-Type': 'application/json'})
        with urllib.request.urlopen(r, timeout=10) as f:
            raw = f.read()
        try:
            return json.loads(raw)
        except ValueError:
            return None         # Tdarr antwoordt leeg als iets niet bestaat

    def db(self, collection, mode, doc=None, obj=None):
        d = {'collection': collection, 'mode': mode}
        if doc is not None:
            d['docID'] = doc
        if obj is not None:
            d['obj'] = obj
        return self.call('cruddb', d)

    def libraries(self):
        if time.time() - self._libs_at > 60:
            self._libs = self.db('LibrarySettingsJSONDB', 'getAll') or []
            self._libs_at = time.time()
        return self._libs

    def library_for(self, path):
        best = None
        for lib in self.libraries():
            folder = (lib.get('folder') or '').rstrip('/')
            if folder and path.startswith(folder + '/') and lib.get('processLibrary') \
                    and (best is None or len(folder) > len(best['folder'].rstrip('/'))):
                best = lib
        return best

    def workers(self):
        """bestand -> voortgang van alles waar Tdarr nu mee bezig is."""
        out = {}
        for node in (self.call('get-nodes') or {}).values():
            for w in (node.get('workers') or {}).values():
                if w.get('file'):
                    out[w['file']] = {'pct': w.get('percentage') or 0, 'eta': w.get('ETA') or '', 'fps': w.get('fps') or 0}
        return out

    def status(self, path, workers):
        lib = self.library_for(path)
        if not lib:
            return {'state': 'nolib'}
        base = {'library': lib.get('name', ''), 'db': lib['_id']}
        if path in workers:
            return dict(base, state='busy', **workers[path])
        if not os.path.exists(path):
            return dict(base, state='missing')
        rec = self.db('FileJSONDB', 'getById', path)
        if not rec or not rec.get('_id'):
            return dict(base, state='unseen')
        base['bumped'] = rec.get('bumped') not in (False, None, -1)
        seen = (rec.get('statSync') or {}).get('mtimeMs')
        if seen and abs(seen / 1000 - os.path.getmtime(path)) > 2:
            return dict(base, state='unseen', stale=True)      # gegevens van een vorig bestand met deze naam
        what = rec.get('TranscodeDecisionMaker')
        if what == 'Hold':
            return dict(base, state='hold', until=(rec.get('holdUntil') or 0) / 1000)
        if what == 'Queued':
            return dict(base, state='queued')
        if what == 'Transcode success':
            return dict(base, state='done', old=rec.get('oldSize') or 0, new=rec.get('newSize') or 0)
        if what == 'Not required':
            return dict(base, state='notneeded')
        if what in ('Transcode error', 'Transcode cancelled'):
            return dict(base, state='error')
        return dict(base, state='unseen')

    def scan(self, path, status):
        if status.get('stale'):
            self.call('rescan-file', {'_id': path, 'DB': status['db']})
        else:
            self.call('scan-files', {'scanConfig': {'dbID': status['db'], 'arrayOrPath': [path], 'mode': 'scanFolderWatcher'}})

    def force(self, path):
        """Wachttijd weg, in de rij, en vooraan: hetzelfde als 'release from hold' + 'bump' in Tdarr zelf."""
        obj = {'TranscodeDecisionMaker': 'Queued', 'holdUntil': 0, 'bumped': int(time.time() * 1000)}
        if (self.db('FileJSONDB', 'getById', path) or {}).get('HealthCheck') == 'Hold':
            obj['HealthCheck'] = 'Queued'
        self.db('FileJSONDB', 'update', path, obj)
