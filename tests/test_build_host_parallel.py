"""Exercise the host build with synthetic inputs and isolated outputs."""
import importlib.util
import io
from pathlib import Path
import subprocess
import tempfile
import threading
import unittest
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[1] / 'tools/build_host.py'
spec = importlib.util.spec_from_file_location('build_host', SCRIPT)
host = importlib.util.module_from_spec(spec)
spec.loader.exec_module(host)


class WorkerLimitTests(unittest.TestCase):
    def test_cpu_memory_and_fallback_limits(self):
        for cpus, gib, limit in [(16, 32, 6), (4, 32, 2), (16, 5, 2), (16, 1, 1), (16, None, 3)]:
            with self.subTest(cpus=cpus, gib=gib), \
                    patch.object(host.os, 'process_cpu_count', create=True, return_value=cpus), \
                    patch.object(host, 'available_memory', return_value=gib and gib << 30):
                self.assertEqual(host.worker_count(), limit)


class HostBuildTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix='rb host ')
        self.addCleanup(temp.cleanup)
        # Match the build driver when TMPDIR uses the macOS /var alias.
        self.root = Path(temp.name).resolve()
        self.targets = [('one', 'tests/One.cpp'), ('inspect', 'tools/Inspect.cpp'), ('two', 'tests/Two.cpp')]
        self.headers = {'Core.cpp': 'core/src/leaf.inc', 'One.cpp': 'tests/test #1$.hpp'}
        for name in ['core/src/Core.cpp', 'core/src/Other.cpp', *self.headers.values(),
                     *(source for _, source in self.targets)]:
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(name)
        self.calls = []
        self.failure_target = None
        self.log = io.BytesIO()
        for change in (patch.multiple(host, ROOT=self.root, targets=self.targets, run=self.run_command,
                                      worker_count=lambda: 2),
                       patch('sys.stdout', buffer=self.log)):
            change.start()
            self.addCleanup(change.stop)

    def run_command(self, command, env=None):
        if '-o' not in command:
            stage = 'test'
            target = Path(command[0])
        else:
            target = Path(command[-1])
            self.assertIn(self.root / '.build', target.parents)
            for key in ('ZIG_GLOBAL_CACHE_DIR', 'ZIG_LOCAL_CACHE_DIR'):
                self.assertIn(self.root, Path(env[key]).parents)
            if '-c' in command:
                stage = 'compile'
                source = Path(command[command.index('-c') + 1])
                inputs = [source]
                if source.name in self.headers:
                    inputs.append(self.root / self.headers[source.name])
                paths = [p.as_posix().replace(' ', '\\ ').replace('#', '\\#').replace('$', '$$') for p in inputs]
                depfile = Path(command[command.index('-MF') + 1])
                depfile.write_bytes(('obj: ' + ' \\\r\n  '.join(paths)).encode())
                target.write_bytes(b''.join(p.read_bytes() for p in inputs))
            else:
                stage = 'link'
                self.assertEqual([Path(p).name for p in command if p.endswith('.o')],
                                 ['Core.o', 'Other.o', target.stem+'.o'])
                target.touch()
        self.calls.append((stage, target.stem))
        failed = (stage, target.stem) == self.failure_target
        output = b'failure\n' if failed else b''
        return subprocess.CompletedProcess(command, 7 if failed else 0, stdout=output)

    def check_build(self, compiles, links):
        self.calls.clear()
        host.main()
        for stage, expected in [('compile', compiles), ('link', links), ('test', ['one', 'two'])]:
            self.assertCountEqual([name for action, name in self.calls if action == stage], expected)
        self.assertEqual([stage for stage, _ in self.calls],
                         ['compile'] * len(compiles) + ['link'] * len(links) + ['test'] * 2)

    def test_incremental_build_and_full_test_coverage(self):
        programs = ['one', 'two', 'inspect']
        self.check_build(['Core', 'Other', *programs], programs)
        with patch.object(host, 'file_digest', wraps=host.file_digest) as digest:
            self.check_build([], [])
            digest.assert_any_call(self.root / '.build/obj/Core.o')
            self.assertEqual(sum(call.args[0].name == 'Core.o' for call in digest.call_args_list), 1)
        (self.root / self.headers['One.cpp']).write_text('changed test header')
        self.check_build(['one'], ['one'])
        (self.root / self.headers['Core.cpp']).write_text('changed core include')
        self.check_build(['Core'], programs)
        (self.root / '.build/obj/Core.d').unlink()
        self.check_build(['Core'], [])

    def test_prefix_links_only_selected_program(self):
        prefix, marker, _ = SCRIPT.read_text().partition('# Independent binaries')
        self.assertTrue(marker)
        scope = {'__file__': str(self.root / 'tools/build_host.py'), '__name__': '__main__'}
        exec(prefix, scope)
        self.assertFalse((self.root / '.build').exists())
        scope.update(run=self.run_command, targets=self.targets)
        exec('[link_target(t) for t in targets if t[0] == "two"]', scope)
        self.assertCountEqual(self.calls, [('compile', 'Core'), ('compile', 'Other'),
                                           ('compile', 'two'), ('link', 'two')])

    def test_duplicate_outputs_rejected_before_build(self):
        with self.assertRaises(ValueError):
            host.build_targets(self.targets + [('ONE', 'tests/Two.cpp')])
        self.assertFalse(self.calls)

    def test_failures_stop_later_stages_and_invalidate_stamps(self):
        host.main()
        source = self.root / 'tests/One.cpp'
        for stage in ('compile', 'link', 'test'):
            self.calls.clear()
            self.failure_target = (stage, 'one')
            source.write_text('edited')
            with self.assertRaises(subprocess.CalledProcessError) as caught:
                host.main()
            self.assertEqual(caught.exception.returncode, 7)
            if stage != 'test':
                self.assertNotIn('test', [action for action, _ in self.calls])
            if stage == 'compile':
                self.assertNotIn('link', [action for action, _ in self.calls])
            self.failure_target = None
            source.write_text('tests/One.cpp')
            self.check_build(['one'], [] if stage == 'compile' else ['one'])
        self.assertEqual(self.log.getvalue(), b'failure\n' * 3)

    def test_parallel_logs_follow_input_order(self):
        ready = threading.Event()

        def worker(name):
            if name == 'first':
                self.assertTrue(ready.wait(5))
            else:
                ready.set()
            return subprocess.CompletedProcess([name], 0, stdout=name.encode())

        host.parallel(worker, ['first', 'second'], 2)
        self.assertEqual(self.log.getvalue(), b'firstsecond')


if __name__ == '__main__':
    unittest.main()
