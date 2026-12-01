# Auditoria e correção de vazão do servidor HTTP

## Diagnóstico inicial

A branch `main` começou limpa em `a4ea9efb7c0770605b7655083f2edb2be8a38b00`.
O diff entre esse commit e o HEAD inicial era vazio. A comparação anterior
usa seu pai explícito, `a0f3a4974e358afe14b2f0bc16a21cad3d81c2f4`.
O commit `7ecdd32` registra o fechamento histórico da terceira entrega.
O documento [auditoria-feedback-final](auditoria-feedback-final.md) também
descreve um estado intermediário incorporado por `a4ea9ef`.

O enunciado avulso e o arquivo `explicacao-correcao-vazao.pdf` estavam
indisponíveis no repositório e no histórico. Usei os apontamentos
transcritos na solicitação, o relatório histórico em PDF e a descrição
do enunciado em `1377481:terceira-entrega/documentos/explicacao-projeto.tex`.
Assim, a classificação cobre os pontos transcritos. O
`evidencias/revisao-v2/server-imagens.log` citado estava ausente, e a
execução atual gerou um novo log no diretório de evidências.

A V1 serve arquivos estáticos com uma pthread por TCP, HTTP/1.1
persistente, GET e HEAD. A V2 preserva essa arquitetura, com HTTP e
resolução de arquivos em `http.c`, QoS por IPv4, admissão e painel em
`server.c`. O relatório PDF entregue documenta experimentos e fórmulas
históricas. Este adendo descreve a implementação e os ensaios atuais.

| Apontamento | Classificação inicial | Verificação |
|---|---|---|
| Rajadas fixas de 8192 bytes | Parcialmente corrigido | O pai enviava 8192 bytes. O HEAD limitava o send, mas cada leitura de 8192 criava um bloco residual e alterava a cadência |
| Conexões ociosas no rateio | Confirmado, mas já corrigido | O pai dividia pelas conexões. O HEAD usa FIFO e relógio por IP |
| Espera relativa | Parcialmente corrigido | O HEAD já usa relógio monotônico absoluto, mas reiniciava cada intervalo no despertar efetivo e acumulava atrasos |
| Envio bloqueante de objetos | Confirmado, mas já corrigido | O HEAD libera cada turno antes de sondar TCP. Ajuste atual limita a espera cumulativa sem progresso |
| REAL por IP, inatividade e relógio | Parcialmente corrigido | Objetos e relógio estavam corretos no fluxo normal. HTML concluído podia sumir da amostra por IP. A reutilização da tabela podia descartar uma entrada com delta mesmo havendo entradas já amostradas |
| GLOBAL_CORPO e BANDA | Confirmado, mas já corrigido | Contadores separados. A duração de objeto completo é usada em BANDA |
| Admissão no accept | Confirmado, mas já corrigido | Em HEAD a reserva é por respostas de recursos existentes, com uma conclusão por admissão |
| RTT e atraso | Parcialmente corrigido | Estimativas separadas. Um timestamp de objeto anterior à navegação mais recente podia ser publicado por uma thread que chegasse depois ao mutex |
| Robustez V1 | Confirmado, mas já corrigido no fluxo normal | Falhas de I/O encerram o atendimento, parada atômica lock-free, MIME .htm, geração com temporário e substituição atômica |
| Experimentos de rede externa | Não foi possível validar | Ferramentas ou permissões indisponíveis e sem segundo host |

## Correções realizadas

