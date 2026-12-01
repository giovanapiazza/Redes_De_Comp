"""Testes da revisao V2."""
from pathlib import Path
from contextlib import closing
import subprocess, tempfile, socket, time, http.client, concurrent.futures, hashlib, json, os, threading, shutil, csv, re
ROOT=Path(__file__).resolve().parents[1]
OUT = Path(os.environ.get('RESULTS_DIR', ROOT / 'results'))
OUT.mkdir(parents=True, exist_ok=True)
BINARY = Path(os.environ.get('SERVER_BINARY', ROOT / 'server')).resolve()
WORK = tempfile.TemporaryDirectory()
WEB = Path(WORK.name)
shutil.copyfile(ROOT / 'www/index.html', WEB / 'index.html')
results=[]
def check(name,fun):
    start=time.monotonic()
    try: detail=fun(); ok=True
    except Exception as ex: detail=repr(ex);ok=False
    results.append(dict(teste=name,aprovado=ok,duracao_s=round(time.monotonic()-start,4),detalhe=detail))
    print(('PASS ' if ok else 'FAIL ')+name,flush=True)
def require(v):
    assert v
class Server:
 def __init__(self,rates,cap=500000,limit=100):
    self.tmp=tempfile.TemporaryDirectory();self.path=Path(self.tmp.name)/'taxas.txt';self.path.write_text(rates)
    s=socket.socket();s.bind(('127.0.0.1',0));self.port=s.getsockname()[1];s.close()
    self.log=tempfile.TemporaryFile();self.err=tempfile.TemporaryFile()
    self.p=subprocess.Popen([str(BINARY),str(self.port),str(WEB),str(cap),str(self.path)],stdout=self.log,stderr=self.err,
                            env={**os.environ, 'FARC_MAX_REQUESTS': str(limit)})
    for _ in range(100):
        assert self.p.poll() is None
        try:
            with socket.create_connection(('127.0.0.1', self.port), timeout=.1):
                break
        except ConnectionRefusedError:
            time.sleep(.02)
    else:
        self.p.kill()
        self.p.wait()
        raise RuntimeError('Servidor não abriu a porta')
 def close(self):
    self.p.terminate();self.p.wait(timeout=5);self.log.seek(0);self.panel=self.log.read().decode();self.err.seek(0);self.errors=self.err.read().decode();self.log.close();self.err.close();self.tmp.cleanup()
    assert self.p.returncode == 0, self.errors
 def client(self,ip='127.0.0.1'):return http.client.HTTPConnection('127.0.0.1',self.port,timeout=30,source_address=(ip,0))
def config(text,cap='5000'):
 with tempfile.NamedTemporaryFile(mode='w') as f:
    f.write(text);f.flush()
    p=subprocess.run([str(BINARY),'8089',str(WEB),cap,f.name],capture_output=True,timeout=2)
    require(p.returncode!=0);return p.stderr.decode().strip()
for name,text in [('taxa zero','127.0.0.1 0\n'),('taxa negativa','127.0.0.1 -1000\n'),('IP invalido','999.1.1.1 1000\n'),('taxa nao numerica','127.0.0.1 abc\n'),('taxa fracionaria no arquivo','127.0.0.1 1.5\n'),('IP duplicado','127.0.0.1 1000\n127.0.0.1 2000\n'),('campo extra','127.0.0.1 1000 lixo\n'),('overflow numerico','127.0.0.1 99999999999999999999999999\n')]:
 check('rejeita '+name,lambda text=text:config(text))
for cap in ['0','-1','5000abc','99999999999999999999999']:
 check('rejeita capacidade '+cap,lambda cap=cap:config('',cap))
def valid():
 s=Server('# comentario\n\n127.0.0.1 2000 # taxa\n');s.close();return 'Servidor iniciou e encerrou normalmente.'
