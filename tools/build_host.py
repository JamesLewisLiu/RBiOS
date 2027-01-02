"""Build portable C++ tools; caches/output stay inside this project."""
import hashlib
from concurrent.futures import ThreadPoolExecutor
from functools import lru_cache
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
# Local probes may append an include directory before calling link_target.
common = []
libraries = ['-lws2_32', '-liphlpapi', '-lgdi32'] if sys.platform == 'win32' else []
if sys.platform == 'darwin':
    libraries += ['-framework', 'CoreFoundation']
targets = [('rbtests', 'tests/CoreTests.cpp'), ('rbinspect', 'tools/Inspect.cpp')]
targets += [('rb'+name.lower(), 'tests/'+name+'Tests.cpp') for name in ('Motion', 'Protocol', 'Score', 'JudgeDispatch', 'Touch', 'CPU', 'Gameplay', 'AFP', 'MusicSheet', 'NoteFrame', 'Route', 'NoteGraphic', 'TouchInput', 'StageScoreInitialization', 'StageSession', 'SwitchSession', 'AfpTimeline', 'StageGraphic', 'LongNoteGraphic', 'OriginalAfpMoviePool', 'GamePresentation', 'StageLongPresentation', 'StageScoreGraphic', 'ScoreDisplay', 'StageLabelGraphic', 'StageSound', 'StageContinuousSound', 'StageContinuousSession', 'MenuSelection', 'MenuPresentation', 'OriginalTestMenu', 'OriginalEntryIdentity', 'MbrSecurityPlug', 'AvsBootConfig', 'AvsConfigImport', 'AvsMount', 'OriginalTestReadiness', 'OriginalTestMain', 'OriginalTestSound', 'OriginalTestGame', 'OriginalTestNetwork', 'OriginalTestNetworkCheck', 'OriginalTestShopName', 'OriginalTestBookkeeping', 'OriginalTestClock', 'OriginalTestSystemInfo', 'Ea3Discovery', 'OriginalTestFlow', 'AvsPath', 'AvsPropertyPath', 'AvsDescriptors', 'AvsDefaultFile', 'CabinetConfigStore', 'AvsXmlMetadata', 'AvsXmlProperty', 'AvsMutexes', 'AvsMountRegistry', 'AvsDefaultMountOptions', 'AvsThreadContext', 'AvsThreadBootstrap', 'AvsNativeWorkerPool', 'AvsResourcePool', 'AvsTasks', 'AvsAlarms', 'AvsSynchronizationPools', 'AvsThreadLocal', 'AvsTaskCompletionRegistry', 'AvsReservedAlarmTask', 'AvsBootServices', 'AvsNativeFilesystem', 'AvsNetworkBootstrap', 'AvsSntp', 'AvsBootLogger', 'OriginalLauncher', 'Ea3Bootstrap', 'Ea3ServiceList', 'Ea3Session', 'Ea3PrimaryClient', 'Ea3Pos', 'Ea3Bookkeeping', 'Ea3Share', 'Ea3CachePeers', 'Ea3Packages', 'Ea3Eacoin', 'Ea3Diagnostics', 'Ea3SecondaryClients', 'Ea3EventLoop', 'Ea3MessageEvents', 'Ea3CabinetSession', 'Ea3Response', 'Ea3TrackerEvents', 'OriginalGameMain', 'OriginalGameData', 'OriginalCabinet', 'OriginalGameNetwork', 'OriginalBm2d', 'OriginalResident', 'OriginalPhotoService', 'OriginalSystemSound', 'OriginalWordFilter', 'OriginalFonts', 'OriginalProcesses', 'OriginalTestDisplay', 'OriginalDeviceBoot', 'OriginalCabinetInput', 'AvsNativeRuntime')]


def available_memory():
    if sys.platform == 'win32':
        import ctypes

        class MemoryStatus(ctypes.Structure):
            _fields_ = [('length', ctypes.c_uint32), ('load', ctypes.c_uint32),
                        ('total', ctypes.c_uint64), ('available', ctypes.c_uint64),
                        ('remaining', ctypes.c_uint64 * 5)]

        status = MemoryStatus(ctypes.sizeof(MemoryStatus))
        if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status)):
            return status.available
    else:
        try:
            return os.sysconf('SC_AVPHYS_PAGES') * os.sysconf('SC_PAGE_SIZE')
        except (OSError, ValueError):
            pass
    return None