| Arquivo e função | Causa e trecho relevante | Validação |
|---|---|---|
| `V2/src/server.c`, `tamanho_bloco`, `serve` | A leitura independente do quantum deixava resíduos a cada 8192 bytes. A leitura agora usa `min(left, bloco)`, com `bloco = min(8192, (uint64_t)taxa * 20 / 8)` para objetos. Em 1 kbps o bloco tem 2 bytes inteiros. As taxas inválidas continuam rejeitadas | Benchmark, integridade SHA-256, caso de 53 bytes a 1 kbps |
| `V2/src/server.c`, `envia_objeto` | O prazo anterior é reutilizado quando o atraso é de até meia duração do envio aceito. Após pausa maior, a base é o instante atual. A duração em ns é `ceil(bytes × 8.000.000 / kbps)`, com multiplicação de 64 bits e bloco de até 8192 bytes | Benchmark, janelas de 100 ms, compartilhamento e redistribuição |
| `V2/src/server.c`, `envia_objeto` | Um novo `poll` podia reiniciar o timeout. Agora a espera por espaço tem prazo monotônico de 10 s por tentativa de progresso, com reavaliação após EINTR | Dois clientes com recepção limitada, aborto, resposta íntegra de outro TCP e desligamento |
| `V2/src/server.c`, `painel`, `acha_ip` | O delta de HTML também mantém a linha da amostra. Entradas livres ou contabilizadas são preferidas no reaproveitamento | HTML de 532 bytes preservado após fechamento. Janela seguinte omite o IP. Totais globais seguem independentes |
| `V2/src/server.c`, `correlaciona` | `t_html` mantém o instante mais recente mesmo quando a estimativa volta a N/D. A publicação exige timestamp posterior | Suíte cobre associação, invalidação e casos negativos. A ordem adversa específica foi revisada no código |
| `V1/src/server.c` e `V2/src/server.c`, `serve` | Propagação do retorno de `error_response` no caminho raro de falha no segundo `fstat` | Suítes HTTP e sanitização. O erro de `fstat` nesse ponto foi revisado estaticamente |
| `V1/Makefile` | `check: test` expõe a suíte existente pelo comando solicitado | 26/26 |
| `V2/tests/test_v2.py` e `V2/tests/benchmark_vazao.py` | Regressões adicionais e benchmark reproduzível com dados brutos | Ver evidências desta auditoria |

### Concorrência, temporização e métricas

Cada IP atribui senhas sob o mutex. A thread só envia no seu turno, e
dorme até o prazo de `CLOCK_MONOTONIC` por `TIMER_ABSTIME`, com mutex
liberado e rechecagem após despertar. O envio é `MSG_DONTWAIT |
MSG_NOSIGNAL`. Cada turno avançado libera o seguinte, inclusive quando
o TCP retorna EAGAIN, EINTR ou falha. Em EAGAIN a espera por espaço fica
fora da fila. O laço de corpo atualiza o cursor pelos bytes aceitos, de
modo que uma escrita parcial deixa o restante para outra tentativa.
O primeiro bloco pode sair imediatamente. Um cliente ocioso não pega
senha. Conexões prontas com blocos equivalentes tendem à mesma vazão.

Enquanto um cliente ocupa seu IP, a entrada permanece estável. Um
mutex protege senhas, prazos, reservas, tabela, descritores registrados
e contadores. Leituras de arquivo, esperas, cabeçalhos e a impressão do
painel ocorrem fora do mutex. A parada atômica e o `shutdown` acordam
os sockets. O broadcast acorda a fila e o processo aguarda as threads
ativas e o painel. A emissão de logs pressupõe que o destino aceite
escritas. Um pipe que deixe de ser drenado pode bloquear a saída.

A reserva de um IP nasce na primeira resposta admitida e termina na
última conclusão, inclusive após envio interrompido. Cabeçalhos,
HTML ou HEAD de recursos existentes passam pela admissão. Somente
corpos não HTML passam pelo limitador. Erros HTTP têm tratamento
próprio, fora do contador global de corpos de recursos.

O painel consulta o relógio sob o mutex uma vez por amostra e atualiza
os deltas mesmo para IPs ociosos. `OBJ_REAL` mede corpo de objetos
aceito pelo TCP por IP na última janela. `GLOBAL_CORPO` informa
objetos, HTML e total. Sob rotatividade suficiente para esgotar a
tabela de 128 entradas reutilizáveis com amostras pendentes, a linha
por IP pode ser descartada. O total global mantém os bytes. `BANDA`
usa o corpo do último objeto completo e sua duração no servidor, em
kbps. `RTT_IND` mede o intervalo entre cabeçalhos de HTML e objeto
vinculado. `ATRASO_EST` divide esse intervalo por dois sob a hipótese
didática de simetria. Cabeçalhos HTTP, ACKs, retransmissões, TCP/IP e
enlace são camadas a registrar separadamente na captura.

