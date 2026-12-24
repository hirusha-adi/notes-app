"""Start the built image with disposable mounts and login, then test a credential rotation."""
import base64
import json
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import tempfile
import urllib.error
import urllib.request
from urllib.parse import urlencode

SERVICE = 'hirusha-notes-app'
ORIGIN = 'https://notes.example.org'
WEBHOOK = 'https://discord.com/api/webhooks/123456789012345678/' + 'a' * 68

options = subprocess.check_output(['docker', 'info', '--format', '{{json .SecurityOptions}}'], text=True)
rootless = 'name=rootless' in (json.loads(options) or [])
if not rootless and os.getuid() != 1000:
    raise SystemExit("Run this fixture as UID 1000 when using a rootful Docker daemon.")
user = '0:0' if rootless else '1000:1000'

checkout = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    data, gh, config = root / 'workspaces', root / 'gh', root / '.env'
    data.mkdir(mode=0o700)
    gh.mkdir(mode=0o700)
    dummy = gh / 'vesper-keyring-token'
    dummy.write_text('fake-keyring-session\n')
    dummy.chmod(0o600)
    env = dict(os.environ, NOTES_ENV_FILE=str(config), NOTES_DATA_DIR=str(data), NOTES_GH_DIR=str(gh),
               NOTES_CONTAINER_USER=user)
    project = 'vesper-test-' + secrets.token_hex(5)
    network = project + '_private'
    # Keep the reverse proxy's real network separate from this disposable
    # service. Only the fixture publishes a random host port on loopback.
    override = root / 'test.json'
    override.write_text(json.dumps({
        'services': {SERVICE: {
            'ports': ['127.0.0.1:0:8080'],
            # Intercept webhook delivery inside the fixture process. Keep the
            # destination on loopback even if interception stops working.
            'extra_hosts': {'discord.com': '127.0.0.1'},
            'command': ['node', '--import=file:///fixture.mjs', 'web/server/index.mjs'],
            'volumes': [{
                'type': 'bind', 'source': str(checkout / 'web/tests/discord-stub.mjs'),
                'target': '/fixture.mjs', 'read_only': True, 'bind': {'create_host_path': False}
            }]
        }},
        'networks': {'intranet_1': {'external': False, 'name': network}}
    }))

    def compose(*args, production=False):
        cmd = ['docker', 'compose', '--project-name', project, '--env-file', str(config), '-f', 'compose.yaml']
        if not production:
            cmd.extend(['-f', str(override)])
        return subprocess.check_output([*cmd, *args], cwd=checkout, env=env, text=True).strip()

    config.touch(mode=0o600)
    base = json.loads(compose('config', '--format', 'json', production=True))
    assert set(base['services']) == {SERVICE}
    service = base['services'][SERVICE]
    assert service['user'] == user
    assert set(service['security_opt']) & {'no-new-privileges:true', 'no-new-privileges=true'}
    assert 'ALL' in service['cap_drop'] and service['read_only']
    assert '/fixture.mjs' not in json.dumps(service)
    assert not service.get('ports') and list(map(str, service['expose'])) == ['8080']
    assert set(service['networks']) == {'intranet_1'} and base['networks']['intranet_1']['external']
    fixture = json.loads(compose('config', '--format', 'json'))['networks']['intranet_1']
    assert not fixture.get('external') and fixture['name'] == network

    # Exercise the actual daemon detection without reading or changing a
    # developer's login file, Compose project or external proxy network.
    shutil.copy2(checkout / 'deploy.sh', root)
    shutil.copy2(checkout / 'compose.yaml', root)
    launch_env = dict(env, COMPOSE_PROJECT_NAME=project, COMPOSE_FILE='compose.yaml:test.json')
    del launch_env['NOTES_CONTAINER_USER']

    def launch(password):
        config.write_text(f"NOTES_USERNAME=demo\nNOTES_PASSWORD='{password}'\n"
                          f"NOTES_DISCORD_WEBHOOK_URL={WEBHOOK}\nNOTES_GITHUB_REPOSITORIES=example/notes\n"
                          f"NOTES_PUBLIC_ORIGIN={ORIGIN}\nNOTES_COOKIE_SECURE=true\n")
        config.chmod(0o600)
        subprocess.run(['sh', './deploy.sh', '--no-build'], cwd=root, env=launch_env, check=True)
        address = compose('port', SERVICE, '8080')
        assert address.startswith('127.0.0.1:')
        return 'http://' + address

    cookie, token = '', ''

    def request(op, status=200, **payload):
        global cookie, token
        # Simulate the proxy's private HTTP hop, preserving the browser's HTTPS origin.
        req = urllib.request.Request(url + '/api/' + op, json.dumps(payload).encode(),
            {'Content-Type': 'application/json', 'Origin': ORIGIN, 'Cookie': cookie, 'X-Vesper': token})
        try:
            with urllib.request.urlopen(req, timeout=15) as response:
                result = json.load(response)
                assert response.status == status
                if op == 'login':
                    assert 'Set-Cookie' not in response.headers and 'token' not in result
                    assert result['challenge'] and result['expiresInMs'] > 0
                if op == 'verify':
                    cookie, *attributes = response.headers['Set-Cookie'].split('; ')
                    assert cookie.startswith('__Host-vesper=')
                    assert {'Secure', 'HttpOnly', 'Path=/', 'SameSite=Strict'} <= set(attributes)
                    token = result['token']
                return result
        except urllib.error.HTTPError as error:
            assert error.code == status, (op, error.code, error.read())

    def sign_in(password):
        challenge = request('login', 202, username='demo', password=password)['challenge']
        request('workspaces', 401)
        code = compose('exec', '-T', SERVICE, 'cat', '/tmp/fixture-code')
        request('verify', challenge=challenge, code=code)
        request('verify', 410, challenge=challenge, code=code)

    try:
        password = 'fixture $ # ' + secrets.token_hex(10)
        url = launch(password)
        assert compose('exec', '-T', SERVICE, 'node', '-p', 'process.getuid()+":"+process.getgid()') == user
        status = compose('exec', '-T', SERVICE, 'cat', '/proc/1/status').splitlines()
        assert any(line.split() == ['NoNewPrivs:', '1'] for line in status)
        compose('exec', '-T', SERVICE, 'test', '-r', '/run/gh/vesper-keyring-token')
        # Reach the same DNS name and internal port used by the reverse proxy.
        compose('exec', '-T', SERVICE, 'node', '-e',
                f"fetch('http://{SERVICE}:8080/healthz').then(r=>process.exit(r.ok?0:1))")
        assert 'Sign in' in urllib.request.urlopen(url).read().decode()
        request('workspaces', 401)
        sign_in(password)
        workspace = request('workspaces')[0]
        request('action', 400, workspace=workspace, action='setOrigin', argument='https://github.com/example/other')
        opened = request('open', name=workspace)
        assert opened['hostDirectory'] == str(data / workspace)
        assert not opened['settings']['git/autoCommit'] and not opened['settings']['git/pushEnabled']
        note = dict(workspace=workspace, path='Test.md')
        request('create', **note)
        rev = request('read', **note)['revision']
        rev = request('save', **note, text='First draft', revision=rev)['revision']
        request('save', **note, text='From Docker', revision=rev, checkpoint=True)
        version = request('localHistory', **note)['versions'][0]['id']
        assert not request('history', workspace=workspace)['commits']
        png = base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=')
        headers = {'Origin': ORIGIN, 'Cookie': cookie, 'X-Vesper': token, 'Content-Type': 'application/octet-stream'}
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
        assert (data / workspace / 'Test.md').stat().st_uid == os.getuid()
        assert (data / workspace / '.git').is_dir()
        print(f'Container {user}, host UID {os.getuid()}, mounted checkout, image, commit and backup OK')
        replacement = 'rotated fixture ' + secrets.token_hex(10)
        url = launch(replacement)
        request('workspaces', 401)
        request('login', 401, username='demo', password=password)
        sign_in(replacement)
        assert request('read', **note)['text'] == 'From Docker'
        assert request('localPreview', **note, id=version)['text'] == 'First draft'
        history = request('history', workspace=workspace)
        assert history['copies'] and len(history['commits']) == 1
        print('Per-file history survived container recreation and Git remained manual')
        print('Credential rotation, Discord verification, repository policy, session invalidation and persistent data OK')
    except Exception:
        print(compose('logs', '--tail', '30', SERVICE))
        raise
    finally:
        if config.exists():
            compose('down')