check('aceita comentarios e linhas vazias',valid)
subprocess.run(['python3', str(ROOT / 'tools/generate_images.py'), str(WEB)], check=True)
(WEB / 'teste-revisao.bin').write_bytes(b'A' * 1048576)
(WEB / 'taxa-curta.bin').write_bytes(b'B' * 262144)
shutil.copyfile(WEB / 'imagem1.bmp', WEB / 'pagina-grande.htm')
def images():
 s=Server('127.0.0.1 128000\n',128000)
 expected={n:hashlib.sha256((WEB/n).read_bytes()).hexdigest() for n in ['imagem1.bmp','imagem2.bmp']}
 def client():
  c=s.client();start=time.monotonic();total=0;c.request('GET','/');r=c.getresponse();require(r.status==200);html=r.read();sock=c.sock
  for name,digest in expected.items():
   require(name.encode() in html);c.request('GET','/'+name);r=c.getresponse();require(r.status==200);b=r.read();require(hashlib.sha256(b).hexdigest()==digest);require(c.sock is sock);total+=len(b)
  c.close();return dict(bytes=total,tempo_s=round(time.monotonic()-start,4))
 try:
  start=time.monotonic()
  with concurrent.futures.ThreadPoolExecutor(2) as pool: values=list(pool.map(lambda _:client(),range(2)))
  wall=time.monotonic()-start;return dict(clientes=values,bytes_total=sum(x['bytes'] for x in values),tempo_lote_s=round(wall,4),vazao_util_kbps=round(sum(x['bytes'] for x in values)*8/wall/1000,2),persistencia=True,sha256=True)
 finally:s.close();(OUT/'painel-imagens.txt').write_text(s.panel);(OUT/'server-imagens.log').write_text(s.errors)
check('dois clientes: HTML e duas imagens grandes, persistencia e SHA256',images)
def request(client, path, method='GET', headers=None):
    client.request(method, path, headers=headers or {})
    return client.getresponse()


def admissao():
    s = Server('127.0.0.1 2000\n127.0.0.2 3000\n', 4000)
    a, b = s.client(), s.client('127.0.0.2')
    try:
        assert request(a, '/').read()
        idle = request(b, '/')
        assert idle.status == 200 and idle.read()
        sock = a.sock
        r = request(a, '/imagem1.bmp')
        assert r.status == 200 and r.read(1)
        recusa = request(b, '/imagem1.bmp')
        assert recusa.status == 503
        recusa.read()
        same = s.client()
        try:
            assert request(same, '/', 'HEAD').status == 200
        finally:
            same.close()
        assert a.sock is sock
        r.close()
        a.close()
        for _ in range(30):
            r = request(b, '/')
            status = r.status
            r.read()
            if status == 200:
                break
            assert status == 503
            time.sleep(.05)
        assert status == 200
        return 'TCP ocioso sem reserva; mesmo IP admitido; IP distinto 503 em transferência e 200 após aborto.'
    finally:
        a.close()
        b.close()
        s.close()


check('admissão, keep-alive ocioso e liberação após aborto', admissao)


def taxas():
    s = Server('127.0.0.1 2000\n127.0.0.2 3000\n127.0.0.5 500\n127.0.0.6 1000\n', 5000)

    def lote(ips, alvo, tamanho=1048576):
        barreira = threading.Barrier(len(ips) + 1)

        def download(ip):
            c = s.client(ip)
            try:
                barreira.wait(timeout=5)
                inicio = time.monotonic()
                r = request(c, '/teste-revisao.bin' if tamanho == 1048576 else '/taxa-curta.bin')
                assert r.status == 200
                quantidade = len(r.read())
                assert quantidade == tamanho
                return quantidade * 8 / (time.monotonic() - inicio) / 1000
            finally:
                c.close()

        with concurrent.futures.ThreadPoolExecutor(len(ips)) as pool:
            tarefas = [pool.submit(download, ip) for ip in ips]
            inicio = time.monotonic()
            barreira.wait(timeout=5)
            valores = [t.result() for t in tarefas]
            agregado = len(ips) * tamanho * 8 / (time.monotonic() - inicio) / 1000
        assert all(.72 * t < v < 1.07 * t for v, t in zip(valores, alvo)), valores
        if len(set(ips)) == 1:
            assert .72 * sum(alvo) < agregado < 1.04 * sum(alvo), agregado
        return {'clientes_kbps': [round(x, 1) for x in valores], 'lote_kbps': round(agregado, 1)}

    try:
        return {
            '500_kbps': lote(['127.0.0.5'], [500], 262144),
            '1000_kbps': lote(['127.0.0.6'], [1000], 262144),
            'cadastrado': lote(['127.0.0.1'], [2000]),
            'padrao': lote(['127.0.0.4'], [1000]),
            'ips_distintos': lote(['127.0.0.1', '127.0.0.2'], [2000, 3000]),
            'duas_conexoes': lote(['127.0.0.1'] * 2, [1000] * 2),
            'quatro_conexoes': lote(['127.0.0.1'] * 4, [500] * 4),
        }
    finally:
        s.close()
        (OUT / 'painel-taxas.txt').write_text(s.panel)
        amostras = [linha.split() for linha in s.panel.splitlines() if linha.startswith('127.0.0.1 ')]
        assert any(l[3] == '4' and 1400 < float(l[8]) < 2160 for l in amostras), amostras


