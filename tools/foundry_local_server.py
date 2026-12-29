# Runs a model through Foundry Local (Microsoft's local runtime for ONNX Runtime models) as an OpenAI-compatible server
# on 127.0.0.1:5272, where Termi-nous's AI Assistant looks for one, alongside Ollama's and LM Studio's. Needs Python
# 3.11 or later and Foundry Local's SDK:
#
#   pip install foundry-local-sdk
#   python tools\foundry_local_server.py                     (qwen2.5-0.5b, small and quick, on the CPU)
#   python tools\foundry_local_server.py phi-4-mini --gpu    (another model, on the GPU or NPU if there is one)
#   python tools\foundry_local_server.py --list              (the models the catalog has for this PC)
#
# The model is downloaded the first time (to Foundry Local's cache), loaded, and served until Ctrl+C. With --gpu, the
# execution providers this PC can use (such as CUDA or QNN) are downloaded and registered first. While it runs, the
# script writes %APPDATA%\Termi-nous\foundry-local.json with the listening address and loaded model id, so Termi-nous
# picks the loaded model by default instead of the first entry in Foundry Local's catalog.
import argparse
import json
import os
import signal
import sys
import time
from urllib.parse import urlsplit

URL = 'http://127.0.0.1:5272'


def device_of(model):
    runtime = getattr(model.info, 'runtime', None)
    device = getattr(runtime, 'device_type', None)
    return str(getattr(device, 'name', device or '')).upper()


def state_path():
    appdata = os.environ.get('APPDATA')
    if not appdata:
        return None
    return os.path.join(appdata, 'Termi-nous', 'foundry-local.json')


def write_state(path, url, model_id):
    if not path:
        return False
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + '.tmp'
    with open(tmp, 'w', encoding='utf-8') as f:
        json.dump({'url': url, 'model': model_id}, f)
    os.replace(tmp, path)
    return True


def remove_state(path):
    if not path:
        return
    try:
        os.remove(path)
    except OSError:
        pass


def _stop_signal(signum, frame):
    raise KeyboardInterrupt


def main():
    parser = argparse.ArgumentParser(description='Serve a Foundry Local model for Termi-nous\'s AI Assistant.')
    parser.add_argument('model', nargs='?', default='qwen2.5-0.5b', help='the model\'s alias (default qwen2.5-0.5b)')
    parser.add_argument('--gpu', action='store_true', help='the GPU or NPU variant, if the model has one')
    parser.add_argument('--list', action='store_true', help='list the catalog\'s models and stop')
    parser.add_argument('--url', default=URL, help='where to listen (default %s)' % URL)
    args = parser.parse_args()
    if urlsplit(args.url).hostname not in ('localhost', '127.0.0.1', '::1'):
        print('Careful: other computers can use this server too, and it asks for no password.', flush=True)

    try:
        from foundry_local_sdk import Configuration, FoundryLocalManager
    except ImportError:
        sys.exit('Foundry Local\'s SDK is missing: pip install foundry-local-sdk')

    signal.signal(signal.SIGTERM, _stop_signal)
    if hasattr(signal, 'SIGBREAK'):
        signal.signal(signal.SIGBREAK, _stop_signal)

    config = Configuration(app_name='termi-nous', web=Configuration.WebService(urls=args.url))
    FoundryLocalManager.initialize(config)
    manager = FoundryLocalManager.instance
    state = state_path()
    loaded = False
    started = False
    wrote_state = False
    model = None
    try:
        if args.list:
            for m in sorted(manager.catalog.list_models(), key=lambda m: m.alias):
                print(m.alias)
            return
        if args.gpu:
            manager.download_and_register_eps()
        model = manager.catalog.get_model(args.model)
        if model is None:
            sys.exit('The catalog has no model called %s (--list shows them).' % args.model)
        # The CPU variant unless asked otherwise: it runs anywhere, with nothing more to download.
        wanted = [v for v in model.variants if ('CPU' in device_of(v)) != args.gpu]
        if wanted:
            model.select_variant(wanted[0])
        if not model.is_cached:
            model.download(lambda p: print('\rDownloading %s: %.0f%%' % (model.id, p), end='', flush=True))
            print()
        print('Loading %s...' % model.id, flush=True)
        model.load()
        loaded = True
        manager.start_web_service()
        started = True
        urls = list(manager.urls or [args.url])
        wrote_state = write_state(state, urls[0], model.id)
        print('Serving %s at %s (Ctrl+C stops it).' % (model.id, ', '.join(urls)), flush=True)
        try:
            while True:
                time.sleep(1)
        except KeyboardInterrupt:
            pass
    finally:
        if wrote_state:
            remove_state(state)
        if started:
            try:
                manager.stop_web_service()
            except Exception:
                pass
        if loaded and model is not None:
            try:
                model.unload()
            except Exception:
                pass
        try:
            manager.close()
        except Exception:
            pass


if __name__ == '__main__':
    main()
