"""Mede corpos HTTP em loopback, com amostras brutas e comparação histórica."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import http.client
import json
from pathlib import Path
import socket
import statistics
import subprocess
import tempfile
import time

WEB = Path(__file__).resolve().parents[1] / 'www'
JANELA = 0.1
JANELAS = 40
IP = '127.0.0.5'
OUTRO = '127.0.0.6'


def medir(binario, ips, limites, ociosa=False):
    with tempfile.TemporaryDirectory() as pasta, socket.socket() as porta:
        taxas = Path(pasta) / 'taxas.txt'
        taxas.write_text(''.join(f'{ip} {taxa}\n' for ip, taxa in limites.items()))
        porta.bind(('127.0.0.1', 0))
        numero = porta.getsockname()[1]
        porta.close()
        processo = subprocess.Popen(
            [str(binario), str(numero), str(WEB), str(sum(limites.values())), str(taxas)],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )

        def cliente(ip):
            return http.client.HTTPConnection('127.0.0.1', numero, timeout=3,
                                               source_address=(ip, 0))

        def fluxo(ip):
            with closing(cliente(ip)) as c:
                c.request('GET', '/imagem1.bmp')
                r = c.getresponse()
                assert r.status == 200, r.status
                pontos = []
                while time.monotonic() < fim:
                    bloco = r.read1(65536)
                    if not bloco:
                        break
                    pontos.append((time.monotonic() - inicio, len(bloco)))
                return pontos

        try:
            for _ in range(100):
                if processo.poll() is not None:
                    raise RuntimeError('servidor encerrou na inicialização')
                try:
                    with closing(cliente(ips[0])) as pronto:
                        pronto.request('GET', '/', headers={'Connection': 'close'})
                        resposta = pronto.getresponse()
                        assert resposta.status == 200
                        resposta.read()
                        # O pai de a4ea9ef abre o listener antes de aceitar HTTP.
                        break
                except ConnectionRefusedError:
                    time.sleep(.02)
            else:
                raise RuntimeError('servidor não abriu a porta')

            with closing(cliente(IP)) as idle:
                if ociosa:
                    idle.request('GET', '/')
                    r = idle.getresponse()
                    assert r.status == 200 and r.read() and idle.sock is not None
                inicio = time.monotonic() + .2
                fim = inicio + JANELA * JANELAS
                with ThreadPoolExecutor(len(ips)) as pool:
                    pontos = list(pool.map(fluxo, ips))
        finally:
            processo.terminate()
            processo.wait(timeout=5)
            assert processo.returncode == 0, processo.returncode

    acumulados = {ip: [0] * JANELAS for ip in limites}
    fluxos = []
    for ip, leituras in zip(ips, pontos):
        janelas = Counter()
        for t, n in leituras:
            if 0 <= t < JANELA * JANELAS:
                janelas[int(t / JANELA)] += n
        for i, n in janelas.items():
            acumulados[ip][i] += n
        fluxos.append({'ip': ip, 'kbps': round(sum(janelas.values()) * .008 / (JANELA * JANELAS), 2),
                       'leituras': leituras})
    por_ip = {}
    for ip, janelas in acumulados.items():
        valores = [n * .008 / JANELA for n in janelas]
        taxa = limites[ip]
        media = statistics.mean(valores)
        por_ip[ip] = {
            'configurado_kbps': taxa, 'media_kbps': round(media, 2),
            'erro_pct': round(abs(media - taxa) / taxa * 100, 2),
            'min_kbps': min(valores), 'max_kbps': max(valores),
            'desvio_kbps': round(statistics.pstdev(valores), 2),
            'silencios': valores.count(0), 'janelas_kbps': valores,
            'maior_leitura_bytes': max((n for f in fluxos if f['ip'] == ip
                                        for t, n in f['leituras'] if 0 <= t < JANELA * JANELAS), default=0),
        }
    return {'ips': por_ip, 'fluxos': fluxos}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--atual', type=Path, default=WEB.parent / 'server')
    parser.add_argument('--antes', type=Path)
    parser.add_argument('--saida', type=Path, required=True)
    args = parser.parse_args()
    resultados = {}
    for taxa in (500, 1000, 2000, 3000):
        for ociosa in (False, True) if taxa <= 1000 else (False,):
            nome = f'{taxa} kbps, 1 TCP' + (' + ociosa' if ociosa else '')
            casos = {'atual': medir(args.atual.resolve(), [IP], {IP: taxa}, ociosa)}
            if taxa <= 1000 and args.antes:
                casos['antes'] = medir(args.antes.resolve(), [IP], {IP: taxa}, ociosa)
            resultados[nome] = casos
    for n in (2, 4):
        resultados[f'2000 kbps, {n} TCPs'] = {'atual': medir(args.atual.resolve(), [IP] * n, {IP: 2000})}
    resultados['IPs independentes'] = {'atual': medir(args.atual.resolve(), [IP, OUTRO], {IP: 2000, OUTRO: 3000})}

    args.saida.write_text(json.dumps({'janela_s': JANELA, 'cenarios': resultados}, indent=2))
    for nome, versoes in resultados.items():
        for versao, ensaio in versoes.items():
            for ip, linha in ensaio['ips'].items():
                print(nome, versao, ip, linha['media_kbps'], linha['erro_pct'], linha['maior_leitura_bytes'])
                if versao == 'atual':
                    assert linha['erro_pct'] < 8 and linha['silencios'] == 0, linha
                    assert linha['min_kbps'] >= .65 * linha['configurado_kbps'], linha
                    assert linha['max_kbps'] <= 1.35 * linha['configurado_kbps'], linha
            for fluxo in ensaio['fluxos']:
                if versao == 'atual':
                    n = sum(f['ip'] == fluxo['ip'] for f in ensaio['fluxos'])
                    alvo = ensaio['ips'][fluxo['ip']]['configurado_kbps'] / n
                    assert abs(fluxo['kbps'] - alvo) < .15 * alvo, fluxo['kbps']


if __name__ == '__main__':
    main()