check('taxas cadastrada e padrão, IPs distintos e agregados de 2 e 4 sockets', taxas)


def html_sem_limite():
    s = Server('127.0.0.1 24000\n', 24000)
    c = s.client()
    try:
        duracoes = {}
        for path, mime in [('/pagina-grande.htm', 'text/html'), ('/imagem1.bmp', 'image/bmp')]:
            inicio = time.monotonic()
            r = request(c, path)
            assert r.status == 200 and r.getheader('Content-Type').startswith(mime)
            assert len(r.read()) == 12582966
            duracoes[mime] = round(time.monotonic() - inicio, 4)
        assert duracoes['image/bmp'] > 3.8, duracoes
        assert duracoes['text/html'] < duracoes['image/bmp'] / 4, duracoes
        return duracoes
    finally:
        c.close()
        s.close()
        (OUT / 'painel-html.txt').write_text(s.panel)


check('transferência de 12 MiB como HTML e como BMP', html_sem_limite)


def correlacao(modo):
    s = Server('127.0.0.1 24000\n', 48000)
    a, b = s.client(), s.client()
    try:
        if modo != 'direta':
            pagina = request(a, '/', 'HEAD' if modo == 'head' else 'GET')
            assert pagina.status == 200
            pagina.read()
        if modo != 'head':
            falta = request(a, '/inexistente')
            assert falta.status == 404
            falta.read()
        time.sleep(.08)
        if modo == 'ambiguo':
            assert request(b, '/').read()
            b.close()
        if modo in ('robots', 'favicon'):
            nome, mime = ('robots.txt', 'text/plain') if modo == 'robots' else ('favicon.ico', 'image/vnd.microsoft.icon')
            extra = request(a, '/' + nome)
            assert extra.status == 200 and extra.getheader('Content-Type').startswith(mime)
            assert extra.read() == (WEB / nome).read_bytes()
            time.sleep(1.05)
        path = '/imagem-alheia.bmp' if modo == 'alheio' else '/imagem2.bmp'
        ref = {}
        if modo in ('referer', 'ambiguo', 'outro-ip', 'externo'):
            ref = {'Referer': f'http://127.0.0.1:{s.port}/'}
        if modo == 'externo':
            ref = {'Referer': 'http://example.invalid/'}
        if modo == 'outro-ip':
            b.close()
            b = s.client('127.0.0.4')
        dst = b if modo in ('referer', 'ambiguo', 'outro-ip') else a
        r = request(dst, path, headers=ref)
        assert r.status == 200 and r.read(1)
        time.sleep(1.15)
        r.close()
    finally:
        a.close()
        b.close()
        s.close()
        (OUT / f'painel-rtt-{modo}.txt').write_text(s.panel)
    linhas = [l.split() for l in s.panel.splitlines() if l.startswith('127.0.0.')]
    valores = [float(l[5]) for l in linhas if l[5] != 'N/D']
    if modo in ('referer', 'mesmo-socket', 'robots', 'favicon'):
        esperado = 1000 if modo in ('robots', 'favicon') else 70
        assert valores and all(v >= esperado for v in valores), valores
    else:
        assert linhas and not valores, linhas
    return valores or 'N/D'


