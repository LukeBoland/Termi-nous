# Tests for tools/foundry_local_server.py: state file lifecycle, variant selection, CLI flags and shutdown cleanup,
# using a stand-in foundry_local_sdk module so they run without downloading a model.
#
#   python tests\foundry_local_test.py
import io
import json
import os
import sys
import tempfile
import types
import unittest
from contextlib import redirect_stdout
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))

import foundry_local_server as fl  # noqa: E402


class FakeDevice:
    def __init__(self, name):
        self.name = name


class FakeVariant:
    def __init__(self, variant_id, device_name):
        self.id = variant_id
        self.info = types.SimpleNamespace(runtime=types.SimpleNamespace(device_type=FakeDevice(device_name)))


class FakeModel:
    def __init__(self, alias, variants, cached=True):
        self.alias = alias
        self.variants = list(variants)
        self.selected = self.variants[0]
        self.is_cached = cached
        self.downloaded = False
        self.loaded = False
        self.unloaded = False

    @property
    def id(self):
        return self.selected.id

    def select_variant(self, variant):
        self.selected = variant

    def download(self, cb=None):
        self.downloaded = True
        if cb:
            cb(100.0)

    def load(self):
        self.loaded = True

    def unload(self):
        self.unloaded = True


class FakeCatalog:
    def __init__(self, models):
        self._models = {m.alias: m for m in models}

    def list_models(self):
        return list(self._models.values())

    def get_model(self, alias):
        return self._models.get(alias)


class FakeManager:
    instance = None
    last_config = None

    def __init__(self, catalog, urls=None):
        self.catalog = catalog
        self.urls = urls
        self.eps_registered = False
        self.started = False
        self.stopped = False
        self.closed = False

    def download_and_register_eps(self):
        self.eps_registered = True

    def start_web_service(self):
        self.started = True

    def stop_web_service(self):
        self.stopped = True

    def close(self):
        self.closed = True


def make_fake_sdk(catalog, urls=None):
    sdk = types.ModuleType('foundry_local_sdk')

    class Configuration:
        class WebService:
            def __init__(self, urls):
                self.urls = urls

        def __init__(self, app_name, web):
            self.app_name = app_name
            self.web = web

    manager = FakeManager(catalog, urls=urls)

    class FoundryLocalManager:
        instance = None

        @staticmethod
        def initialize(config):
            FakeManager.last_config = config
            FoundryLocalManager.instance = manager

    sdk.Configuration = Configuration
    sdk.FoundryLocalManager = FoundryLocalManager
    return sdk, manager


