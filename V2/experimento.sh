#!/bin/bash
# experimento da entrega 3: varios clientes ao mesmo tempo, cada um de um IP diferente
# (no linux da pra usar 127.0.0.2, 127.0.0.3... tudo cai no loopback)
# roda com: bash experimento.sh
# se rodar com sudo ele tambem grava um pcap pra abrir no wireshark
#
# taxas.txt: 127.0.0.1=2000  127.0.0.2=3000  127.0.0.3=1500  127.0.0.4 nao ta (=1000 padrao)
# vazao maxima do servidor = 5000 kbps

set -euo pipefail
cd "$(dirname "$0")"
PORTA=${PORTA:-8095}
VAZAO=5000
SAIDA=${RESULTS_DIR:-../evidencias/experimento-repetido-v2}
mkdir -p "$SAIDA"
make
make fixtures
SERVIDOR=''
TCPDUMP=''
P1='' P2='' P3=''
cleanup() {
    for pid in "$P1" "$P2" "$P3" "$SERVIDOR"; do
        if [[ -n "$pid" ]]; then kill -TERM "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi
    done
    if [[ -n "$TCPDUMP" ]]; then kill -INT "$TCPDUMP" 2>/dev/null || true; wait "$TCPDUMP" 2>/dev/null || true; fi
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
if [ "$(id -u)" = "0" ] && command -v tcpdump >/dev/null; then
    tcpdump -i lo -s 0 -w "$SAIDA/experimento.pcap" "tcp port $PORTA" > "$SAIDA/tcpdump.log" 2>&1 &
    TCPDUMP=$!
    sleep 1
    kill -0 "$TCPDUMP"
fi

./server "$PORTA" www "$VAZAO" taxas.txt > "$SAIDA/painel_raw.txt" 2> "$SAIDA/server.log" &
SERVIDOR=$!
sleep 1
kill -0 "$SERVIDOR"

echo "cenario,ip,taxa_config_kbps,http_code,bytes,tempo_s,vazao_kbps" > "$SAIDA/resultados.csv"

cliente() {
    local cenario=$1 ip=$2 taxa=$3 linha
    linha=$(curl --noproxy '*' --silent --show-error --http1.1 --interface "$ip" \
        -o /dev/null "http://127.0.0.1:$PORTA/" -o /dev/null "http://127.0.0.1:$PORTA/imagem1.bmp" \
        -w '%{http_code},%{size_download},%{time_total},%{speed_download}\n' | tail -n 1)
    awk -F, -v caso="$cenario" -v ip="$ip" -v taxa="$taxa" \
        '{printf "%s,%s,%s,%s,%s,%s,%.1f\n", caso, ip, taxa, $1, $2, $3, $4 * 8 / 1000}' \
        <<< "$linha" >> "$SAIDA/resultados.csv"
}

# pega so o ultimo "quadro" do painel (cada quadro comeca com =====) e tira os codigos de limpar tela
foto_painel() {
    awk '/=====/{q=""} {q=q $0 "\n"} END{printf "%s", q}' $SAIDA/painel_raw.txt | sed 's/\x1b\[[0-9;]*[HJ]//g' > $1
}

echo "cenario 1: um cliente sozinho (127.0.0.1, 2000 kbps)"
cliente 1_sozinho 127.0.0.1 2000
sleep 1

echo "cenario 2: tres IPs diferentes ao mesmo tempo (2000 + 1500 + 1000 = 4500 de 5000)"
cliente 2_tres_ips 127.0.0.1 2000 & P1=$!
cliente 2_tres_ips 127.0.0.3 1500 & P2=$!
cliente 2_tres_ips 127.0.0.4 1000 & P3=$!
sleep 1
echo "cenario 3: chega o 127.0.0.2 (3000 kbps) com 4500 em uso -> tem que ser recusado"
cliente 3_admissao 127.0.0.2 3000
# tira uma "foto" do painel enquanto os 3 tao baixando
sleep 2
foto_painel "$SAIDA/painel_cenario2.txt"
wait "$P1"; P1=''
wait "$P2"; P2=''
wait "$P3"; P3=''
sleep 1

echo "cenario 4: duas conexoes do mesmo IP (127.0.0.1) dividindo 2000 kbps"
cliente 4_mesmo_ip 127.0.0.1 2000 & P1=$!
cliente 4_mesmo_ip 127.0.0.1 2000 & P2=$!
sleep 3
foto_painel "$SAIDA/painel_cenario4.txt"
wait "$P1"; P1=''
wait "$P2"; P2=''

cliente 5_readmissao 127.0.0.2 3000
cleanup
SERVIDOR=''
if [[ -n "$TCPDUMP" ]]; then
    TCPDUMP=''
    python3 tools/inspect_pcap.py "$SAIDA/experimento.pcap" > "$SAIDA/resumo_pcap.json"
fi
cat "$SAIDA/resultados.csv"