shutil.copyfile(WEB / 'imagem1.bmp', WEB / 'imagem-alheia.bmp')
(WEB / 'robots.txt').write_text('User-agent: *\nDisallow:\n')
(WEB / 'favicon.ico').write_bytes(b'ICO de teste')
for modo in ('mesmo-socket', 'referer', 'head', 'alheio', 'ambiguo', 'outro-ip', 'externo', 'robots', 'favicon', 'direta'):
    check('correlação HTML–objeto ' + modo, lambda modo=modo: correlacao(modo))

def banda_observada():
    s = Server('127.0.0.1 24000\n', 24000)
    a, b = s.client(), s.client('127.0.0.4')
    try:
        pequeno = request(a, '/teste-revisao.bin')
        assert pequeno.status == 200 and len(pequeno.read()) == 1048576
        socket_a = a.sock
        aceito = request(b, '/')
        assert aceito.status == 200 and aceito.read()
        longo = request(a, '/imagem1.bmp')
        assert longo.status == 200 and longo.read(1) and a.sock is socket_a
        time.sleep(1.15)
        longo.close()
    finally:
        a.close()
        b.close()
        s.close()
        (OUT / 'painel-banda.txt').write_text(s.panel)
    valores = [float(l.split()[7]) for l in s.panel.splitlines()
               if l.startswith('127.0.0.1 ') and l.split()[7] != 'N/D']
    assert valores and all(18000 < v < 26000 for v in valores), valores
    return valores


check('estimativa de banda útil e liberação após resposta normal', banda_observada)

def raw_get(path, extra=''):
    return f'GET {path} HTTP/1.1\r\nHost: localhost\r\n{extra}\r\n'.encode()


def raw_response(stream):
    status = int(stream.readline().split()[1])
    headers = {}
    for line in iter(stream.readline, b'\r\n'):
        assert line
        key, value = line.decode().split(':', 1)
        headers[key.lower()] = value.strip()
    size = int(headers['content-length'])
    body = stream.read(size)
    assert len(body) == size
    return status, headers, body


def pipeline(teto=100, fragmentado=False):
    s = Server('127.0.0.1 96000\n', 96000, limit=teto)
    try:
        with socket.create_connection(('127.0.0.1', s.port), timeout=10) as conn, conn.makefile('rb') as f:
            payload = raw_get('/') + raw_get('/inexistente')
            if teto == 3:
                payload += raw_get('/imagem1.bmp') + raw_get('/imagem2.bmp', 'X-Longo: ' + 'a' * 20000 + '\r\n')
            else:
                payload += raw_get('/imagem1.bmp', 'Connection: close\r\n')
            if fragmentado:
                conn.sendall(payload[:19])
                time.sleep(.05)
                conn.sendall(payload[19:])
            else:
                conn.sendall(payload)
            respostas = [raw_response(f) for _ in range(3)]
            assert [r[0] for r in respostas] == [200, 404, 200]
            assert respostas[0][2] == (WEB / 'index.html').read_bytes()
            digest = hashlib.sha256(respostas[2][2]).hexdigest()
            assert digest == hashlib.sha256((WEB / 'imagem1.bmp').read_bytes()).hexdigest()
            assert [r[1]['connection'] for r in respostas] == ['keep-alive', 'keep-alive', 'close']
            assert f.read(1) == b''
            return {'tcp': 1, 'codigos': [200, 404, 200], 'bytes_bmp': len(respostas[2][2]),
                    'sha256': digest, 'EOF': True, 'fragmentado': fragmentado, 'teto': teto}
    finally:
        s.close()
        (OUT / f'pipeline-{teto}-{fragmentado}.log').write_text(s.errors)


def carga():
    s = Server('127.0.0.1 2000\n', 2000)
    barreira = threading.Barrier(32)
    esperado = (WEB / 'index.html').read_bytes()

    def cliente(_):
        with socket.create_connection(('127.0.0.1', s.port), timeout=10) as conn, conn.makefile('rb') as f:
            barreira.wait(timeout=10)
            conn.sendall(raw_get('/') * 7 + raw_get('/', 'Connection: close\r\n'))
            for _ in range(8):
                status, _, corpo = raw_response(f)
                assert status == 200 and corpo == esperado
            assert f.read(1) == b''
            return 8

    try:
        with concurrent.futures.ThreadPoolExecutor(32) as pool:
            return {'tcp': 32, 'respostas_integros': sum(pool.map(cliente, range(32)))}
    finally:
        s.close()