## Resultados experimentais

### Suítes

| Rodada | V1 | V2 |
|---|---:|---:|
| Inicial, binários recompilados com `make -B` | 26/26, target `test` | 35/35, target `check` |
| Atual, `make -C V1 check` e `make -C V2 check` | 26/26 | 38/38 |
| Atual, executáveis alternativos ASan/UBSan | 26/26 | 38/38 |

A execução inicial de `make -C V1 check` confirmou que o target ainda
não existia. O sandbox negou criação de sockets TCP e as suítes de
integração foram executadas fora dele. Os binários instrumentados foram
compilados com GCC e `-std=c11 -g -O1 -fno-omit-frame-pointer -fno-pie
-no-pie -fsanitize=address,undefined -pthread`; a V2 inclui
`V2/src/http.c`. As suítes foram executadas com `SERVER_BINARY`
apontando para esses binários, `ASAN_OPTIONS=abort_on_error=1` e
`UBSAN_OPTIONS=halt_on_error=1`. O TSan compilou e falhou antes de
executar a aplicação com `unexpected memory mapping`, seguido de
saída 139 na tentativa fora do sandbox. Sem validação dinâmica de races.

Os [resultados brutos](../evidencias/auditoria-codex/) incluem linhas
de base, saídas instrumentadas, painel e CSV. A redistribuição medida
foi 2015,9 kbps, depois 991,9 + 1023,9 kbps, depois 2015,8 kbps.
No ensaio prolongado a 1000 kbps, o cliente recebeu 1000,9 kbps e as
janelas internas de 100 ms ficaram entre 1000 e 1000 kbps. O painel
observou entre 999,7 e 999,9 kbps nas janelas estáveis de cerca de 1 s.
A suíte de concorrência entregou 256 respostas íntegras em 32 TCPs.

### Reprodução histórica

```bash
mkdir -p /tmp/redes-bin
git show a4ea9ef^:V2/src/server.c > /tmp/redes-bin/antes.c
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror /tmp/redes-bin/antes.c -o /tmp/redes-bin/antes -pthread
make -C V2 all fixtures
python3 V2/tests/benchmark_vazao.py --antes /tmp/redes-bin/antes --saida evidencias/auditoria-codex/benchmark.json
```

O método usa o corpo de `imagem1.bmp` em loopback, IP de origem
`127.0.0.5` e `127.0.0.6` no teste de IPs independentes. Mede 40
janelas de 100 ms após cerca de 200 ms de aquecimento. A conexão
ociosa recebe o HTML antes de iniciar a medição da imagem. A tolerância
é 8% para a média por IP, 15% para a divisão por fluxo e 35% por janela,
que acomoda o deslocamento de um bloco de 20 ms em uma fronteira de
amostra. O erro percentual é absoluto em relação à taxa configurada.
Uma leitura cliente pode combinar ou dividir escritas TCP.

| Cenário | Configurado (kbps) | Antes (kbps) | Atual (kbps) | Erro atual | Status |
|---|---:|---:|---:|---:|---|
| 500 kbps, 1 TCP | 500 | 491.52 | 500.00 | 0.00% | Aprovado |
| 500 kbps, 1 TCP + ociosa | 500 | 245.76 | 500.00 | 0.00% | Aprovado |
| 1000 kbps, 1 TCP | 1000 | 983.04 | 1000.00 | 0.00% | Aprovado |
| 1000 kbps, 1 TCP + ociosa | 1000 | 491.52 | 1000.00 | 0.00% | Aprovado |
| 2000 kbps, 1 TCP | 2000 | — | 2000.00 | 0.00% | Aprovado |
| 3000 kbps, 1 TCP | 3000 | — | 3000.00 | 0.00% | Aprovado |
| 2000 kbps, 2 TCPs | 2000 | — | 2000.00 | 0.00% | Aprovado |
| 2000 kbps, 4 TCPs | 2000 | — | 2000.00 | 0.00% | Aprovado |
| IPs independentes (127.0.0.5) | 2000 | — | 2000.00 | 0.00% | Aprovado |
| IPs independentes (127.0.0.6) | 3000 | — | 3000.00 | 0.00% | Aprovado |

