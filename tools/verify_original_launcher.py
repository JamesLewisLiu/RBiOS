"""Run the mounted launcher against the supplied XML, never permitting host writes or requests."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import xml.etree.ElementTree as ET


def events(raw):
    # Test-only syntax boundary. All AVS typing, schema, version and selection
    # decisions are in the native code, not in this fixture generator.
    declaration = re.search(br'encoding=["\']([\w-]+)', raw[:256], re.I)
    encoding = declaration[1].lower() if declaration else b'utf-8'
    cp932 = encoding in (b'shift_jis', b'shift-jis', b'cp932')
    if not cp932 and encoding not in (b'utf-8', b'utf8'):
        raise ValueError('Unsupported fixture encoding')
    codec = 'cp932' if cp932 else 'utf-8'
    if b'<!DOCTYPE' in raw or b'<!ENTITY' in raw:
        raise ValueError('Not a supported XML fixture')
    yield f'{raw.hex()} {128 if cp932 else 160}'

    def emit(node):
        yield f'B {node.tag} {len(node.attrib)}'
        for key, value in node.attrib.items():
            yield key + ' ' + (value.encode(codec).hex() or '-')
        if node.text:
            yield 'T ' + node.text.encode(codec).hex()
        for child in node:
            yield from emit(child)
            if child.tail:
                yield 'T ' + child.tail.encode(codec).hex()
        yield 'E ' + node.tag

    yield from emit(ET.fromstring(raw.decode(codec)))
    yield 'X'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists():
        raise ValueError('Refusing to overwrite a prior report')
    root = args.game_root.resolve()
    for sub in ('prop', 'dev', 'data', 'modules'):
        if args.report.resolve().is_relative_to(root / sub):
            raise ValueError('Report path overlaps cabinet or original files')
    dll = hashlib.sha256((root / 'modules/reflecbeat.dll').read_bytes()).hexdigest()
    if dll != 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8':
        raise ValueError('Wrong game revision')
    names = ('prop/avs-config.xml', 'prop/ea3-config.xml', 'prop/app-config.xml', 'prop/share-config.xml',
             'prop/ea3-cfg.xml', 'prop/eamuse-config.xml', 'prop/ea3-ident.xml', 'prop/bootstrap.xml', 'prop/uploader.xml',
             'dev/nvram/ea3-config.xml', 'dev/nvram/eacoin.xml', 'dev/nvram/keepalive.xml', 'dev/nvram/coin.xml')
    names += tuple('dev/nvram/rb_' + key + '.xml' for key in ('game','clock','coin','vcoin','tax','sound','net','eco','book','clog'))
    def snapshot():
        return {p: hashlib.sha256(p.read_bytes()).digest() for directory in ('dev/nvram', 'prop')
                for p in (root / directory).rglob('*') if p.is_file() and not p.is_symlink()}
    before = snapshot()
    rows = []
    for name in names:
        path = root / name
        if path.is_symlink() or not path.resolve().is_relative_to(root):
            raise ValueError('Fixture outside selected root')
        if path.is_file():
            raw = path.read_bytes()
            if not raw.startswith(b'\xa0'):
                rows.extend(events(raw))
    # The native executable looks up each fixture by the exact mounted file
    # bytes; none of the source strings or machine identifiers go to reports.
    def launch(mode):
        result = subprocess.run([str(args.executable), mode, str(root)],
                                input='\n'.join(rows)+'\n', text=True, capture_output=True, timeout=45)
        if snapshot() != before:
            raise RuntimeError('Cabinet files changed during read-only validation')
        if result.returncode:
            raise RuntimeError('Read-only launcher failed: ' + result.stderr[:160] + '\n' + result.stdout[-400:])
        return result.stdout.splitlines()
    headless = launch('--read-cabinet')
    recorded = launch('--record-display')
    native = launch('--native-input')
    service = launch('--service-check')
    discovery = launch('--discovery-check')
    print('Extended service check:', service[-1])
    print('Native input display:', native[-1])
    print('\n'.join(headless))
    print('Test-only recording display:', recorded[-1])
    report = {'status':'passed', 'dll_sha256':dll, 'unchanged_cabinet_files':len(before),
              'trace':headless, 'recording_display_trace':recorded, 'native_input_trace':native, 'service_check_trace':service, 'discovery_check_trace':discovery,
              'limits':'Platform XML tokens from ElementTree, TLS provider fixture that rejects all peer use. '
                       'Original NVRAM and configuration read via native mounts. Separate offline and in-memory discovery checks through the network error and TEST. No native window, live server, handshake or gameplay.'}
    args.report.write_text(json.dumps(report,indent=2)+'\n',encoding='utf8')


if __name__ == '__main__':
    main()