def redistribuicao():
    s = Server('127.0.0.1 2000\n', 2000)
    with concurrent.futures.ThreadPoolExecutor(2) as pool:
        bytes_recebidos = [0, 0]
        atualizar = threading.Lock()
        prontos = [threading.Event(), threading.Event()]
        parar = [threading.Event(), threading.Event()]

        def fluxo(i):
            with closing(s.client()) as c:
                r = request(c, '/imagem1.bmp')
                assert r.status == 200
                prontos[i].set()
                while not parar[i].is_set():
                    pacote = r.read1(65536)
                    assert pacote
                    with atualizar:
                        bytes_recebidos[i] += len(pacote)
                r.close()

        def medir():
            time.sleep(.15)
            agora = time.monotonic()
            with atualizar:
                antes = bytes_recebidos[:]
            time.sleep(1.25)
            dt = time.monotonic() - agora
            with atualizar:
                return [round((depois - anterior) * .008 / dt, 1)
                        for depois, anterior in zip(bytes_recebidos, antes)]

        try:
            a = pool.submit(fluxo, 0)
            assert prontos[0].wait(5)
            sozinho = medir()[0]
            b = pool.submit(fluxo, 1)
            assert prontos[1].wait(5)
            juntos = medir()
            parar[1].set()
            b.result(timeout=4)
            restante = medir()[0]
            assert 1700 < sozinho < 2120 and 1700 < restante < 2120, (sozinho, restante)
            assert all(800 < x < 1100 for x in juntos) and sum(juntos) < 2120, juntos
            return {'sozinho_kbps': sozinho, 'juntos_kbps': juntos, 'apos_saida_kbps': restante}
        finally:
            for evento in parar:
                evento.set()
            s.close()


def janela_vazao():
    s = Server('127.0.0.1 1000\n', 1000)
    pontos = []
    try:
        with closing(s.client()) as c:
            inicio = time.monotonic()
            r = request(c, '/teste-revisao.bin')
            assert r.status == 200
            total = 0
            while pacote := r.read1(65536):
                pontos.append((time.monotonic() - inicio, len(pacote)))
                total += len(pacote)
            dt = time.monotonic() - inicio
            assert total == 1048576
    finally:
        s.close()
        (OUT / 'painel-janelas.txt').write_text(s.panel)
    janela = .1
    totais = [0] * (int(dt / janela) + 1)
    for segundo, tamanho in pontos:
        totais[int(segundo / janela)] += tamanho
    taxas = [round(x * .008 / janela, 2) for x in totais]
    with (OUT / 'vazao-100ms.csv').open('w', newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['inicio_s', 'bytes_corpo', 'kbps'])
        writer.writerows((round(i * janela, 1), b, taxa) for i, (b, taxa) in enumerate(zip(totais, taxas)))
    uteis = taxas[1:-1]
    globais = [float(m) for m in re.findall(r'GLOBAL_CORPO\(kbps\) objetos=([0-9.]+)', s.panel)]
    cliente = total * .008 / dt
    estaveis = [x for x in globais if .7 * cliente < x < 1.3 * cliente]
    assert len(estaveis) >= 5 and all(600 <= x <= 1500 for x in uteis), (globais, uteis)
    return {'cliente_kbps': round(cliente, 1), 'painel_janelas_estaveis_kbps': estaveis,
            'min_100ms_kbps': min(uteis), 'max_100ms_kbps': max(uteis), 'maior_leitura_bytes': max(n for _, n in pontos)}


def rtt_nova_navegacao():
    s = Server('127.0.0.1 24000\n', 24000)
    (WEB / 'outra.html').write_text('<img src="imagem-alheia.bmp">')
    try:
        with closing(s.client()) as a:
            assert request(a, '/').read()
            time.sleep(.08)
            r = request(a, '/imagem2.bmp')
            assert r.status == 200 and r.read(1)
            time.sleep(1.15)
            r.close()
        with closing(s.client()) as b:
            assert request(b, '/outra.html').read()
            r = request(b, '/imagem1.bmp')
            assert r.status == 200 and r.read(1)
            time.sleep(1.15)
            r.close()
    finally:
        s.close()
        (OUT / 'painel-rtt-nova.txt').write_text(s.panel)
    valores = [l.split()[5] for l in s.panel.splitlines() if l.startswith('127.0.0.1 ')]
    assert any(v != 'N/D' for v in valores[:-1]) and valores[-1] == 'N/D', valores
    return valores


