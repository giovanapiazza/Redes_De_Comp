# Suplemento técnico e relatório da auditoria FARC 2026/2

Giovana Piazza, Luis Felipe Maccalli e Vitor Moreira  
Universidade Federal do Pampa

## Resumo

A revisão preservou a V1 e evoluiu a V2 do servidor HTTP/1.1 em C e Pthreads.
As suítes passaram em execução Linux normal e com AddressSanitizer e
UndefinedBehaviorSanitizer. As medições atuais usam loopback. Os testes
físicos e a repetição da captura de pacotes aguardam infraestrutura.

## 1. Introdução e diagnóstico inicial

A [matriz inicial](auditoria-inicial.md) registra os requisitos avaliados
antes das alterações. Na V2 original, o relógio de cada thread permitia
rajadas simultâneas e sockets ociosos retinham reservas. A associação
HTML–objeto consumia a amostra na primeira requisição de qualquer não HTML e
aceitava HEAD. O painel misturava estimativa de banda com o tamanho do HTML
e omitia seus bytes no tráfego monitorado. O PDF da terceira entrega já
descrevia algumas dessas limitações.

O código está separado em V1 e V2. O PDF original tem estilo e autoria da
entrega SBC, resumo/abstract, introdução, desenvolvimento, avaliação
experimental, conclusões e referências. Ele inclui metodologia e apoio de IA
em seções adicionais. A validação formal do template exato depende da versão
do modelo exigida pelo docente. Os dados do PDF correspondem à implementação
da época. O texto descreve reserva por socket, bloco seguido de espera e
métricas que já não correspondem ao programa atual. Os resultados históricos
permanecem no [PDF](relatorio-terceira-entrega-final.pdf) e nas
[evidências originais](../evidencias/ferramentas-v2/README.md).

## 2. Desenvolvimento e correções

| Arquivo e função | Problema anterior | Correção e requisito relacionado |
|---|---|---|
| `V1/src/server.c` e `V2/src/server.c`, `error_response`, `serve`, `mime` | O laço persistente podia prosseguir após falha de escrita de um erro. `.htm` recebia MIME genérico | Propaga a falha ao laço e classifica `.htm` como HTML. Preserva respostas encadeadas, binários e framing HTTP |
| Ambos os `server.c`, `stop_signal`, `main`, `serve` | Parada sinalizada para múltiplas threads via flag comum. Logs sob mutex. V2 ignorava falha ao iniciar o painel | Flag atômica lock-free, snapshots para log, checagem do painel, shutdown dos sockets e espera pelo fim das threads |
| `V2/src/server.c`, `acha_ip`, `admite`, `conclui` | Reserva em `accept` vinculada ao número de sockets vivos e leitura de capacidade fora do mutex em recusas | Reserva uma vez por IPv4 durante respostas em curso, checa e atualiza sob mutex e libera após conclusão ou falha. Responde 503 se faltar capacidade |
| `V2/src/server.c`, `envia_objeto` e `serve` | Rateio por número de sockets e espera posterior por thread, com rajadas simultâneas | Fila e prazo agregados por IP, espera fora do mutex, escrita não bloqueante por turno e contabilização de envios parciais. HTML segue ilimitado e integra seu próprio contador |
| `V2/src/server.c`, `read_header`, `parse_request`, `caminho_referencia`, `le_referencias`, `correlaciona`, `serve` | Associação por IP sem verificar referência, piso de 1 ms e uso de HEAD | Timestamp monotônico ao completar o cabeçalho, inspeção dos recursos locais do HTML, correlação por conexão ou Referer local inequívoco e expiração |
| `V2/src/server.c`, `conclui`, `painel` | Banda estimada a partir do HTML e painel impresso sob mutex | Banda útil do último objeto completo, tráfego de objetos na janela e bytes HTML separados. Snapshot inclui capacidade disponível e recusas |
| `V1/tools/generate_images.py`, `V2/tools/generate_images.py` | O gerador truncava BMPs em uso. A execução simultânea reproduziu leituras com tamanho ou hash incorretos | Geração temporária seguida de substituição atômica. Os testes concorrentes posteriores e os downloads por curl/wget confirmaram a integridade |
| `V1/tests/test_server.py`, `V2/tests/test_v2.py` | Caminho compartilhado para teste de symlink na V1. Resultados V2 sobrescreviam evidências históricas e cenários de QoS incompletos | Symlink por processo, executáveis alternativos para sanitizers, saídas isoladas e testes de quatro conexões, HTML/BMP, admissão e correlação negativa |
| `V2/{teste,experimento,avaliar-ferramentas}.sh` | Roteiro antigo aguardava jobs por números fixos, usava objeto alheio à página e podia deixar processos ativos | Atalho para suíte atual, objetos realmente referenciados no experimento, limpeza por PID e suporte opcional a dumpcap |