def worker_count():
    cpus = getattr(os, 'process_cpu_count', os.cpu_count)() or 1
    free = available_memory()
    # Leave 2 GiB free and budget 1.5 GiB per compiler. Keep the previous
    # three-worker ceiling when the host cannot report available memory.
    memory_limit = 3 if free is None else (free - (2 << 30)) // (1536 << 20)
    return max(1, min(6, cpus // 2, memory_limit))


def parallel(worker, items, workers):
    # Each process gets its own log. Replay in manifest order, even on failure.
    with ThreadPoolExecutor(max_workers=workers) as pool:
        for result in pool.map(worker, items):
            if result is None:  # Cache hit.
                continue
            if result.stdout:
                sys.stdout.buffer.write(result.stdout)
                sys.stdout.buffer.flush()
            result.check_returncode()


def file_digest(path):
    return hashlib.sha256(path.read_bytes()).digest()


def fingerprint(*parts):
    return hashlib.sha256(repr(parts).encode()).hexdigest().encode('ascii')


def dependencies(depfile):
    # -MT supplies a fixed target, so drive-letter colons in paths are safe.
    # Unescape Make whitespace, # and $, preserving Windows path separators.
    text = depfile.read_text(encoding='utf-8').replace('\\\n', ' ')
    if not text.startswith('obj:'):
        return []
    words = re.findall(r'(?:\\[ \t]|\S)+', text[4:])
    return [ROOT / re.sub(r'\\([ \t#])', r'\1', word.replace('$$', '$')) for word in words]


def run(command, env=None):
    return subprocess.run(command, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def build_targets(selected):
    out = ROOT / '.build'
    objects = out / 'obj'
    programs = objects / 'programs'
    programs.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, ZIG_GLOBAL_CACHE_DIR=str(ROOT/'.cache/zig-global'),
               ZIG_LOCAL_CACHE_DIR=str(ROOT/'.cache/zig-local'))
    zig = ROOT / '.tools/ziglang/zig.exe'
    compiler = [str(zig), 'c++'] if zig.exists() else [shutil.which('clang++') or shutil.which('g++') or 'c++']
    flags = ['-std=c++17', '-O1', '-Wall', '-Wextra', '-Wpedantic', '-ffp-contract=off',
             '-I'+str(ROOT/'core/include'), *common]
    core = [(p, objects / (p.stem+'.o')) for p in sorted((ROOT/'core/src').glob('*.cpp'))]
    entries = [(ROOT/source, programs / (name+'.o')) for name, source in selected]
    suffix = '.exe' if sys.platform == 'win32' else ''
    binaries = [out / (obj.stem + suffix) for _, obj in entries]
    units = core + entries
    if len({str(obj).casefold() for _, obj in units}) != len(units):
        raise ValueError('Duplicate host build output')

    def build(target, command, identity, depfile=None):
        stamp = Path(str(target)+'.sha256')
        if target.is_file() and stamp.is_file() and stamp.read_bytes() == identity():
            return None
        # A failed command may truncate a previously valid output.
        stamp.unlink(missing_ok=True)
        if depfile is not None:
            depfile.unlink(missing_ok=True)
        result = run(command, env)
        if result.returncode == 0:
            key = identity()
            if key is not None:
                stamp.write_bytes(key)
        return result

    # Share transitive header hashes only within this invocation.
    input_digest = lru_cache(maxsize=None)(file_digest)

    def compile_unit(unit):
        source, obj = unit
        depfile = obj.with_suffix('.d')
        command = compiler + flags + ['-MMD', '-MF', str(depfile), '-MT', 'obj',
                                      '-c', str(source), '-o', str(obj)]

        def identity():
            try:
                paths = dependencies(depfile)
                if source in paths:
                    return fingerprint(command, [(str(p), input_digest(p)) for p in paths])
            except (OSError, UnicodeError):
                pass  # Missing dependency or unusable depfile forces recompilation.
            return None

        return build(obj, command, identity, depfile)

    workers = worker_count()
    # Start large translation units early without changing link order.
    parallel(compile_unit, sorted(units, key=lambda unit: -unit[0].stat().st_size), workers)

    # Share one core digest across links and retain the full object list.
    core_objects = [str(obj) for _, obj in core]
    core_digest = fingerprint([file_digest(obj) for _, obj in core])

    def link_program(item):
        (_, obj), binary = item
        command = compiler + flags + core_objects + [str(obj)] + libraries + ['-o', str(binary)]
        key = fingerprint(command, core_digest, file_digest(obj))
        return build(binary, command, lambda: key)

    parallel(link_program, zip(entries, binaries), min(workers, 4))
    return binaries


def link_target(target):
    """Build just one program and its core objects for local verification."""
    build_targets([target])


# Independent binaries have disjoint outputs. Keep this boundary for local
# scripts that load the prefix and call link_target without running tests.
def main():
    binaries = build_targets(targets)
    # All links are complete. Fixtures use distinct paths next to the
    # executables. Bound concurrency for thread-heavy suites.
    tests = [[str(binary)] for (_, source), binary in zip(targets, binaries) if source.startswith('tests/')]
    parallel(run, tests, min(worker_count(), 4))


if __name__ == '__main__':
    main()