def clientes_lentos():
    s = Server('127.0.0.2 128000\n127.0.0.3 128000\n', 128000)
    lentos = []
    try:
        for _ in range(2):
            conn = socket.socket()
            lentos.append(conn)
            conn.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
            conn.settimeout(4)
            conn.bind(('127.0.0.2', 0))
            conn.connect(('127.0.0.1', s.port))
            conn.sendall(raw_get('/imagem1.bmp'))
            assert conn.recv(1) == b'H'

        with closing(s.client('127.0.0.3')) as c:
            r = request(c, '/')
            assert r.status == 503
            r.read()

        esperado = hashlib.sha256((WEB / 'imagem1.bmp').read_bytes()).digest()
        with closing(s.client('127.0.0.2')) as c:
            inicio = time.monotonic()
            r = request(c, '/imagem1.bmp')
            assert r.status == 200 and hashlib.sha256(r.read()).digest() == esperado
            duracao = time.monotonic() - inicio
            assert duracao < 5, duracao

        for conn in lentos:
            conn.close()
        for _ in range(40):
            with closing(s.client('127.0.0.3')) as c:
                r = request(c, '/')
                r.read()
                if r.status == 200:
                    break
            time.sleep(.05)
        else:
            raise AssertionError('reserva mantida após desconexão')

        conn = s.client('127.0.0.3')
        lentos.append(conn)
        r = request(conn, '/imagem1.bmp')
        assert r.status == 200 and r.read(1)
        return {'cliente_ativo_s': round(duracao, 3), 'sha256': True,
                'reserva_liberada': True}
    finally:
        s.close()
        for conn in lentos:
            conn.close()


def painel_html_curto():
    s = Server('127.0.0.5 500\n', 500)
    try:
        with closing(s.client('127.0.0.5')) as c:
            r = request(c, '/', headers={'Connection': 'close'})
            assert r.status == 200
            tamanho = len(r.read())
        time.sleep(2.1)
    finally:
        s.close()
    linhas = [linha.split() for linha in s.panel.splitlines() if linha.startswith('127.0.0.5 ')]
    assert len(linhas) == 1 and linhas[0][1:4] == ['0', '0', '0'], linhas
    assert linhas[0][-3:] == ['0.0', '0', str(tamanho)], linhas
    assert re.search(r'objetos=0\.0 html=[1-9]', s.panel), s.panel
    return {'bytes_html': tamanho, 'linha_apos_fechamento': linhas[0]}


def taxa_minima():
    (WEB / 'minimo.bin').write_bytes(bytes(range(53)))
    s = Server('127.0.0.5 1\n', 1)
    try:
        with closing(s.client('127.0.0.5')) as c:
            r = request(c, '/minimo.bin')
            assert r.status == 200 and r.read() == bytes(range(53))
    finally:
        s.close()
    return {'kbps': 1, 'bytes': 53, 'quantum': 2}


check('RTT volta a N/D em nova página sem objeto vinculado', rtt_nova_navegacao)
check('T12 T14 pipeline ordenado íntegro', pipeline)
check('T13 pipeline fragmentado', lambda: pipeline(fragmentado=True))
check('T15 teto configurado e pipeline excedente', lambda: pipeline(teto=3))
check('T07 T08 entrada, saída e redistribuição por IP', redistribuicao)
check('T22 T23 painel global e janelas de 100 ms', janela_vazao)
check('T26 32 TCPs concorrentes e 256 respostas', carga)
check('clientes sem leitura, abortos, integridade e parada com transferência', clientes_lentos)
check('painel mantém uma amostra de HTML concluído e depois volta a omitir o IP', painel_html_curto)
check('taxa mínima com último bloco menor que o quantum', taxa_minima)

(OUT / 'resultados.json').write_text(json.dumps(results, ensure_ascii=False, indent=2))
print(f'{sum(x["aprovado"] for x in results)}/{len(results)} testes aprovados')
raise SystemExit(any(not x['aprovado'] for x in results))
