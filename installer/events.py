"""Progress events: one JSON object per line on stdout for the window and tests, the same in English to a log file.

Every event has "type" and "t" (seconds since the start). Types:

    start     release, mode (install, resume, update), dest, log, steps (the step ids in order)
    step      step, state: started | done (seconds) | skipped (reason: current, not_needed)
    progress  step, phase, and done/total/unit (bytes, chunks, objects, shaders) when the amount is known
    space     dest, need, free (bytes on the install disk; with the temp folder on the same disk need includes it),
              temp, temp_need, temp_free, same_disk
    warning   id, params, message
    error     id, params, message, step (absent outside a step)
    end       result: ok | failed | cancelled, seconds

Ids name a step ("step.<id>"), a phase ("phase.<step>.<phase>") or a message ("<id>"), and installer/text/en.json
holds their English text with {param} placeholders. The log renders events with it, and warnings and errors also carry
it as "message", for a launcher that shows the setup's own words. The setup window translates the id instead.

With SPR_PLAIN_PROGRESS=1 in the environment (recomplauncher.json's prepare.env sets it) each step and progress event
is followed by a plain line "progress <0..1> <step's English name>". Launchers that read no JSON, Infinity Launcher up
to 0.4.7 among them, move their bar with it. The fraction weighs each step by how long it takes (Reporter.weights) and
never goes back. The window and the tests skip lines that are not JSON.
"""
import json
import os
import sys
import threading
import time
from pathlib import Path

CATALOG = Path(__file__).resolve().parent / 'text' / 'en.json'
PROGRESS_EVERY = 0.5   # seconds between two progress events of one phase


def load_catalog(path=CATALOG):
    return json.loads(path.read_text(encoding='utf-8'))


GAME_EXE = 'totk.exe' if os.name == 'nt' else 'totk'   # {game_exe} in the catalogs


def render(catalog, id, params=None):
    """The English text of id, or the id itself when the catalog lacks it."""
    text = catalog.get(id, id)
    try:
        return text.format(**{'game_exe': GAME_EXE, **(params or {})})
    except (KeyError, IndexError, ValueError):
        return f'{text} {params}'


class Reporter:
    def __init__(self, out=None, log_path=None):
        self.out = out or sys.stdout
        self.t0 = time.monotonic()
        self.catalog = load_catalog()
        self.lock = threading.Lock()
        self.log_file = None
        self.last_progress = {}
        if log_path:
            Path(log_path).parent.mkdir(parents=True, exist_ok=True)
            self.log_file = open(log_path, 'a', encoding='utf-8', buffering=1)
        self.log_path = log_path
        self.plain = os.environ.get('SPR_PLAIN_PROGRESS') == '1'
        self.weights = {}                # step id -> its share of the run; a step not named weighs 1
        self.run_steps = []              # the steps that run, from the start and plan events
        self.finished = set()
        self.fraction = 0.0              # the last fraction a plain line gave

    def elapsed(self):
        return time.monotonic() - self.t0

    def log(self, text):
        """A line for the log file only."""
        if self.log_file:
            with self.lock:
                self.log_file.write(f'[{self.elapsed():8.1f}] {text}\n')

    def emit(self, type, **fields):
        event = {'type': type, 't': round(self.elapsed(), 2), **fields}
        with self.lock:
            self.out.write(json.dumps(event, ensure_ascii=False) + '\n')
            line = self.plain_line(event) if self.plain else None
            if line:
                self.out.write(line + '\n')
            self.out.flush()
        self.log(self.describe(event))
        return event

    def plain_line(self, e):
        """The "progress <fraction> <text>" line that follows e, or None (module docstring)."""
        kind = e['type']
        if kind in ('start', 'plan'):
            self.run_steps = list(e.get('run') or e.get('steps') or [])
            return None
        if kind not in ('step', 'progress') or e['step'] not in self.run_steps:
            return None
        step, within = e['step'], 0.0
        if kind == 'step' and e['state'] != 'started':
            self.finished.add(step)
        elif kind == 'progress' and e.get('total'):
            within = min(1.0, (e.get('done') or 0) / e['total'])
        weight = lambda s: self.weights.get(s, 1)
        total = sum(weight(s) for s in self.run_steps) or 1
        done = sum(weight(s) for s in self.run_steps if s in self.finished)
        if step not in self.finished:
            done += weight(step) * within
        self.fraction = max(self.fraction, min(1.0, done / total))
        return f'progress {self.fraction:.3f} {render(self.catalog, "step." + step)}'

    def describe(self, e):
        c = self.catalog
        kind = e['type']
        if kind == 'step':
            name = render(c, 'step.' + e['step'])
            extra = f' ({e["seconds"]:.1f} s)' if 'seconds' in e else f' ({e["reason"]})' if 'reason' in e else ''
            return f'{name}: {e["state"]}{extra}'
        if kind == 'progress':
            text = render(c, f'phase.{e["step"]}.{e["phase"]}')
            if e.get('total'):
                text += f' {e["done"]}/{e["total"]} {e.get("unit", "")}'.rstrip()
            return text
        if kind in ('warning', 'error'):
            return f'{kind}: {render(c, e["id"], e.get("params"))} [{e["id"]}]'
        return json.dumps(e, ensure_ascii=False)

    def step(self, step, state, **fields):
        return self.emit('step', step=step, state=state, **fields)

    def progress(self, step, phase, done=None, total=None, unit=None, force=False):
        """A progress event, at most one per PROGRESS_EVERY per phase unless it is the first or the last."""
        now = time.monotonic()
        key = (step, phase)
        last = self.last_progress.get(key)
        final = total is not None and done is not None and done >= total
        if last is not None and not final and not force and now - last < PROGRESS_EVERY:
            return None
        self.last_progress[key] = now
        fields = {'step': step, 'phase': phase}
        if done is not None:
            fields['done'] = done
        if total is not None:
            fields['total'] = total
        if unit:
            fields['unit'] = unit
        return self.emit('progress', **fields)

    def warning(self, id, **params):
        return self.emit('warning', id=id, params=params, message=render(self.catalog, id, params))

    def error(self, id, params, step=None):
        fields = {'id': id, 'params': params, 'message': render(self.catalog, id, params)}
        if step:
            fields['step'] = step
        return self.emit('error', **fields)

    def close(self):
        if self.log_file:
            self.log_file.close()
            self.log_file = None
