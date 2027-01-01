import hashlib
import io
import json
import os
import sys
import tempfile
import runpy
import tarfile
import zipfile
import stat
import struct
import subprocess
import textwrap
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import manual_windows_gate as gate
import build_ubuntu


def digest(data):
    return hashlib.sha256(data).hexdigest()


def versioned_pe(version, product=None, *, x64=True):
    """Inert PE header, a single .rsrc section and one fixed version record."""
    data = bytearray(1024)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 60, 128)
    opt_size = 240 if x64 else 224
    struct.pack_into('<4sHH12xH', data, 128, b'PE\0\0', 0x8664 if x64 else 0x14c, 1, opt_size)
    struct.pack_into('<H', data, 152, 0x20b if x64 else 0x10b)
    struct.pack_into('<I16xII', data, 152 + (108 if x64 else 92), 16, 4096, 512)
    struct.pack_into('<8s4I', data, 152 + opt_size, b'.rsrc', 512, 4096, 512, 512)
    for offset, ident, child in [(0, 16, 0x80000018), (24, 1, 0x80000030), (48, 1033, 72)]:
        struct.pack_into('<HHII', data, 512 + offset + 12, 0, 1, ident, child)
    struct.pack_into('<4I', data, 512 + 72, 4096 + 88, 92, 0, 0)
    struct.pack_into('<3H32s', data, 600, 92, 52, 0, 'VS_VERSION_INFO\0'.encode('utf-16-le'))

    def words(value):
        major, minor, patch = map(int, value.split('.'))
        return (major << 16) | minor, patch << 16
    struct.pack_into('<6I', data, 640, 0xfeef04bd, 0x10000, *words(version), *words(product or version))
    return bytes(data)


def glimmer_pe(version: str, source: str, *, x64: bool = True, filename: str = 'strata-glimmer.exe') -> bytes:
    """Add a single StringFileInfo table to the inert version resource."""
    def text(value: str) -> bytes:
        return (value + '\0').encode('utf-16-le')

    def node(key: str, value: str = '', *children: bytes) -> bytes:
        data = bytearray(6) + text(key)
        data.extend(bytes(-len(data) % 4))
        if value:
            data.extend(text(value))
        for child in children:
            data.extend(bytes(-len(data) % 4))
            data.extend(child)
        struct.pack_into('<3H', data, 0, len(data), len(value) + 1 if value else 0, 1)
        return bytes(data)

    pe = bytearray(versioned_pe(version, x64=x64))
    table = node('040904b0', '', node('OriginalFilename', filename), node('SourceCommit', source))
    strings = node('StringFileInfo', '', table)
    assert len(strings) <= len(pe) - 692
    pe[692:692+len(strings)] = strings
    struct.pack_into('<I', pe, 588, 92 + len(strings))
    struct.pack_into('<H', pe, 600, 92 + len(strings))
    return bytes(pe)


class BinaryIdentity(unittest.TestCase):
    def test_manual_resource_mapping_matches_real_shell(self) -> None:
        config = gate.load_manifest(gate.ROOT / 'app/desktop/src-tauri/tauri.conf.json')
        self.assertEqual(config['bundle']['resources'], gate.RESOURCES)
        self.assertEqual(gate.RESOURCES.get('resources/cards'), 'cards')

    def test_read_both_pe_formats_and_both_version_fields(self):
        for x64 in (False, True):
            gate.check_pe_version(io.BytesIO(versioned_pe('0.20.0', x64=x64)), '0.20.0')
            for version, product in [('0.16.0', '0.16.0'), ('0.16.0', '0.20.0'), ('0.20.0', '0.16.0')]:
                with self.assertRaisesRegex(ValueError, 'version mismatch'):
                    gate.check_pe_version(io.BytesIO(versioned_pe(version, product, x64=x64)), '0.20.0')

    def test_no_magic_scan_or_out_of_bounds_resources(self):
        valid = versioned_pe('0.20.0')
        for invalid in (b'MZ' + valid[600:], valid[:42], valid[:650]):
            with self.assertRaises(ValueError):
                gate.check_pe_version(io.BytesIO(invalid), '0.20.0')
        for offset, word in [(128, 0), (260, 2), (528, 15), (532, 0x80000000), (580, 0xffffffff),
                             (584, 0xffffff00), (588, 36), (606, 0), (640, 0), (652, 1)]:
            bad = bytearray(valid)
            struct.pack_into('<I', bad, offset, word)
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                gate.check_pe_version(io.BytesIO(bad), '0.20.0')