### Metodologia

Capacidade e taxas usam 1000 bits por kbps. O ritmo de objetos deriva de
`intervalo = 8 × bytes / (1000 × taxa_kbps)`. O relógio do IP só avança
pelos bytes aceitos no socket. A fila FIFO distribui turnos entre threads
com blocos pendentes. Um máximo de aproximadamente um bloco inicial pode
aparecer em uma janela arbitrária, e o escalonamento do sistema pode
reduzir a taxa observada. Limitação de taxa e política de admissão são
independentes. Os detalhes sobre recepção de cabeçalhos, hipótese de simetria,
vazão em janela, banda útil, NAT e escopo da inspeção HTML estão no
[README da V2](../V2/README.md).

## 3. Avaliação experimental

Ambiente observado em 30/11/2026: Linux 7.0.0-44-generic, GCC 13.3.0,
IPv4, loopback. Os clientes com origens distintas usaram endereços
`127.0.0.x` vinculados explicitamente ao socket. As taxas abaixo representam
bytes de corpo recebidos e tempo medido pelos clientes, exceto quando
explicitamente lidas do painel. As tolerâncias e o procedimento para
repetição constam no [guia experimental](../V2/COMO-VALIDAR.md).

| Comando ou cenário | Esperado | Observado | Resultado |
|---|---|---|---|
| `RESULTS_DIR=/tmp/farc-v1-confirmado make -C V1 test` | HTTP, concorrência, integridade e persistência | 26/26. Quatro requisições no mesmo TCP, 12 clientes concorrentes, pipeline 200/404/200 e 408 no teste de timeout | Passou |
| `RESULTS_DIR=/tmp/farc-v2-final make -C V2 check` | Suíte QoS, temporização e integridade completas em loopback | 25/25. Quatro BMPs de 12.582.966 bytes cada, total de 50.331.864 bytes, com SHA-256 conferido em dois TCPs persistentes | Passou |
| V2, cliente cadastrado e desconhecido | Aproximar 2000 e 1000 kbps | 1979,5 e 988,3 kbps, respectivamente | Passou |
| V2, dois IPs distintos da máquina local | Aproximar 2000 e 3000 kbps por origem | 1978,8 e 2961,7 kbps | Passou em loopback |
| V2, duas conexões do mesmo IP | Vazão agregada perto de 2000 kbps | Lote 1987,9 kbps. Individuais 995,5 e 994,0 kbps | Passou |
| V2, quatro conexões do mesmo IP | Vazão agregada perto de 2000 kbps | Lote 1979,8 kbps. Individuais entre 495,0 e 496,1 kbps | Passou |
| V2, admissão com capacidade de 4000 kbps | IP de 3000 recusado durante resposta ativa de IP de 2000, com liberação ao terminar | 503 durante o BMP e 200 após aborto. Outra verificação confirmou novo atendimento após resposta completa, com o primeiro TCP preservado | Passou |
| V2, conteúdo idêntico de 12 MiB servido como `.htm` e como BMP | Diferenciar o ritmo por MIME | HTML em 0,0612 s, BMP em 4,5868 s, com reserva de 24000 kbps | Passou |
| V2, RTT de navegação e painel | Gerar amostra com objeto válido. Exibir N/D sem evidência | 122,127 ms no mesmo socket e 121,958 ms em conexões diferentes com Referer, ambos com espera deliberada do teste. HEAD, objeto alheio, ambiguidade, outro IP e Referer externo ficaram em N/D. Banda útil observada de 23415,3 kbps em cenário de limite 24000 | Passou |
| Curl e wget concorrentes, reserva de 96000 kbps | Dois BMPs completos, curl reutiliza TCP para HTML e BMP | Ambos receberam 12.582.966 bytes íntegros. Curl registrou reutilização e recebeu o BMP em 2,310 s. Painel mostrou dois objetos ativos, 532 bytes HTML e estimativa de RTT de 0,195 ms | Passou |
| V1/V2 com ASan, UBSan e detecção de leaks | Suítes completas sem diagnóstico de sanitizers | 26/26 e 25/25, com término normal e sem diagnóstico nas execuções concluídas | Passou |
| TCPdump / Wireshark-dumpcap | Nova captura filtrada por porta de teste | TCPdump sem acesso ao socket de captura. Execução de dumpcap negada. A captura AF_PACKET opcional da V1 também foi negada | Pendente |
| IPTraf-ng, Wireshark gráfico, Ethernet e Wi-Fi | Captura e clientes em máquinas distintas | IPTraf-ng indisponível e infraestrutura de teste externa não utilizada | Pendente |

