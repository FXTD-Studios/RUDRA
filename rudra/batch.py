"""Sequential video queues with durable job-level restart and artifact verification."""
import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

from . import video


def digest(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def save(path, data):
    fd, name = tempfile.mkstemp(prefix=path.name, suffix='.tmp', dir=path.parent)
    try:
        with os.fdopen(fd, 'w', encoding='utf-8', newline='\n') as stream:
            json.dump(data, stream, indent=2)
            stream.flush()
            os.fsync(stream.fileno())
        # Windows refuses to replace a file another process has open without
        # FILE_SHARE_DELETE -- `rudra batch status`, an editor, a virus scan.
        # Those holds are brief, so wait them out rather than fail the job.
        for attempt in range(20):
            try:
                os.replace(name, path)
                break
            except PermissionError:
                if attempt == 19:
                    raise
                time.sleep(0.1 * (attempt + 1))
    finally:
        if os.path.exists(name): os.unlink(name)


@contextmanager
def locked(path):
    # Keep the lock file: unlinking it creates an inode race on POSIX.
    with path.open('a+b') as stream:
        stream.seek(0, 2)
        if stream.tell() == 0:
            stream.write(b'0')
            stream.flush()
        stream.seek(0)
        try:
            if os.name == 'nt':
                import msvcrt
                msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(stream, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as exc:
            raise RuntimeError('This queue is already running') from exc
        try:
            yield
        finally:
            stream.seek(0)
            if os.name == 'nt': msvcrt.locking(stream.fileno(), msvcrt.LK_UNLCK, 1)
            else: fcntl.flock(stream, fcntl.LOCK_UN)


def native_cli():
    """rudra-native, which runs a job with the app's settings (`grade`): RUDRA_NATIVE, else PATH."""
    explicit = os.environ.get('RUDRA_NATIVE')
    if explicit:
        return Path(explicit)
    found = shutil.which('rudra-native')
    return Path(found) if found else None


def native_command(args, grade, options):
    """The `rudra-native video` command for a job carrying the app's settings.

    The app's queues name the export settings file as `grade`, and as the
    checkpoint either the model package's manifest.json or, for an analytic
    export, the settings file itself (rudra-native video: `-` for no package).
    """
    exe = native_cli()
    if exe is None:
        raise RuntimeError('This job carries the app\'s settings (grade): it runs with rudra-native, which was '
                           'not found. Set RUDRA_NATIVE to it, or run the queue in RUDRA')
    analytic = json.loads(Path(grade).read_text(encoding='utf-8')).get('analytic', False)
    checkpoint = Path(args.checkpoint)
    package = '-' if analytic else str(checkpoint.parent if checkpoint.name == 'manifest.json' else checkpoint)
    command = [str(exe), 'video', package, str(args.input), '--output', str(args.output), '--grade', str(grade)]
    for key, value in options.items():
        if key in ('checkpoint', 'grade'):
            continue
        name = '--' + key.replace('_', '-')
        if key in ('work_dir', 'work-dir'):
            value = Path(args.work_dir)
        command.extend([name, str(value)])
    return command


def load_jobs(path):
    spec = json.loads(path.read_text(encoding='utf-8'))
    if spec.get('version') != 1 or not spec.get('jobs'):
        raise ValueError('Queue requires version 1 and a nonempty jobs list')
    parser = argparse.ArgumentParser(exit_on_error=False)
    video.add_arguments(parser)
    native_parser = argparse.ArgumentParser(exit_on_error=False)
    video.add_arguments(native_parser, native_grade=True)
    jobs = []
    for job in spec['jobs']:
        options = dict(spec.get('defaults', {}))
        options.update(job.get('options', {}))
        if 'input' in options or 'output' in options:
            raise ValueError('Set input/output on the job, not in options')
        # `grade` (the app's export settings, 10 Oct 2026) is rudra-native's: the
        # job keeps its options for that command and Python checks the rest.
        grade = options.pop('grade', None)
        tokens = [job['input'], '--output', job['output']]
        for key, value in options.items():
            tokens.extend(['--' + key.replace('_', '-'), str(value)])
        try:
            args = (native_parser if grade else parser).parse_args(tokens)
        except (SystemExit, argparse.ArgumentError) as exc:
            raise ValueError('Invalid video options in queue') from exc
        for key in ('input', 'output', 'checkpoint', 'work_dir'):
            value = getattr(args, key)
            if value is not None:
                setattr(args, key, (path.parent / value).resolve())
        args.grade = (path.parent / grade).resolve() if grade else None
        args.native_options = options if grade else None
        jobs.append(args)
    reserved = {path, Path(str(path)+'.state.json'), Path(str(path)+'.lock')}
    sources = {p for a in jobs for p in (a.input, a.checkpoint)}
    targets = set()
    for a in jobs:
        for p in (a.output, a.output.with_suffix(a.output.suffix+'.json')):
            if p in reserved | sources | targets:
                raise ValueError(f'Queue path collision: {p}')
            targets.add(p)
    return jobs


def run_queue(path, retry_failed=False):
    path = Path(path).resolve()
    state_path = Path(str(path)+'.state.json')
    with locked(Path(str(path)+'.lock')):
        jobs = load_jobs(path)
        signature = digest(path)
        if state_path.exists():
            state = json.loads(state_path.read_text(encoding='utf-8'))
            if state['queue_sha256'] != signature:
                raise ValueError('Queue changed; use a new queue filename for changed jobs')
            if len(state['jobs']) != len(jobs):
                raise ValueError('Queue state has an invalid job count')
        else:
            state = dict(version=1, queue_sha256=signature,
                         jobs=[dict(status='pending') for _ in jobs])
        save(state_path, state)
        for index, (args, record) in enumerate(zip(jobs, state['jobs'])):
            if record['status'] == 'failed' and not retry_failed:
                continue
            output = args.output
            sidecar = output.with_suffix(output.suffix+'.json')
            try:
                identity = dict(source=digest(args.input), checkpoint=digest(args.checkpoint))
                if record.get('identity', identity) != identity:
                    raise ValueError('Source or checkpoint changed since this job started')
                record['identity'] = identity
                if record['status'] == 'complete':
                    if record['artifacts'] != [digest(output), digest(sidecar)]:
                        raise ValueError('Completed export changed; refusing to skip or overwrite it')
                    print(f'Job {index+1}/{len(jobs)}: verified, skipped', flush=True)
                    continue
                if output.exists() or sidecar.exists():
                    raise ValueError('Existing output needs review; refusing overwrite (including interrupted publication)')
                record.update(status='running', progress=dict(phase='starting'))
                record.pop('error', None)
                save(state_path, state)
                print(f'Job {index+1}/{len(jobs)}: {args.input.name}', flush=True)

                def progress(value):
                    # Progress is advisory. A failed save here used to raise
                    # out of the inference loop and mark hours of work failed
                    # (review 9 Oct 2026); the next save or the final one
                    # catches the record up.
                    record['progress'] = value
                    try:
                        save(state_path, state)
                    except OSError as exc:
                        print(f'warning: could not save queue progress: {exc}',
                              file=sys.stderr, flush=True)

                if args.grade is not None:
                    command = native_command(args, args.grade, args.native_options)
                    progress(dict(phase='rudra-native'))
                    completed = subprocess.run(command)
                    if completed.returncode != 0:
                        raise RuntimeError(f'rudra-native failed (exit {completed.returncode})')
                else:
                    video.convert_video(args, progress=progress)
                report = json.loads(sidecar.read_text(encoding='utf-8'))
                if report.get('qc', {}).get('passed') is not True:
                    raise RuntimeError('Export report does not confirm passing QC')
                if identity != dict(source=digest(args.input), checkpoint=digest(args.checkpoint)):
                    raise RuntimeError('Source or checkpoint changed during export')
                record.update(status='complete', artifacts=[digest(output), digest(sidecar)],
                              progress=dict(phase='complete'))
            except KeyboardInterrupt:
                record.update(status='interrupted', error='Interrupted; restart this clip on next run')
                save(state_path, state)
                raise
            except Exception as exc:
                record.update(status='failed', error=str(exc))
                print(f'Job {index+1} failed: {exc}', flush=True)
            save(state_path, state)
        return 0 if all(j['status']=='complete' for j in state['jobs']) else 1


def add_arguments(parser):
    commands = parser.add_subparsers(dest='batch_command', required=True)
    run = commands.add_parser('run', help='Run or resume a JSON queue')
    run.add_argument('queue', type=Path)
    run.add_argument('--retry-failed', action='store_true')
    run.set_defaults(fn=lambda a: run_queue(a.queue, a.retry_failed))
    status = commands.add_parser('status', help='Read saved progress without running jobs')
    status.add_argument('queue', type=Path)
    status.set_defaults(fn=show_status)


def show_status(args):
    path = Path(str(args.queue.resolve())+'.state.json')
    print(path.read_text(encoding='utf-8') if path.exists() else 'Queue has not run yet.')
    return 0