class Manual(unittest.TestCase):
    def setUp(self):
        self.setup = 'Strata-0.12.7-windows-x64-setup.exe'
        self.zip = 'Strata-0.12.7-windows-x64-portable.zip'
        self.files: dict[str, bytes] = {self.setup: b'installer', self.zip: b'archive'}
        self.freeze()

    def freeze(self):
        data = ''.join(f'{digest(self.files[n])}  {n}\n' for n in (self.setup, self.zip)).encode()
        self.files['SHA256SUMS'] = data
        self.pin = digest(data)

    def check(self):
        gate.verify_set(self.files.keys(), lambda n: io.BytesIO(self.files[n]), self.pin)

    def test_valid(self):
        self.check()

    def test_renamed_payload_even_if_pinned(self):
        for name in (self.setup, self.zip):
            with patch.dict(self.files), self.assertRaises(ValueError):
                other = name.replace('0.12.7', '0.12.6')
                self.files[other] = self.files.pop(name)
                data = self.files['SHA256SUMS'].replace(name.encode(), other.encode())
                self.files['SHA256SUMS'] = data
                self.pin = digest(data)
                self.check()

    def test_wrong_set(self):
        for name in ('latest.json', 'strata-feed.json', 'x.sig', 'SHA256SUMS.txt', '.hidden'):
            with patch.dict(self.files, {name: b'x'}), self.assertRaises(ValueError):
                self.check()
        for name in list(self.files):
            with patch.dict(self.files), self.assertRaises(ValueError):
                del self.files[name]
                self.check()

    def test_changed(self):
        for name in list(self.files):
            with patch.dict(self.files, {name: b'bad'}), self.assertRaises(ValueError):
                self.check()

    def test_empty_even_if_pinned(self):
        for name in (self.setup, self.zip):
            with patch.dict(self.files, {name: b''}), self.assertRaises(ValueError):
                self.freeze()
                self.check()

    def test_rewritten_manifest(self):
        old = self.pin
        self.files[self.zip] = b'replaced'
        self.freeze()
        self.pin = old
        with self.assertRaises(ValueError):
            self.check()

    def test_invalid_rows_even_if_pinned(self):
        data = self.files['SHA256SUMS']
        for bad in (b'', data * 2, data.replace(b'Strata', b'../Strata'), data + b'\n'):
            self.files['SHA256SUMS'] = bad
            self.pin = digest(bad)
            with self.assertRaises(ValueError):
                self.check()

    def test_links_and_special(self):
        for mode, links, attrs in [(stat.S_IFLNK, 1, 0), (stat.S_IFREG, 2, 0),
                                   (stat.S_IFREG, 1, 1024), (stat.S_IFIFO, 1, 0),
                                   (stat.S_IFDIR, 1, 1024)]:
            info = SimpleNamespace(st_mode=mode, st_nlink=links, st_file_attributes=attrs)
            with patch.object(Path, 'lstat', return_value=info), self.assertRaises(ValueError):
                gate.inspect_path(Path('stage'), directory=mode == stat.S_IFDIR)


class ReleaseContract(unittest.TestCase):
    def setUp(self):
        self.tag = 'v0.13.1'
        self.payloads = ('Strata-0.13.1-windows-x64-setup.exe', 'Strata-0.13.1-windows-x64-portable.zip')
        self.manifest = dict(tag=self.tag, product_version='0.13.1', distribution='unsigned-manual',
                             installer_names=[self.payloads[0]], assets=[*self.payloads, 'SHA256SUMS'],
                             windows_qualified=True)
        self.files = dict(zip(self.payloads, (b'new installer', b'new archive'), strict=True))
        receipt = ''.join(f'{digest(v)}  {k}\n' for k, v in self.files.items()).encode('ascii')
        self.files['SHA256SUMS'] = receipt
        self.pin = digest(receipt)

    def test_exact_manifest_and_staged_bytes(self):
        names = gate.contract(self.manifest, self.tag)
        self.assertEqual(names, self.payloads)
        self.assertEqual(gate.validate_receipt(self.files['SHA256SUMS'], names), self.pin)
        gate.verify_set(self.files, lambda n: io.BytesIO(self.files[n]), self.pin, names)
        with self.assertRaises(ValueError):
            gate.verify_set(self.files, lambda n: io.BytesIO(self.files[n]), self.pin)
        with self.assertRaises(ValueError):
            gate.verify_set(self.files, lambda n: io.BytesIO(self.files[n]+b'!'), self.pin, names)

    def test_candidate_check_does_not_qualify(self):
        candidate = dict(self.manifest, windows_qualified=False)
        self.assertEqual(gate.contract(candidate, self.tag, candidate=True), self.payloads)
        with self.assertRaisesRegex(ValueError, 'not qualified'):
            gate.contract(candidate, self.tag)
        for value in ('false', 1, 'true', None):
            with self.assertRaises(ValueError):
                gate.contract(dict(self.manifest, windows_qualified=value), self.tag, candidate=True)

    def test_wrong_tag_wrong_version_and_signed_lane(self):
        for field, value in [('distribution','signed'), ('product_version','0.13.0'),
                             ('tag', 'v0.13.0'), ('installer_names',[self.payloads[1]]),
                             ('assets', [*self.payloads,'SHA256SUMS','latest.json']),
                             ('assets', dict.fromkeys(self.manifest['assets'])),
                             ('assets', [*self.payloads, None]),
                             ('assets', [*self.payloads, 'SHA256SUMS', self.payloads[0]])]:
            with self.subTest(field=field), self.assertRaises(ValueError):
                gate.contract(dict(self.manifest, **{field:value}), self.tag)
        for value in ('v0.13.0', 'v0.013.1', 'v0.13.1a', '../v0.13.1', 'v0.13.1\n', None):
            with self.subTest(tag=value), self.assertRaises(ValueError):
                gate.contract(self.manifest, value)

    def test_frozen_checksums_have_exactly_two_named_lf_rows(self):
        data = self.files['SHA256SUMS']
        rows = data.splitlines(keepends=True)
        reverse = rows[1] + rows[0]
        self.assertEqual(gate.validate_receipt(reverse,self.payloads), digest(reverse))
        for invalid in (rows[0]*2, data+b'\n', data.rstrip(), data.replace(b'\n',b'\r\n'),
                        data.replace(b'  ',b' *'), data.replace(b'0.13.1',b'0.12.7')):
            with self.subTest(data=invalid), self.assertRaises(ValueError):
                gate.validate_receipt(invalid,self.payloads)

    def test_no_duplicate_manifest_keys(self):
        with self.assertRaisesRegex(ValueError,'duplicate'):
            gate.load_manifest(SimpleNamespace(read_text=lambda **kwargs:'{"tag":"v0.13.0","tag":"v0.13.1"}'))