Relatórios das suítes, painel, evidências dos clientes e motivos de recusa de
captura estão em [evidencias/auditoria-2026-11-30](../evidencias/auditoria-2026-11-30/).
A precisão das taxas em loopback depende do tamanho do objeto, do ritmo
programado, da janela de medição e do TCP. O teste com pausa deliberada
valida correlação temporal, sem caracterizar o atraso físico do enlace.

Comandos para repetir as suítes instrumentadas na raiz:

```bash
make -C V1 fixtures
for v in V1 V2; do
  fontes=("$v/src/server.c")
  if [[ "$v" == V2 ]]; then fontes+=("$v/src/http.c"); fi
  gcc -std=c11 -g -O1 -Wall -Wextra -Wpedantic -Werror -pthread \
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie -no-pie \
    "${fontes[@]}" -o "/tmp/farc-${v,,}-sanitized"
done
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
  SERVER_BINARY=/tmp/farc-v1-sanitized RESULTS_DIR=/tmp/farc-v1-san \
  python3 V1/tests/test_server.py
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
  SERVER_BINARY=/tmp/farc-v2-sanitized RESULTS_DIR=/tmp/farc-v2-san \
  python3 V2/tests/test_v2.py
```

O ensaio manual usou `curl --noproxy '*' --http1.1 -v` para os dois GETs no
mesmo processo, `wget --no-proxy` em paralelo para a segunda imagem,
`sha256sum` e `cmp` para ambos os BMPs. A tentativa de captura executou
`tcpdump -i lo -nn -s 0 -w ensaio.pcap 'tcp port 18097'` e
`CAPTURADOR=dumpcap bash V2/avaliar-ferramentas.sh lo` na porta 18095.

## 4. Conclusões e matriz final

| Requisito | Antes da correção | Depois da correção | Evidência | Situação final |
|---|---|---|---|---|
| C/Linux/Pthreads/TCP | Implementação funcional | Arquitetura preservada, término e logs ajustados | GCC com `-Werror`, 12 TCPs concorrentes, sanitizers | ATENDE |
| HTTP/1.1 e persistência | Implementados, validação local pendente | Erros de escrita propagados, HTTP e binários validados | Quatro requisições em um TCP, pipeline e curl | ATENDE para o subconjunto do trabalho |
| Acesso a arquivos e limpeza | Confinamento implementado; risco de leitura durante geração | Controles existentes validados, BMPs publicados atomicamente | 403 em casos de confinamento, checksum, testes concorrentes, timeout e sanitizers | ATENDE nos cenários cobertos |
| Taxa por IP e padrão | Configuração presente | Validada com envio real | 1979,5 e 988,3 kbps observados | ATENDE |
| HTML isento e objetos limitados | HTML sem contabilização | HTML contado à parte com limitação de objetos | Mesmo corpo de 12 MiB, 0,0612 s e 4,5868 s | ATENDE |
| Compartilhamento por endereço | Esperas independentes por socket | Fila e prazo únicos por IP | Lotes de 2 e 4 TCPs abaixo de 2000 kbps | ATENDE |
| Controle de admissão | Reserva por conexões abertas | Reserva por resposta ativa e liberação em sucesso/erro | 503 sob carga, 200 quando libera, mesmo IP reutiliza reserva | ATENDE |
| RTT HTML–objeto | Primeiro não HTML, sem checar vínculo | Correlação por referência, conexão ou Referer, N/D quando insuficiente | Casos positivos e negativos no painel | ATENDE para as páginas estáticas e os limites documentados |
| Atraso fim a fim e banda | RTT com piso, banda derivada do tamanho de HTML | Aproximação RTT/2 e estimativa independente da banda útil | Fórmulas documentadas, logs e teste de banda | ATENDE como estimativa didática |
| Monitoramento | Painel sob mutex, contagem incompleta | Snapshot, atualizações de um segundo, contagem de respostas e bytes, capacidade e recusas | Logs de painel atuais e testes | ATENDE |
| Página com imagens | Dois BMPs geráveis | Dois recursos de 12.582.966 bytes com geração atômica | SHA-256, curl, wget e suíte | ATENDE |
| Avaliação com ferramentas e hosts distintos | PCAP/IPTraf históricos de loopback | Suítes e clientes atuais em loopback, tentativa de captura bloqueada | Logs atuais e guia para repetição | ATENDE PARCIALMENTE |
| READMEs e relatório | READMEs presentes, PDF da entrega | README por versão e suplemento atualizado com autoria e evidências | Documentos em V1, V2 e documentos | ATENDE |
| Artefatos de gestão e terceira versão | Git e referências ao Scrum/Trello. Documentação parcial | Lacunas e procedimentos registrados abaixo | PDF, Git e documentação | ATENDE PARCIALMENTE |

