# Validação complementar com Wireshark e IPTraf

Os resultados da captura de 19/10 estão em `../evidencias/ferramentas-v2`.
Este guia descreve como repetir a captura em outra máquina.

No Ubuntu/Zorin, instale no computador da equipe:

```bash
sudo apt update
sudo apt install wireshark tcpdump iptraf-ng
```

1. Terminal 1: `cd V2` e `bash avaliar-ferramentas.sh lo`.
2. Terminal 2: `sudo iptraf-ng`; selecione a interface `lo` e registre taxas,
   unidades, duração e tráfego de fundo. O painel do IPTraf pode incluir cabeçalhos
   e outros fluxos; a vazão útil do curl inclui apenas o conteúdo recebido.
3. Abra `evidencias/ferramentas-equipe/imagens.pcap` no Wireshark.
4. Filtro `tcp.port == 8095`; se necessário, Decode As → HTTP.
5. Use Follow → TCP Stream. Cada cliente deve apresentar HTML e duas imagens no
   mesmo fluxo. Registre handshake e encerramento e eventuais retransmissões.
6. Filtro para retransmissões:
   `tcp.port == 8095 && tcp.analysis.retransmission`.
7. Guarde capturas de tela reais e preencha a tabela abaixo. Faça ao menos três
   repetições se possível. Não preencha com números estimados.

| Repetição | Interface | Clientes | Bytes úteis totais | Tempo do lote (s) | Vazão útil (Mbps) | Taxa IPTraf e unidade | Retransmissões |
|---|---|---|---|---|---|---|---|
| 1 | preencher | 2 | medir | medir | calcular | medir | contar |
| 2 | preencher | 2 | medir | medir | calcular | medir | contar |
| 3 | preencher | 2 | medir | medir | calcular | medir | contar |

Vazão útil agregada (Mbps) = 8 × bytes totais / tempo do lote / 1.000.000.
As durações individuais do curl não substituem a cronometragem do lote inteiro.

Em Ethernet ou Wi-Fi, identifique a interface com `ip -br address`. Execute o
servidor na máquina que está sendo capturada e os curls nos outros hosts; use o
IP real do servidor nas URLs. Cadastre os IPs reais dos clientes em taxas.txt.
O script fornecido inicia clientes locais e não cria hosts remotos.

O script verifica se o capturador existe e se permaneceu em execução. Os testes
Python não precisam de privilégios administrativos: `python3 tests/test_v2.py`.

## Teste manual com wget e captura em hosts distintos

No servidor, compile, gere as imagens e execute com os IPs reais dos clientes
no arquivo de taxas. Capture na interface que atende esses IPs.

```bash
cd V2
make
make fixtures
./server 8080 www 5000 taxas.txt 2> server.log
```

Em outro terminal do servidor:

```bash
sudo tcpdump -i INTERFACE -nn -s 0 -w ensaio.pcap 'tcp port 8080'
sudo iptraf-ng
```

Execute um ou mais dos comandos abaixo em cada cliente usando o mesmo IP do
servidor. Para medir o compartilhamento, comece com duas e depois quatro
transferências concorrentes **no mesmo cliente**. Para testar dois IPs
distintos, inicie os clientes em hosts distintos e confirme a origem no PCAP.
Para avaliar admissão, mantenha os downloads em execução, solicite a página
de um IP cuja reserva excederia a capacidade restante e repita após a conclusão.

```bash
BASE=http://IP_DO_SERVIDOR:8080
curl --noproxy '*' --http1.1 -v -o /dev/null "$BASE/" -o /dev/null "$BASE/imagem1.bmp"
curl --noproxy '*' --http1.1 -o /dev/null -w '%{http_code} %{size_download} %{time_total} %{speed_download}\n' "$BASE/imagem2.bmp"
wget --no-proxy -O imagem1.bmp "$BASE/imagem1.bmp"
sha256sum imagem1.bmp
```

O wget imprime a velocidade que observou. Compare seu SHA-256 com o arquivo
em `V2/www`. No Wireshark, filtre a porta 8080 e inspecione o fluxo TCP inteiro
para ver os dois GETs do curl. Use Statistics → I/O Graphs para vazão por
endereço e compare com as medições do curl e do painel. Em TCPdump, valide
o arquivo com `tcpdump -nn -r ensaio.pcap -c 10`. Pare as capturas e o
servidor com Ctrl+C depois de concluir os downloads. O IPTraf deve ser
observado em outra janela durante a transferência.

Repita em dois arranjos e registre a interface, o tempo medido, a taxa
configurada, a vazão útil, a vazão TCP, retransmissões e a capacidade restante.

- Ethernet IEEE 802.3: ligue o servidor e os clientes a um switch e capture
  na interface Ethernet do servidor.
- Wi-Fi IEEE 802.11: conecte os hosts à mesma rede sem fio, confirme que
  conseguem se alcançar e capture na interface Wi-Fi do servidor. A captura
  em modo gerenciado contém os fluxos do host e serve para a análise HTTP/TCP.
- Máquinas virtuais: use uma rede interna comum ou bridge com endereços
  distintos e confirme que o servidor vê as duas origens. Dois IPs
  `127.0.0.x` testam a tabela de IPs em loopback e compartilham a mesma pilha
  do host.

A suíte aceita margem inferior maior por causa de escalonamento e competição
pelo CPU e permite pequena margem superior pelo bloco inicial e pelo relógio
do cliente. Tempos de dois fluxos concorrentes devem ser medidos do começo
do lote à última conclusão para calcular sua vazão agregada. Um arquivo de
poucos bytes e uma janela de 1 s dão maior peso ao efeito da rajada inicial.