class CandidateStage(unittest.TestCase):
    """Exercise the real filesystem and ZIP reader with tiny, inert byte strings."""

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.temp = Path(temporary.name).resolve()
        self.root = self.temp / 'work'
        self.stage = self.temp / 'downloads'
        self.installed = self.temp / 'installation'
        self.manifest = self.root / 'docs/data/release.json'
        self.tauri = self.root / 'app/desktop/src-tauri'
        self.release = self.tauri / 'target/release'
        self.setup = self.release / 'bundle/nsis/Strata_0.13.1_x64-setup.exe'
        self.names = gate.payload_names('v0.13.1')
        self.data = dict(tag='v0.13.1', product_version='0.13.1', distribution='unsigned-manual',
                         installer_names=[self.names[0]], assets=[*self.names, gate.SUMS], windows_qualified=False)
        self.config = dict(productName='Strata', bundle=dict(resources=dict(gate.RESOURCES), createUpdaterArtifacts=False))
        self.payload = {
            gate.SHELL: versioned_pe('0.13.1'), 'host/dist/index.html': b'UI', 'host/server/index.mjs': b'host',
            'host/package.json': b'{"version":"0.13.1"}', 'host/hakua-chatbot.enabled': b'',
            'node/node.exe': b'MZnode', 'control/VERSION': b'0.13.1\n', 'control/python/python.exe': b'MZpython',
            'cards/strata-cards.exe': versioned_pe('0.1.0'),
            'control/strata.py': b'pass', 'harness/BUNDLE.json': b'{}', 'notices/NOTICES.json': b'{}',
            'harness/node_modules/example/LICENSE': b'license', 'control/python/cacert.pem': b'public',
        }
        self.write(self.manifest, json.dumps(self.data).encode())
        self.write(self.root / 'VERSION', b'0.13.1\n')
        self.write(self.tauri / 'tauri.conf.json', json.dumps(self.config).encode())
        self.write(self.setup, versioned_pe('0.13.1', x64=False))
        self.write(self.installed / 'uninstall.exe', b'MZuninstall')
        self.write(self.release / 'unrelated.txt', b'private')
        self.write(self.tauri / 'resources/engine-bundle/model.gguf', b'private')
        for name, body in self.payload.items():
            self.write(self.source(name), body)
            self.write(self.installed / name, body)
        root = patch.object(gate, 'ROOT', self.root)
        root.start()
        self.addCleanup(root.stop)

    @staticmethod
    def write(path, body):
        path.parent.mkdir(exist_ok=True, parents=True)
        path.write_bytes(body)

    def source(self, name):
        if name == gate.SHELL:
            return self.release / name
        if name.startswith('host/'):
            return self.root / 'app' / name
        return self.tauri / 'resources' / name

    def build(self):
        return gate.build_stage(self.stage, self.manifest, self.installed)

    def test_cli_build_matches_installation_without_qualifying(self):
        original = self.manifest.read_bytes()
        argv = ['gate', '--build-stage', str(self.stage), '--manifest', str(self.manifest), '--installed', str(self.installed)]
        with patch.object(sys, 'argv', argv), patch('sys.stdout', io.StringIO()):
            gate.main()
        receipt = (self.stage / gate.SUMS).read_bytes()
        gate.verify(self.stage, gate.validate_receipt(receipt, self.names), self.names)
        self.assertEqual((self.stage / self.names[0]).read_bytes(), self.setup.read_bytes())
        with zipfile.ZipFile(self.stage / self.names[1]) as archive:
            self.assertEqual(archive.namelist(), sorted(self.payload))
            self.assertEqual({key: archive.read(key) for key in archive.namelist()}, self.payload)
        self.assertEqual(original, self.manifest.read_bytes())
        self.assertEqual(list(self.manifest.parent.iterdir()), [self.manifest])
        with self.assertRaises(ValueError):
            gate.contract(self.data, self.data['tag'])

    def test_stale_windows_binary_in_a_correctly_named_stage(self):
        for stale in (self.setup, self.source(gate.SHELL)):
            original = stale.read_bytes()
            self.write(stale, versioned_pe('0.12.7'))
            if stale != self.setup:
                self.write(self.installed / gate.SHELL, stale.read_bytes())
            with self.assertRaisesRegex(ValueError, 'version mismatch'):
                self.build()
            self.assertFalse(self.stage.exists())
            self.write(stale, original)

    def test_refuses_wrong_installer_and_versions(self):
        self.write(self.setup.with_name('old.exe'), b'MZold')
        with self.assertRaisesRegex(ValueError, 'NSIS'):
            self.build()
        self.setup.with_name('old.exe').unlink()
        for path in (self.source('control/VERSION'), self.root / 'VERSION'):
            original = path.read_bytes()
            self.write(path, b'0.12.7')
            with self.assertRaisesRegex(ValueError, 'version'):
                self.build()
            self.write(path, original)
        self.write(self.manifest, json.dumps(dict(self.data, windows_qualified=True)).encode())
        with self.assertRaisesRegex(ValueError, 'unqualified'):
            self.build()

    def test_mismatched_installed_bytes_leave_no_stage(self):
        for name in ('host/server/index.mjs', gate.SHELL, 'control/python/python.exe', 'cards/strata-cards.exe'):
            path = self.installed / name
            for body in (b'', b'changed', self.payload[name] + b'!'):
                self.write(path, body)
                with self.subTest(name=name, body=body), self.assertRaises(ValueError):
                    self.build()
                self.assertFalse(self.stage.exists())
            self.write(path, self.payload[name])

    def test_missing_or_extra_files_fail_closed(self):
        extra = self.installed / 'notes.txt'
        self.write(extra, b'user state')
        with self.assertRaisesRegex(ValueError, 'inventory'):
            self.build()
        extra.unlink()
        (self.installed / 'node/node.exe').unlink()
        with self.assertRaisesRegex(ValueError, 'inventory'):
            self.build()
        self.assertFalse(self.stage.exists())

    def test_card_renderer_missing_from_both_trees_stops_staging(self) -> None:
        name = 'cards/strata-cards.exe'
        self.source(name).unlink()
        (self.installed / name).unlink()
        with self.assertRaisesRegex(ValueError, 'missing application resources.*strata-cards'):
            self.build()
        self.assertFalse(self.stage.exists())

    def test_refuses_extra_or_redirected_resources(self):
        for origin, target in [('../../../keys', 'extras'), ('resources/node', '../escape'), ('resources/node', 'control')]:
            modified = json.loads(json.dumps(self.config))
            modified['bundle']['resources'][origin] = target
            self.write(self.tauri / 'tauri.conf.json', json.dumps(modified).encode())
            with self.assertRaisesRegex(ValueError, 'mappings'):
                self.build()

    def test_private_files_in_both_trees_still_fail(self):
        for name in ('control/.env.local', 'host/server/credentials.json', 'node/private.key',
                     'control/model.GGUF', 'host/dist/weights.safetensors', 'harness/local-backends/model.bin'):
            for path in (self.installed / name, self.source(name)):
                self.write(path, b'private')
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'private'):
                self.build()
            for path in (self.installed / name, self.source(name)):
                path.unlink()

    def test_only_exact_reviewed_control_vector_path_and_digest(self):
        self.assertEqual(gate.VECTOR_SHA256, 'ef0724c5b79297e481017be85769832bc26eb220c984ecba2b0e1b0c8426312b')
        for name in (gate.VECTOR, gate.VECTOR.replace('control/', 'harness/')):
            for path in (self.installed / name, self.source(name)):
                self.write(path, b'fixture')
        with patch.object(gate, 'VECTOR_SHA256', digest(b'fixture')), self.assertRaisesRegex(ValueError, 'private'):
            self.build()
        other = gate.VECTOR.replace('control/', 'harness/')
        for path in (self.installed / other, self.source(other)):
            path.unlink()
        with self.assertRaisesRegex(ValueError, 'projection digest'):
            self.build()
        with patch.object(gate, 'VECTOR_SHA256', digest(b'fixture')):
            self.build()
        with zipfile.ZipFile(self.stage / self.names[1]) as archive:
            self.assertEqual(archive.read(gate.VECTOR), b'fixture')

    def test_sdk_source_folder_does_not_permit_private_credentials(self):
        base = 'harness/node_modules/@anthropic-ai/sdk/lib/credentials'
        gate.check_name(base, directory=True)
        gate.check_name(base + '/identity-token.d.mts')
        for name in ('harness/private/credentials', base + '/private.json', base + '/token.json', base + '/.env'):
            with self.assertRaises(ValueError):
                gate.check_name(name)

    def test_no_reuse_or_escape(self):
        self.stage.mkdir()
        self.write(self.stage / 'keep.txt', b'untouched')
        for stage in (self.stage, self.root / 'build', self.installed / 'staging', self.root / '..' / 'escaped'):
            with self.assertRaises(ValueError):
                gate.build_stage(stage, self.manifest, self.installed)
        self.assertEqual((self.stage / 'keep.txt').read_bytes(), b'untouched')

    def test_refuses_linked_payloads_and_allows_cargo_deps_only(self):
        source = self.source(gate.SHELL)
        link = self.temp / 'linked.exe'
        os.link(source, link)
        with self.assertRaises((OSError, ValueError)):
            self.build()
        link.unlink()
        deps = self.release / 'deps'
        deps.mkdir()
        os.link(source, deps / 'strata_desktop-0123456789abcdef.exe')
        self.build()

    def test_refuses_directory_symlink(self):
        link = self.installed / 'unexpected'
        try:
            link.symlink_to(self.root, target_is_directory=True)
        except OSError as exc:
            self.skipTest(f'symlink permission: {exc}')
        with self.assertRaises(ValueError):
            self.build()

    def test_combined_manifest_still_stages_only_the_normal_app(self):
        self.data.update(additional_assets=list(gate.additional_names('v0.13.1')), additional_assets_qualified=False,
                         engine_version='0.13.1', engine_source_version='0.13.1', control_version='0.13.1', terminal_version='0.13.1')
        self.write(self.manifest, json.dumps(self.data).encode())
        pin = self.build()
        gate.verify(self.stage, pin, self.names)
        self.assertEqual(set(os.listdir(self.stage)), {*self.names, gate.SUMS})

    def test_no_mixed_cli_modes(self):
        argv = ['gate', '--build-stage', str(self.stage), '--manifest', str(self.manifest), '--installed', str(self.installed)]
        for flags in (['--candidate'], ['--tag', 'v0.13.1'], ['--sums-sha256', 'a' * 64], ['check']):
            with patch.object(sys, 'argv', argv + flags), patch('sys.stderr', io.StringIO()), self.assertRaises(SystemExit):
                gate.main()
        self.assertFalse(self.stage.exists())