### Pendências e artefatos

- A equipe precisa repetir a captura da revisão com Wireshark/TCPdump e
  IPTraf-ng e registrar vazão e retransmissões em Ethernet e Wi-Fi a partir de
  hosts físicos ou de máquinas virtuais distintas. Estão pendentes a
  validação física do atraso e testes de navegador gráfico. A comparação de
  taxa configurada, vazão útil e vazão TCP deve ser anexada como novo ensaio.
- O documento oficial separado e os comentários da avaliação docente
  precisam ser fornecidos para confirmar a matriz e o template SBC. A
  descrição de três MVPs com detalhamento funcional de apenas dois requer
  esclarecimento. A terceira entrega existente contém a V2.
- O Git comprova o controle de versão. O PDF registra Trello, rodízio de
  papéis Scrum, intervalo da Sprint 2 e marcos previstos. A agenda e a
  rotação reportadas são registros da entrega anterior. Não há no checkout
  quadro exportado, designações nominais de Scrum Master, Product Owner ou
  Developers por sprint, nem Gantt verificável. A equipe pode reproduzir
  esses artefatos a partir de seus registros reais. A matriz inicial serve
  como documento de requisitos da revisão. As tabelas de avaliação, a suíte
  e o guia experimental constituem o plano de testes executável.
- Casos de uso cobertos na revisão. Navegante carrega HTML e seus objetos
  pelo mesmo TCP. Clientes distintos disputam admissão. Conexões do mesmo
  IPv4 dividem o ritmo de objetos. Operador observa reservas, taxas e
  estimativas durante as respostas. O guia reproduz cada fluxo com sockets
  automatizados ou comandos de terminal.

### Guia para apresentação

1. Mostre `main` e `serve` em ambas as versões. `main` abre o socket de
   escuta, aceita um TCP, registra o descritor e inicia uma Pthread. Em
   `serve`, `read_header` preserva bytes além de CRLF-CRLF, `parse_request`
   valida a mensagem, `open_resource` resolve dentro da raiz e `header`
   informa MIME e comprimento. O corpo é enviado em laço. A conexão continua
   até o fechamento anunciado, falha, timeout ou limite de requisições.
2. Mostre `admite`, `envia_objeto` e `conclui` na V2. Pergunta provável:
   como quatro sockets compartilham a reserva? Todos avançam o mesmo relógio
   de IPv4 por turnos. Cada bloco consome tempo proporcional aos bytes
   aceitos. A última resposta em curso devolve a reserva.
3. Mostre `correlaciona` e `painel`. Pergunta provável: qual a diferença entre
   RTT indireto, banda e REAL? O RTT depende de dois timestamps de chegada e
   da associação com o HTML. Banda usa o último objeto completo. REAL usa
   o envio agregado por janela. Nenhum deles é derivado apenas da taxa
   configurada.
4. Execute `make -C V1 test` e `make -C V2 check` para demonstrar HTTP e
   QoS. Para exibir o painel, execute a V2 com `./server 8080 www 5000 taxas.txt`
   e rode o curl de dois GETs do [README da V2](../V2/README.md). Use duas
   instâncias concorrentes para ver dois sockets sob a mesma reserva.
   Use o [roteiro experimental](../V2/COMO-VALIDAR.md) para demonstrar o
   limite de admissão e capturar os fluxos por IP.

## Referências e apoio de IA

Requisitos transcritos na solicitação, relatório acadêmico da terceira
entrega, Forouzan e Mosharraf e RFC 9110/9112. As referências originais
permanecem no PDF. A revisão usou OpenAI Codex no diagnóstico e nas
alterações de HTTP, encerramento, limitador, admissão, estimativas, painel,
geração de imagens, testes, roteiros e documentação. O apoio anterior
de OpenAI ChatGPT e Anthropic Claude consta no relatório histórico.
