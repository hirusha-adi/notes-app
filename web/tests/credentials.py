"""Offline Docker smoke test. No real account, credentials or network needed."""
from pathlib import Path
import json
import subprocess
import sys
import tempfile

image = sys.argv[1] if len(sys.argv) > 1 else 'vesper-web:local'
options = subprocess.check_output(['docker', 'info', '--format', '{{json .SecurityOptions}}'], text=True)
user = '0:0' if 'name=rootless' in (json.loads(options) or []) else '1000:1000'
with tempfile.TemporaryDirectory() as temp:
    gh = Path(temp)
    config = 'github.com:\n    user: demo\n    oauth_token: fake-file-session\n    git_protocol: https\n'
    (gh / 'hosts.yml').write_text(config)
    base = ['docker', 'run', '--rm', '--network', 'none', '--memory=160m',
            '--read-only', '--tmpfs', '/tmp:rw,nosuid,noexec,nodev,size=16m,mode=1777',
            '--cap-drop=ALL', '--security-opt=no-new-privileges=true', '--user', user, '-v', temp + ':/run/gh:ro',
            '-i', image]
    for name in ('fake-file-session', 'fake-keyring-session'):
        if name == 'fake-keyring-session':
            (gh / 'vesper-keyring-token').write_text(name + '\n')
        data = subprocess.check_output(base + ['git', '-c', 'credential.interactive=false',
                                       'credential', 'fill'], input=b'protocol=https\nhost=github.com\n\n')
        assert f'password={name}'.encode() in data
        assert (gh / 'hosts.yml').read_text() == config
        print(name, 'OK')
    for protocol, host, operation in [('https', 'example.org', 'get'), ('http', 'github.com', 'get'),
                                      ('https', 'github.com', 'store'), ('https', 'github.com', 'erase')]:
        assert not subprocess.check_output(base + ['vesper-credential', operation],
                                           input=f'protocol={protocol}\nhost={host}\n\n'.encode())
    print('Non-GitHub, insecure, store and erase requests ignored')