Para captura local com Wireshark/dumpcap já autorizado no sistema, use
`CAPTURADOR=dumpcap bash avaliar-ferramentas.sh lo`. O roteiro também aceita
`RESULTS_DIR`, `PORTA`, `TAXAS` e `CAPACIDADE`. O modo padrão usa TCPdump.

## Demonstrar pipeline e o teto

No terminal do servidor, inicie com um teto pequeno para a demonstração.

```bash
cd V2
make
FARC_MAX_REQUESTS=3 ./server 8080 www 5000 taxas.txt
```

Capture na interface de chegada do tráfego. Use `lo` para o exemplo local.

```bash
sudo tcpdump -i lo -nn -s 0 -w pipeline.pcap 'tcp port 8080'
```

Em outro terminal, envie quatro requisições antes de ler qualquer resposta.

```bash
python3 - <<'PYTHON'
import socket

paths = ('/', '/inexistente', '/index.html', '/')
payload = b''.join(f'GET {p} HTTP/1.1\r\nHost: localhost\r\n\r\n'.encode() for p in paths)
with socket.create_connection(('127.0.0.1', 8080), timeout=10) as s, s.makefile('rb') as stream:
    s.sendall(payload)
    for esperado in (200, 404, 200):
        status = stream.readline().split()
        assert int(status[1]) == esperado
        headers = {}
        for line in iter(stream.readline, b'\r\n'):
            assert line
            key, value = line.decode().split(':', 1)
            headers[key.lower()] = value.strip()
        size = int(headers['content-length'])
        assert len(stream.read(size)) == size
        print(esperado, headers['connection'], size)
    assert headers['connection'] == 'close' and stream.read(1) == b''
PYTHON
```

No Wireshark, filtre `tcp.port == 8080` e escolha **Follow → TCP Stream**.
Identifique os quatro GETs na sequência enviada, três respostas em ordem e
o fechamento. Um pacote TCP pode carregar mais de um GET, e um GET também
pode atravessar vários segmentos. Para RTT de navegação, faça outro fluxo
com o GET da imagem depois da leitura do HTML e compare os instantes dos
GETs nas duas direções relevantes. O pipeline serve para demonstrar
enquadramento e ordem das respostas.

## Verificar distribuição temporal

No Wireshark, use **Statistics → I/O Graphs**, intervalo de 100 ms e um
filtro de dados do servidor como `tcp.srcport == 8080 && tcp.len > 0`.
Crie uma série por cliente com `ip.dst == IP_CLIENTE` e uma série global.
Compare em bits/s ou converta para kbps decimais. Para comparação com a
vazão útil, diferencie bytes de payload TCP daqueles do corpo HTTP e observe
retransmissões. No IPTraf-ng, use **IP traffic monitor** na interface do
ensaio, registre os fluxos, o intervalo e a unidade exibida. Documente se
a ferramenta conta entrada e saída do loopback.

`make check` também gera `V2/results/vazao-100ms.csv` e
`V2/results/painel-janelas.txt`. O CSV contabiliza bytes de corpo já
recebidos por um cliente e serve como comparação com a captura dedicada.
Um ponto de leitura pode reunir vários segmentos.

## Registro do T25 e ensaio entre hosts

No T25, inicie o servidor com stdout e stderr gravados e observe o fluxo do
servidor para o cliente durante uma janela estável, longe do início e do fim.
Para loopback use `lo` e `curl --interface 127.0.0.5`. Em Ethernet ou Wi-Fi,
identifique os endereços nas duas máquinas com `ip -br address` e confirme
a interface de saída com `ip route get IP_DO_OUTRO_HOST`. Use a Ethernet
dos dois hosts na primeira rodada e o Wi-Fi dos dois na segunda.

No servidor, substitua o endereço pelo IP de origem real do cliente:

```bash
mkdir -p evidencias-ensaio
ip -br address > evidencias-ensaio/interfaces-servidor.txt
printf '%s\n' 'IP_DO_CLIENTE 2000' > evidencias-ensaio/taxas.txt
make all fixtures
sha256sum www/imagem1.bmp > evidencias-ensaio/sha256-servidor.txt
./server 8080 www 5000 evidencias-ensaio/taxas.txt > evidencias-ensaio/painel.txt 2> evidencias-ensaio/server.log
```

Em terminais distintos do servidor, capture com uma ferramenta já autorizada
e acompanhe o monitor interativo do IPTraf-ng:

```bash
sudo tcpdump -i INTERFACE -nn -s 0 -w evidencias-ensaio/trafego.pcap 'tcp port 8080'
sudo iptraf-ng -i INTERFACE
```

No cliente, grave o corpo, a velocidade, a origem e o horário de cada ensaio:

```bash
BASE=http://IP_DO_SERVIDOR:8080
date -Ins
curl --noproxy '*' --http1.1 -o imagem1.bmp \
  -w 'origem=%{local_ip} status=%{http_code} bytes=%{size_download} s=%{time_total} Bps=%{speed_download}\n' \
  "$BASE/imagem1.bmp" | tee curl.txt
sha256sum imagem1.bmp
```

Repita com duas e quatro instâncias simultâneas do curl na mesma máquina,
cada uma com saída própria. Para verificar IPs independentes em paralelo,
cadastre as duas origens e confirme os endereços no log. No IPTraf-ng,
registre captura de tela mostrando interface, fluxo, sentido, valor,
unidade, intervalo e horário. No Wireshark, registre segmentos de dados
com `tcp.len > 0`, os deltas temporais e retransmissões da porta 8080.
Exporte as janelas de 100 ms e compare as janelas estáveis com
`OBJ_REAL`. Converta B/s para kbps multiplicando por 0,008. Compare os
hashes e arquive PCAP, exportação, painel, configuração, telas IPTraf-ng
e saídas do cliente. Registre hora e interface em cada repetição.
