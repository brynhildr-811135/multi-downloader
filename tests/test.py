"""Testes de ponta a ponta contra um servidor local. Uso: make test"""
import hashlib, http.server, os, re, shutil, signal, ssl, subprocess, sys, tempfile, threading, time

BIN = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', 'out', 'downloader'))
DATA = os.urandom(6_000_000)
state = {'etag': '"v1"', 'drops': 0, 'data': DATA}


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def do_GET(self):
        data = state['data']
        if self.path in ('/redirect', '/dir/rel'):
            self.send_response(302)
            self.send_header('Location', '/file' if self.path == '/redirect' else '../file')
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        if self.path == '/missing':
            self.send_error(404)
            return
        m = re.match(r'bytes=(\d+)-(\d+)', self.headers.get('Range', ''))
        if_range = self.headers.get('If-Range')
        if self.path == '/norange' or (if_range and if_range != state['etag']):
            m = None
        a, b = (int(m[1]), int(m[2])) if m else (0, len(data) - 1)
        body = data[a:b + 1]
        self.send_response(206 if m else 200)
        if m:
            self.send_header('Content-Range', f'bytes {a}-{b}/{len(data)}')
        self.send_header('ETag', state['etag'])
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        try:
            if self.path == '/flaky' and len(body) > 1 and state['drops'] < 6:
                state['drops'] += 1
                self.wfile.write(body[:len(body) // 2])
                self.close_connection = True
            elif self.path == '/slow':
                for i in range(0, len(body), 50_000):
                    self.wfile.write(body[i:i + 50_000])
                    time.sleep(0.1)
            else:
                self.wfile.write(body)
        except OSError:
            pass


def serve(tls_dir=None):
    srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H)
    srv.handle_error = lambda *a: None
    if tls_dir:
        cert, key = os.path.join(tls_dir, 'c.pem'), os.path.join(tls_dir, 'k.pem')
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes',
                        '-days', '1', '-subj', '/CN=127.0.0.1',
                        '-addext', 'subjectAltName=IP:127.0.0.1',
                        '-keyout', key, '-out', cert], check=True, capture_output=True)
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(cert, key)
        srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return f"{'https' if tls_dir else 'http'}://127.0.0.1:{srv.server_port}"


def run(*args, env=None):
    return subprocess.run([BIN, *args], capture_output=True, text=True, timeout=90,
                          env={**os.environ, **(env or {})})


def same(path, data=DATA):
    with open(path, 'rb') as f:
        return f.read() == data


def check(name, cond, result=None):
    print(('ok   ' if cond else 'FAIL ') + name)
    if not cond:
        if result:
            print(result.stdout[-500:], result.stderr[-500:])
        sys.exit(1)


def interrupt(url, out, sig):
    p = subprocess.Popen([BIN, url, out, '4'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.6)
    p.send_signal(sig)
    return p.wait(timeout=60)


def resumed(r):
    m = re.search(r'Resuming: (\d+) bytes', r.stdout)
    return bool(m) and int(m[1]) > 0


tmp = tempfile.mkdtemp()
try:
    base, tls = serve(), serve(tmp)
    out = lambda n: os.path.join(tmp, n)

    for name in ('file', 'redirect', 'dir/rel', 'norange', 'flaky'):
        o = out(name.replace('/', '_'))
        r = run(f'{base}/{name}', o, '4')
        check(name, r.returncode == 0 and same(o) and not os.path.exists(o + '.part'), r)

    r = run(f'{base}/missing', out('m'))
    check('404 falha sem criar arquivo', r.returncode == 1 and not os.path.exists(out('m')), r)

    for label, sig in (('Ctrl+C e resume', signal.SIGINT), ('kill -9 e resume', signal.SIGKILL)):
        o = out(f's{int(sig)}')
        code = interrupt(f'{base}/slow', o, sig)
        check(label + ': interrompeu', code != 0 and os.path.exists(o + '.part.meta'))
        r = run(f'{base}/slow', o)
        check(label, r.returncode == 0 and resumed(r) and same(o), r)

    o = out('changed')
    interrupt(f'{base}/slow', o, signal.SIGINT)
    state['etag'], state['data'] = '"v2"', os.urandom(len(DATA))
    r = run(f'{base}/slow', o, '4')
    check('arquivo mudou: recomeça do zero',
          r.returncode == 0 and 'starting over' in r.stdout and same(o, state['data']), r)
    state['etag'], state['data'] = '"v1"', DATA

    good = hashlib.sha256(DATA).hexdigest()
    r = run('--sha256', good, f'{base}/file', out('h1'))
    check('sha256 correto', r.returncode == 0 and same(out('h1')), r)
    r = run('--sha256', '0' * 64, f'{base}/file', out('h2'))
    check('sha256 errado', r.returncode == 1 and not os.path.exists(out('h2')), r)

    r = run(f'{tls}/file', out('t1'))
    check('certificado não confiável é recusado', r.returncode == 1, r)
    r = run(f'{tls}/file', out('t2'), env={'SSL_CERT_FILE': os.path.join(tmp, 'c.pem')})
    check('HTTPS com certificado confiável', r.returncode == 0 and same(out('t2')), r)
    r = run('--insecure', f'{tls}/file', out('t3'))
    check('HTTPS com --insecure', r.returncode == 0 and same(out('t3')), r)
finally:
    shutil.rmtree(tmp)
