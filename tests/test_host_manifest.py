"""Check host and CTest registrations without configuring or building the project."""
import importlib.util
from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[1]


def host_tests():
    path = ROOT / 'tools/build_host.py'
    spec = importlib.util.spec_from_file_location('host_manifest', path)
    host = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(host)
    return [(name, source) for name, source in host.targets if source.startswith('tests/')]


class HostManifestTests(unittest.TestCase):
    def setUp(self):
        self.host = host_tests()
        self.cmake = re.sub(r'#.*', '', (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8'))

    def test_host_and_ctest_cover_every_source(self):
        loop = re.search(r'foreach\(component\s+IN\s+ITEMS\s+([^)]+)\)(.*?)endforeach\(\)', self.cmake, re.S)
        self.assertIsNotNone(loop)
        self.assertIn('string(TOLOWER "${component}" lower)', loop[2])
        expanded = ''.join(loop[2].replace('${component}', name).replace('${lower}', name.lower())
                           for name in loop[1].split())
        cmake = self.cmake.replace(loop[0], expanded)
        binaries = re.findall(r'add_executable\((\w+)\s+(tests/\w+Tests\.cpp)\)', cmake)
        registrations = re.findall(r'add_test\(NAME\s+(\w+)\s+COMMAND\s+(\w+)\)', cmake)
        sources = [p.relative_to(ROOT).as_posix() for p in (ROOT / 'tests').glob('*Tests.cpp')]
        self.assertCountEqual([source for _, source in self.host], sources)
        self.assertCountEqual(binaries, self.host)
        self.assertCountEqual([target for _, target in registrations], [name for name, _ in self.host])
        self.assertEqual(len({name for name, _ in registrations}), len(registrations))

    def test_windows_font_links(self):
        windows = re.findall(r'if\(WIN32\)(.*?)(?:elseif|else|endif)\(', self.cmake, re.S)
        linked = re.findall(r'target_link_libraries\((\w+)\s+PRIVATE\s+gdi32\)', '\n'.join(windows))
        users = [name for name, source in self.host
                 if '#include "WindowsFontDevice.hpp"' in (ROOT / source).read_text(encoding='utf-8')]
        self.assertCountEqual(linked, users)


if __name__ == '__main__':
    unittest.main()