class AdditionalAssets(unittest.TestCase):
    """Inert file and archive fixtures. No CUDA image or installer is launched."""

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.tag = 'v0.13.1'
        self.version = self.tag[1:]
        self.commit = 'a' * 40
        self.base = gate.payload_names(self.tag)
        self.extra = gate.additional_names(self.tag)
        self.data = dict(tag=self.tag, product_version=self.version, distribution='unsigned-manual',
                         engine_version=self.version, engine_source_version=self.version, control_version=self.version,
                         terminal_version=self.version, installer_names=[self.base[0]], assets=[*self.base, gate.SUMS],
                         windows_qualified=False, additional_assets=list(self.extra), additional_assets_qualified=False)
        self.declaration = self.root / 'release.json'
        self.declaration.write_text(json.dumps(self.data), encoding='utf-8')
        self.app = self.root / 'app'
        self.app.mkdir()
        (self.app / self.base[0]).write_bytes(versioned_pe(self.version, x64=False))
        with zipfile.ZipFile(self.app / self.base[1], 'x') as app:
            for name in (gate.SHELL, 'node/node.exe', 'control/python/python.exe'):
                app.writestr(name, versioned_pe(self.version) if name == gate.SHELL else b'MZinert')
            app.writestr('cards/strata-cards.exe', versioned_pe('0.1.0'))
            app.writestr('host/package.json', json.dumps({'version': self.version}))
            app.writestr('host/server/index.mjs', b'host')
            app.writestr('host/dist/index.html', b'UI')
            app.writestr('control/VERSION', self.version)
        self.app_hashes = {name: digest((self.app / name).read_bytes()) for name in self.base}
        receipt = gate.checksum_rows(self.app_hashes)
        (self.app / gate.SUMS).write_bytes(receipt)
        self.app_pin = digest(receipt)
        self.components = tuple(self.root / shape for shape in gate.GEOMETRIES)
        self.pins = []
        for folder, shape in zip(self.components, gate.GEOMETRIES, strict=True):
            folder.mkdir()
            contents = self.component(shape)
            for name, body in contents.items():
                (folder / name).write_bytes(body)
            self.pins.append(digest(contents[gate.COMPONENT_JSON]))
        self.output = self.root / 'bundle'

    def component(self, shape, windows=True, commit=None, alter_dll=False):
        commit = commit or self.commit
        q4 = shape == 'q4_lite'
        exe = 'strata.exe' if windows else 'strata'
        contents = {exe: (b'MZ' if windows else b'\x7fELF') + shape.encode()}
        recipe = dict(flags=dict(STRATA_GEOMETRY=shape),
                      families=sorted(gate.FAMILIES | ({shape} if q4 else set())))
        record = dict(version=self.version, sha256=digest(contents[exe]), sourceCommit=commit)
        if windows:
            for dll in gate.CUDA_DLLS:
                contents[dll] = b'MZ' + dll.encode() + (b'changed' if alter_dll else b'')
            record.update(entrypoint=exe, recipe=dict(recipe, cudaToolkit='13.5', cudaArchs='86;120',
                          nativeOnly=True, autoAcquire=False, externalDependencies=False),
                          linkProvenance=dict(complete=True, ggml=False, llamaCpp=False, mmq=False,
                                              inputs=[dict(name='build/fixture.obj', sha256='1' * 64)]))
            contents['native-build.json'] = json.dumps(record).encode()
        else:
            for so in ('libcudart.so.13', 'libcublas.so.13', 'libcublasLt.so.13'):
                contents[so] = b'\x7fELF' + so.encode()
            contents['SYSTEM-LIBS.txt'] = b'libc.so.6\n'
            record.update(**recipe, geometry=shape, archs='86-real;120-real', nvcc='release 13.5, fixture')
            contents['BUILD.json'] = json.dumps(record).encode()
        manifest = dict(id='strata-q4-lite' if q4 else 'strata-engine', version=self.version,
                        backend='cuda', variant='cuda13', platform=('windows' if windows else 'linux') + '-x86_64',
                        archs=['sm_86', 'sm_120'], build_id=commit, entrypoint=exe, signature=None,
                        files=[dict(path=name, bytes=len(body), sha256=digest(body)) for name, body in contents.items()])
        if q4:
            manifest.update(shape=shape, features=sorted(gate.Q4_FEATURES))
        contents[gate.COMPONENT_JSON] = json.dumps(manifest).encode()
        return contents

    def build(self, dry_run=False):
        return gate.build_all_in_one(self.output, self.declaration, self.app, self.app_pin, self.components,
                                     tuple(self.pins), dry_run)

    def write_linux(self, path, shape, *, mode=0o755, commit=None):
        with tarfile.open(path, 'w:gz') as archive:
            for name, body in self.component(shape, windows=False, commit=commit).items():
                member = tarfile.TarInfo(name)
                member.size = len(body)
                member.mode = mode if name == 'strata' else 0o644
                archive.addfile(member, io.BytesIO(body))

    def windows_profile(self) -> tuple[str, ...]:
        standalone = f'Strata-glimmer-{self.tag}-windows-x64-cuda135.exe'
        self.data.update(manual_profile='windows-cuda135-glimmer', additional_assets=[self.extra[0], standalone])
        self.declaration.write_text(json.dumps(self.data), encoding='utf-8')
        return (*self.base, self.extra[0], standalone)

    def test_unified_windows_requires_exact_aio_and_both_approvals(self):
        self.windows_profile()
        self.data.update(manual_profile='windows-cuda135-unified', additional_assets=[self.extra[0]])
        expected = (*self.base, self.extra[0])
        self.assertEqual(gate.contract(self.data, self.tag, candidate=True), expected)
        approved = dict(self.data, windows_qualified=True, additional_assets_qualified=True)
        self.assertEqual(gate.contract(approved, self.tag), expected)
        for change in (dict(windows_qualified=False), dict(additional_assets_qualified=False),
                       dict(additional_assets=[]), dict(additional_assets=list(self.extra)),
                       dict(manual_profile='windows-cuda135-glimmer')):
            with self.subTest(change=change), self.assertRaises(ValueError):
                gate.contract(dict(approved, **change), self.tag)

    def test_windows_only_requires_explicit_profile_and_distinct_approvals(self) -> None:
        names = self.windows_profile()
        self.assertEqual(gate.contract(self.data, self.tag, candidate=True), names)
        approved = dict(self.data, windows_qualified=True, additional_assets_qualified=True)
        self.assertEqual(gate.contract(approved, self.tag), names)
        for key in ('manual_profile', 'additional_assets', 'windows_qualified', 'additional_assets_qualified'):
            bad = dict(approved)
            del bad[key]
            with self.subTest(missing=key), self.assertRaises(ValueError):
                gate.contract(bad, self.tag, candidate=True)
        for change in (dict(windows_qualified=False), dict(additional_assets_qualified=False),
                       dict(manual_profile=None), dict(manual_profile='windows'), dict(manual_profile=True),
                       dict(additional_assets=list(self.extra)), dict(additional_assets=[names[2]]),
                       dict(additional_assets=[names[3], names[2]]), dict(additional_assets=[names[2]] * 2),
                       dict(additional_assets=[names[2], names[3].replace(self.version, '0.12.7')]),
                       dict(control_version='0.16.0'), dict(terminal_version='0.16.0')):
            with self.subTest(change=change), self.assertRaises(ValueError):
                gate.contract(dict(approved, **change), self.tag)

    def stage_windows(self, *, unified=False) -> tuple[str, ...]:
        names = self.windows_profile()
        if unified:
            self.data.update(manual_profile='windows-cuda135-unified', additional_assets=[self.extra[0]])
            self.declaration.write_text(json.dumps(self.data), encoding='utf-8')
            names = names[:3]
        with zipfile.ZipFile(self.app / self.base[1], 'a') as app:
            for path in ('strata.py', 'strata_cli/__init__.py', 'strata_cli/launch/__init__.py',
                         'strata_control/__init__.py', 'serve/server.py'):
                app.writestr('control/' + path, b'pass')
            app.writestr('control/BUNDLE.json', json.dumps(dict(version=self.version, component='strata-control',
                          target='windows-x86_64', acquires_at_runtime=False, schema_version=1)))
        self.app_hashes[self.base[1]] = digest((self.app / self.base[1]).read_bytes())
        receipt = gate.checksum_rows(self.app_hashes)
        (self.app / gate.SUMS).write_bytes(receipt)
        self.app_pin = digest(receipt)
        self.assertEqual(self.build(dry_run=True), (names[2], ''))
        self.assertEqual(self.build()[0], names[2])
        for name in self.base:
            (self.output / name).write_bytes((self.app / name).read_bytes())
        if not unified:
            (self.output / names[3]).write_bytes(glimmer_pe(self.version, self.commit))
        return names

    def pin_windows(self, names: tuple[str, ...]) -> str:
        content = gate.checksum_rows({name: digest((self.output / name).read_bytes()) for name in names})
        (self.output / gate.SUMS).write_bytes(content)
        return digest(content)

    def test_windows_only_stage_and_cli_receipt(self) -> None:
        names = self.stage_windows()
        pin = self.pin_windows(names)
        gate.verify(self.output, pin, names)
        approved = dict(self.data, windows_qualified=True, additional_assets_qualified=True)
        self.declaration.write_text(json.dumps(approved), encoding='utf-8')
        frozen = self.root / f'hakua-{self.tag}.SHA256SUMS'
        frozen.write_bytes((self.output / gate.SUMS).read_bytes())
        command = ['gate', str(self.output), '--manifest', str(self.declaration), '--tag', self.tag, '--sums-sha256', pin]
        with patch.object(sys, 'argv', command):
            gate.main()
        with self.assertRaisesRegex(ValueError, 'pin'):
            gate.verify(self.output, '0' * 64, names)
        for source in (self.base[0], self.base[1]):
            (self.output / names[3]).write_bytes((self.output / source).read_bytes())
            with self.subTest(substitute=source), self.assertRaises(ValueError):
                gate.verify(self.output, self.pin_windows(names), names)

    def test_windows_only_checks_identity_even_if_receipt_is_recomputed(self) -> None:
        names = self.stage_windows()
        for replacement in (glimmer_pe('0.12.7', self.commit), glimmer_pe(self.version, 'b' * 40),
                            glimmer_pe(self.version, self.commit, x64=False),
                            glimmer_pe(self.version, self.commit, filename='strata-desktop.exe'),
                            versioned_pe(self.version) + glimmer_pe(self.version, self.commit)):
            (self.output / names[3]).write_bytes(replacement)
            with self.assertRaises(ValueError):
                gate.verify(self.output, self.pin_windows(names), names)
        (self.output / names[3]).write_bytes(glimmer_pe(self.version, self.commit))
        (self.output / names[2]).write_bytes((self.output / names[1]).read_bytes())
        with self.assertRaises(ValueError):
            gate.verify(self.output, self.pin_windows(names), names)

    def test_portable_requires_renderer_even_with_recomputed_receipt(self) -> None:
        names = self.stage_windows()
        archive = self.output / names[1]
        renderer = 'cards/strata-cards.exe'
        with zipfile.ZipFile(archive) as app:
            contents = {name: app.read(name) for name in app.namelist() if name != renderer}
        malformed_offset = b'MZ' + bytes(58) + struct.pack('<I', 0xffffffff)
        for body in (None, b'broken', b'MZ', malformed_offset, versioned_pe('0.1.0', x64=False)):
            with self.subTest(renderer_size=None if body is None else len(body)):
                with zipfile.ZipFile(archive, 'w') as app:
                    for name, data in contents.items():
                        app.writestr(name, data)
                    if body is not None:
                        app.writestr(renderer, body)
                pin = self.pin_windows(names)
                with self.assertRaisesRegex(ValueError, 'portable app is incomplete|card renderer'):
                    gate.verify(self.output, pin, names)

    def test_windows_only_requires_bundled_cli(self) -> None:
        self.windows_profile()
        with self.assertRaisesRegex(ValueError, 'CLI'):
            self.build(dry_run=True)
        self.assertFalse(self.output.exists())
        names = self.stage_windows()
        # A correct receipt for a damaged Terminal still cannot qualify.
        archive = self.output / names[1]
        with zipfile.ZipFile(archive) as app:
            contents = {name: app.read(name) for name in app.namelist() if name != 'control/strata.py'}
        with zipfile.ZipFile(archive, 'w') as app:
            for name, data in contents.items():
                app.writestr(name, data)
        with self.assertRaisesRegex(ValueError, 'CLI'):
            gate.verify(self.output, self.pin_windows(names), names)

    def inspect_workflow(self, *, success: bool = True) -> None:
        """Run only the tag workflow's isolated, data-only archive check against inert fixtures."""
        source = (gate.ROOT / '.github/workflows/hakua-tag.yml').read_text(encoding='utf-8')
        marker = "env -u GH_TOKEN python3 -I -B - <<'PY'\n"
        self.assertEqual(source.count(marker), 1)
        body, sep, _ = source.split(marker)[1].partition('\n          PY\n')
        self.assertTrue(sep)
        env = {k: os.environ[k] for k in ('SYSTEMROOT', 'WINDIR') if k in os.environ}
        result = subprocess.run([sys.executable, '-I', '-B', '-c', textwrap.dedent(body)], cwd=self.root,
                                env=env, capture_output=True, timeout=120, text=True)
        self.assertEqual(result.returncode == 0, success, result.stderr)

    def test_unified_windows_archive_and_tag_inspection(self):
        self.output = self.root / 'files'
        names = self.stage_windows(unified=True)
        gate.verify(self.output, self.pin_windows(names), names)
        self.inspect_workflow()
        (self.output / names[2]).write_bytes(b'invalid archive')
        with self.assertRaises((ValueError, zipfile.BadZipFile)):
            gate.verify(self.output, self.pin_windows(names), names)
        self.inspect_workflow(success=False)

    def test_tag_inspection_windows_only(self) -> None:
        self.output = self.root / 'files'
        names = self.stage_windows()
        self.inspect_workflow()
        (self.output / names[3]).write_bytes(glimmer_pe(self.version, 'f' * 40))
        self.inspect_workflow(success=False)

    def test_distinct_explicit_approval(self):
        names = (*self.base, *self.extra)
        self.assertEqual(gate.contract(self.data, self.tag, candidate=True), names)
        qualified = dict(self.data, windows_qualified=True)
        with self.assertRaisesRegex(ValueError, 'additional assets not qualified'):
            gate.contract(qualified, self.tag)
        self.assertEqual(gate.contract(dict(qualified, additional_assets_qualified=True), self.tag), names)
        for bad in [dict(additional_assets_qualified=1), dict(additional_assets_qualified='true'),
                    dict(additional_assets=[]), dict(additional_assets=[*self.extra, 'unexpected']),
                    dict(additional_assets=[self.extra[0]] * 3), dict(engine_version='0.12.7')]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                gate.contract(dict(qualified, **bad), self.tag, candidate=True)
        del qualified['additional_assets']
        with self.assertRaises(ValueError):
            gate.contract(qualified, self.tag, candidate=True)

    def test_picture_reader_requires_matching_binary_and_stamp(self):
        self.assertEqual(gate.reader_members({}), set())
        self.assertEqual(gate.reader_members(gate.WINDOWS_READER), {'BUILD.json', 'strata-vision.exe'})
        for name in gate.WINDOWS_READER:
            damaged = gate.WINDOWS_READER.copy()
            del damaged[name]
            with self.assertRaisesRegex(ValueError, 'picture reader'):
                gate.reader_members(damaged)
            damaged[name] = (gate.WINDOWS_READER[name][0], '0' * 64)
            with self.assertRaisesRegex(ValueError, 'picture reader'):
                gate.reader_members(damaged)

    def test_single_click_extracts_both_complete_component_layouts(self):
        self.assertEqual(self.build(dry_run=True), (self.extra[0], ''))
        self.assertFalse(self.output.exists())
        name, sha = self.build()
        self.assertEqual(name, self.extra[0])
        self.assertEqual(sha, digest((self.output / name).read_bytes()))
        extracted = self.root / 'extracted'
        target = self.root / 'portable'
        with zipfile.ZipFile(self.output / name) as bundle:
            self.assertEqual(len([p for p in bundle.namelist() if p.endswith('.dll')]), 3)
            self.assertIn('Start-Strata.cmd', bundle.namelist())
            bundle.extractall(extracted)
        with zipfile.ZipFile(extracted / self.base[1]) as portable:
            portable.extractall(target)
        with patch.object(sys, 'executable', str(target / 'control/python/python.exe')):
            runpy.run_path(str(extracted / 'prepare.py'))
        self.assertTrue((target / 'AIO-READY').is_file())
        for source, destination in zip(self.components, gate.component_dirs(self.version), strict=True):
            self.assertEqual(gate.file_hashes(gate.inventory(source)), gate.file_hashes(gate.inventory(target / destination)))
        with self.assertRaises(ValueError):
            self.build()

    def test_wrong_pin_or_component_rejected_before_writing(self):
        originals = list(self.pins)
        self.pins.reverse()
        with self.assertRaises(ValueError):
            self.build()
        self.pins = originals
        changed = self.component('q4_lite', alter_dll=True)
        self.pins[1] = digest(changed[gate.COMPONENT_JSON])
        for name, body in changed.items():
            (self.components[1] / name).write_bytes(body)
        with self.assertRaisesRegex(ValueError, 'CUDA DLL'):
            self.build()
        self.assertFalse(self.output.exists())

    def test_repacked_launcher_refused_even_with_updated_inner_hash(self):
        name, _ = self.build()
        with zipfile.ZipFile(self.output / name) as bundle:
            files = {entry: bundle.read(entry) for entry in bundle.namelist() if entry != gate.SUMS}
        files['Start-Strata.cmd'] = b'changed'
        files[gate.SUMS] = gate.checksum_rows({k: digest(v) for k, v in files.items()})
        path = self.root / 'repacked.zip'
        with zipfile.ZipFile(path, 'x') as altered:
            for member, data in files.items():
                altered.writestr(member, data)
        with self.assertRaisesRegex(ValueError, 'startup files'):
            gate.verify_all_in_one(path, self.version, self.app_hashes)

    def test_strict_combined_release_and_replaced_tar(self):
        self.output = self.root / 'files'
        if os.name == 'nt':
            # Windows chmod cannot set Unix execute bits. Give only the fixture
            # programs the metadata they would have on the Ubuntu builder.
            gettarinfo = tarfile.TarFile.gettarinfo

            def fixture_info(archive, *args, **kwargs):
                info = gettarinfo(archive, *args, **kwargs)
                if info.name in {'node/node', 'control/python/bin/python3', 'control/python/bin/python3.12'}:
                    info.mode = 0o755
                return info

            self.enterContext(patch.object(tarfile.TarFile, 'gettarinfo', fixture_info))
        self.build()
        stage = self.output
        for name in self.base:
            (stage / name).write_bytes((self.app / name).read_bytes())
        for name, geometry in zip(self.extra[1:3], gate.GEOMETRIES, strict=True):
            self.write_linux(stage / name, geometry)
        files = {'host/package.json': json.dumps({'version': self.version}), 'host/server/index.mjs': 'host',
                 'host/dist/index.html': 'UI', 'control/VERSION': self.version, 'control/COMMIT': self.commit,
                 'control/BUNDLE.json': json.dumps({'version': self.version, 'target': 'linux-x86_64'}),
                 'control/strata.py': 'cli', 'node/node': 'node', 'control/python/bin/python3': 'wrapper',
                 'control/python/bin/python3.12': 'python', 'node/LICENSE': 'license', 'LICENSE': 'license'}
        for name, body in files.items():
            path = self.root / 'app-linux' / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(body, encoding='utf-8')
            path.chmod(0o755)
        linux = self.root / 'ubuntu'
        with patch.object(build_ubuntu, 'application_files', return_value=[
                (name, self.root / 'app-linux' / name) for name in files]), patch.object(gate, 'ROOT', self.root):
            (self.root / 'VERSION').write_text(self.version, encoding='utf-8')
            build_ubuntu.build(self.root, [stage / name for name in self.extra[1:3]], linux, self.commit)
        (linux / self.extra[-1]).rename(stage / self.extra[-1])
        names = (*self.base, *self.extra)
        def verify():
            receipt = gate.checksum_rows({name: digest((stage / name).read_bytes()) for name in names})
            (stage / gate.SUMS).write_bytes(receipt)
            gate.verify(stage, digest(receipt), names)
        verify()
        self.inspect_workflow()
        for opts in (dict(shape='flash_next'),dict(shape='q4_lite', mode=0o644),dict(shape='q4_lite', commit='b' * 40)):
            self.write_linux(stage / names[-2], **opts)
            with self.subTest(opts=opts), self.assertRaises(ValueError):
                verify()
        self.write_linux(stage / names[-2], 'q4_lite')
        with tarfile.open(stage / names[-1], 'w:gz') as archive:
            archive.add(self.root / 'app-linux' / 'node/node', arcname='node/node')
        with self.assertRaisesRegex(ValueError, 'incomplete Ubuntu app'):
            verify()


if __name__ == '__main__':
    unittest.main()
