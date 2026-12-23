"""Start the built image with disposable mounts and login, then test a credential rotation."""
import base64
import json
import os
from pathlib import Path
import secrets
import subprocess
import tempfile
import urllib.error
import urllib.request
from urllib.parse import urlencode

if os.getuid() != 1000:
    raise SystemExit("Run this fixture as UID 1000 to match the production Compose service.")

checkout = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    data, gh, config = root / 'workspaces', root / 'gh', root / '.env'
    data.mkdir()
    gh.mkdir()
    env = dict(os.environ, NOTES_ENV_FILE=str(config), NOTES_DATA_DIR=str(data), NOTES_GH_DIR=str(gh),
               NOTES_PORT='0', NOTES_LISTEN='127.0.0.1')
    project = 'vesper-test-' + secrets.token_hex(5)

    def compose(*args):
        cmd = ['docker', 'compose', '--project-name', project, '--env-file', str(config), *args]
        return subprocess.check_output(cmd, cwd=checkout, env=env, text=True).strip()

    def launch(password):
        config.write_text(f"NOTES_USERNAME=demo\nNOTES_PASSWORD='{password}'\nNOTES_COOKIE_SECURE=false\n")
        config.chmod(0o600)
        compose('up', '-d', '--no-build', '--force-recreate', '--wait', '--wait-timeout', '90')
        address = compose('port', 'notes', '8080')
        assert address.startswith('127.0.0.1:')
        return 'http://' + address

    cookie, token = '', ''

    def request(op, status=200, **payload):
        global cookie, token
        req = urllib.request.Request(url + '/api/' + op, json.dumps(payload).encode(),
            {'Content-Type': 'application/json', 'Origin': url, 'Cookie': cookie, 'X-Vesper': token})
        try:
            with urllib.request.urlopen(req, timeout=15) as response:
                result = json.load(response)
                assert response.status == status
                if op == 'login':
                    cookie = response.headers['Set-Cookie'].split(';')[0]
                    token = result['token']
                return result
        except urllib.error.HTTPError as error:
            assert error.code == status, (op, error.code, error.read())

    try:
        password = 'fixture $ # ' + secrets.token_hex(10)
        url = launch(password)
        assert 'Sign in' in urllib.request.urlopen(url).read().decode()
        request('workspaces', 401)
        request('login', username='demo', password=password)
        workspace = request('workspaces')[0]
        assert request('open', name=workspace)['hostDirectory'] == str(data / workspace)
        note = dict(workspace=workspace, path='Test.md')
        request('create', **note)
        rev = request('read', **note)['revision']
        request('save', **note, text='From Docker', revision=rev)
        png = base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=')
        headers = {'Origin': url, 'Cookie': cookie, 'X-Vesper': token, 'Content-Type': 'application/octet-stream'}
        endpoint = url + '/api/image?'
        upload = urllib.request.Request(endpoint + urlencode(dict(note, name='map.png')), png, headers)
        with urllib.request.urlopen(upload, timeout=15) as response:
            ref = json.load(response)
        download = urllib.request.Request(endpoint + urlencode(dict(note, ref=ref)), headers=headers)
        with urllib.request.urlopen(download, timeout=15) as response:
            assert response.read() == png
        request('action', workspace=workspace, action='commit', argument='Test persistence')
        request('action', workspace=workspace, action='backup')
        assert request('history', workspace=workspace)['copies']
        assert (data / workspace / 'Test.md').read_text() == 'From Docker'
        assert (data / workspace / '.git').is_dir()
        print('UID 1000 container, mounted checkout, image, commit and backup OK')
        url = launch('new fixture')
        request('workspaces', 401)
        request('login', 401, username='demo', password=password)
        request('login', username='demo', password='new fixture')
        assert request('read', **note)['text'] == 'From Docker'
        assert request('history', workspace=workspace)['copies']
        print('Credential rotation, session invalidation and persistent data OK')
    except Exception:
        print(compose('logs', '--tail', '30', 'notes'))
        raise
    finally:
        if config.exists():
            compose('down')