Estabilidade por janela de 100 ms. Taxas e desvio em kbps.

| Cenário | Mínimo antes | Máximo antes | Desvio-padrão antes | Janelas sem bytes antes | Atual mínimo/máximo |
|---|---:|---:|---:|---:|---:|
| 500 kbps, 1 TCP | 0.00 | 655.36 | 283.78 | 10/40 | 500.00/500.00 |
| 500 kbps, 1 TCP + ociosa | 0.00 | 655.36 | 317.27 | 25/40 | 500.00/500.00 |
| 1000 kbps, 1 TCP | 655.36 | 1310.72 | 327.68 | 0/40 | 1000.00/1000.00 |
| 1000 kbps, 1 TCP + ociosa | 0.00 | 655.36 | 283.78 | 10/40 | 1000.00/1000.00 |

Na rodada atual, nenhum IP teve janela sem bytes e o desvio por IP nas
40 janelas foi 0,0 kbps. Cada janela contém cinco blocos no ensaio
individual. Essa agregação tem resolução de um bloco por janela e os
resultados valem para a janela e ambiente medidos. Com dois TCPs, cada
um recebeu 1000 kbps. Com quatro, cada um recebeu 500 kbps. Os IPs
independentes receberam 2000 e 3000 kbps simultaneamente.

As maiores leituras recebidas caíram de 8192 para 1250 bytes a 500 kbps
e para 2500 bytes a 1000 kbps. A diferença nos valores históricos veio
principalmente da janela curta e do instante de início. A medição desta
auditoria excluiu o aquecimento e usou janelas fixas. O pai também
tem espera relativa e divide a taxa pelo número de TCPs. Os resultados
confirmam o rateio indevido, as janelas vazias e a correção na versão
atual. Leituras da aplicação e segmentos da captura são unidades
diferentes.

- [Dados brutos por leitura e por janela](../evidencias/auditoria-codex/benchmark.json)
- [Vazão em janelas de 100 ms antes e depois](../evidencias/auditoria-codex/janelas.svg)
- [Vazão configurada, observada, por IP e erro percentual](../evidencias/auditoria-codex/comparacao.svg)
- [Vazão por fluxo e redistribuição](../evidencias/auditoria-codex/compartilhamento.svg)

## Pendências

- IPTraf-ng e T25. `iptraf` e `iptraf-ng` estavam ausentes. T25 segue
  pendente. O procedimento inclui filtro por fluxo, janela estável e
  documentação da unidade e sentido. [Roteiro](../V2/COMO-VALIDAR.md#registro-do-t25-e-ensaio-entre-hosts)
- Captura de pacotes. tcpdump e Wireshark estão instalados. A captura
  em `lo` foi negada pelo sistema e dumpcap teve execução negada.
  tshark estava ausente. Intervalos de segmentos, retransmissões e
  vazão de interface ainda precisam de captura atual com permissões
  adequadas. [Roteiro](../V2/COMO-VALIDAR.md#verificar-distribuição-temporal)
- Dois computadores. Ethernet e Wi-Fi seguem pendentes de validação
  externa. Os ensaios atuais foram todos em loopback. [Roteiro](../V2/COMO-VALIDAR.md#registro-do-t25-e-ensaio-entre-hosts)
- Concorrência instrumentada. Repetir TSan em host compatível.
  A contabilização de um retorno positivo parcialmente aceito foi
  auditada pelo cursor e pelos contadores. O ensaio com dois leitores
  parados exercita backpressure e integridade do fluxo ativo, sem
  instrumentar o valor de retorno de cada chamada de sistema.