class FoundryLocalServerTests(unittest.TestCase):
    def test_device_of(self):
        cpu = FakeVariant('m-cpu', 'cpu')
        gpu = FakeVariant('m-gpu', 'GPU')
        missing = types.SimpleNamespace(info=types.SimpleNamespace())
        self.assertEqual(fl.device_of(cpu), 'CPU')
        self.assertEqual(fl.device_of(gpu), 'GPU')
        self.assertEqual(fl.device_of(missing), '')

    def test_state_file_write_and_remove(self):
        with tempfile.TemporaryDirectory() as tmp:
            with mock.patch.dict(os.environ, {'APPDATA': tmp}):
                path = fl.state_path()
                self.assertEqual(path, os.path.join(tmp, 'Termi-nous', 'foundry-local.json'))
                self.assertTrue(fl.write_state(path, 'http://127.0.0.1:5272', 'qwen2.5-0.5b-instruct-generic-cpu:4'))
                with open(path, encoding='utf-8') as f:
                    data = json.load(f)
                self.assertEqual(data, {'url': 'http://127.0.0.1:5272', 'model': 'qwen2.5-0.5b-instruct-generic-cpu:4'})
                self.assertFalse(os.path.exists(path + '.tmp'))
                fl.remove_state(path)
                self.assertFalse(os.path.exists(path))
                # Removing again does not raise.
                fl.remove_state(path)

    def test_list_prints_sorted_aliases_and_closes(self):
        catalog = FakeCatalog([
            FakeModel('phi-4-mini', [FakeVariant('phi-4-mini-cpu', 'CPU')]),
            FakeModel('qwen2.5-0.5b', [FakeVariant('qwen2.5-0.5b-cpu', 'CPU')]),
            FakeModel('deepseek-r1', [FakeVariant('deepseek-r1-cpu', 'CPU')]),
        ])
        sdk, manager = make_fake_sdk(catalog)
        out = io.StringIO()
        with mock.patch.dict(sys.modules, {'foundry_local_sdk': sdk}):
            with mock.patch.object(sys, 'argv', ['foundry_local_server.py', '--list']):
                with redirect_stdout(out):
                    fl.main()
        self.assertEqual(out.getvalue().splitlines(), ['deepseek-r1', 'phi-4-mini', 'qwen2.5-0.5b'])
        self.assertTrue(manager.closed)
        self.assertFalse(manager.started)

    def test_serve_writes_state_selects_cpu_and_cleans_up(self):
        model = FakeModel(
            'qwen2.5-0.5b',
            [FakeVariant('qwen2.5-0.5b-gpu', 'GPU'), FakeVariant('qwen2.5-0.5b-cpu', 'CPU')],
            cached=False,
        )
        sdk, manager = make_fake_sdk(FakeCatalog([model]), urls=['http://127.0.0.1:5272'])
        seen_state = {}

        with tempfile.TemporaryDirectory() as tmp:
            expected_path = os.path.join(tmp, 'Termi-nous', 'foundry-local.json')

            def fake_sleep(_):
                with open(expected_path, encoding='utf-8') as f:
                    seen_state.update(json.load(f))
                raise KeyboardInterrupt

            out = io.StringIO()
            with mock.patch.dict(os.environ, {'APPDATA': tmp}):
                with mock.patch.dict(sys.modules, {'foundry_local_sdk': sdk}):
                    with mock.patch.object(sys, 'argv', ['foundry_local_server.py']):
                        with mock.patch.object(fl.time, 'sleep', side_effect=fake_sleep):
                            with redirect_stdout(out):
                                fl.main()

            self.assertEqual(seen_state, {'url': 'http://127.0.0.1:5272', 'model': 'qwen2.5-0.5b-cpu'})
            self.assertFalse(os.path.exists(expected_path))
            self.assertTrue(model.downloaded and model.loaded and model.unloaded)
            self.assertTrue(manager.started and manager.stopped and manager.closed)
            self.assertFalse(manager.eps_registered)

    def test_gpu_flag_registers_eps_and_selects_gpu_variant(self):
        model = FakeModel(
            'phi-4-mini',
            [FakeVariant('phi-4-mini-cpu', 'CPU'), FakeVariant('phi-4-mini-gpu', 'GPU')],
            cached=True,
        )
        sdk, manager = make_fake_sdk(FakeCatalog([model]), urls=None)
        seen_state = {}

        with tempfile.TemporaryDirectory() as tmp:
            expected_path = os.path.join(tmp, 'Termi-nous', 'foundry-local.json')

            def fake_sleep(_):
                with open(expected_path, encoding='utf-8') as f:
                    seen_state.update(json.load(f))
                raise KeyboardInterrupt

            out = io.StringIO()
            with mock.patch.dict(os.environ, {'APPDATA': tmp}):
                with mock.patch.dict(sys.modules, {'foundry_local_sdk': sdk}):
                    with mock.patch.object(sys, 'argv', ['foundry_local_server.py', 'phi-4-mini', '--gpu', '--url', 'http://127.0.0.1:5299']):
                        with mock.patch.object(fl.time, 'sleep', side_effect=fake_sleep):
                            with redirect_stdout(out):
                                fl.main()

            self.assertEqual(seen_state, {'url': 'http://127.0.0.1:5299', 'model': 'phi-4-mini-gpu'})
            self.assertFalse(os.path.exists(expected_path))
            self.assertTrue(manager.eps_registered)
            self.assertFalse(model.downloaded)
            self.assertTrue(model.loaded and model.unloaded)
            self.assertTrue(manager.started and manager.stopped and manager.closed)

    def test_unknown_model_exits_and_closes(self):
        sdk, manager = make_fake_sdk(FakeCatalog([]))
        with mock.patch.dict(sys.modules, {'foundry_local_sdk': sdk}):
            with mock.patch.object(sys, 'argv', ['foundry_local_server.py', 'missing-model']):
                with self.assertRaises(SystemExit) as ctx:
                    fl.main()
        self.assertIn('missing-model', str(ctx.exception))
        self.assertTrue(manager.closed)
        self.assertFalse(manager.started)


if __name__ == '__main__':
    unittest.main()
