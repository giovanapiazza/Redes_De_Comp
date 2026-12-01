# Auditoria técnica baseada no feedback docente

> Registro histórico do ciclo incorporado em `a4ea9ef`. As referências a
> comportamentos que “já existiam” incluem a árvore intermediária daquela
> revisão. O pai `a0f3a49` é a referência reproduzível imediatamente anterior
> ao commit. A distinção entre essa referência, o ciclo intermediário e o
> código atual consta na [auditoria de vazão](auditoria-correcao-vazao-codex.md).

A referência inicial é a [matriz anterior às alterações](auditoria-feedback-inicial.md).
O enunciado separado segue ausente. A comparação usa os requisitos fornecidos, o
PDF histórico e o código efetivamente disponível. O servidor da demonstração na
porta 8080 foi encerrado e a conexão à porta deixou de responder. As suítes usam
outras portas e encerram seus processos.

## Parecer de conformidade

| Comentário do professor | O problema existia? | Correção realizada | Arquivo e função | Evidência | Situação final |
|---|---|---|---|---|---|
| Atraso confundido com tempo de envio | A fórmula já separava os conceitos. O rótulo era pouco explícito | Painel mostra ATRASO_EST e RTT_IND | V2/src/server.c, painel e conclui | T16, T21 | CORRETO como aproximação |
| Estimativa incorreta de RTT | Associação por referência já existia. Uma navegação nova podia manter uma amostra antiga | Invalidação da amostra anterior, com teste de segunda página | V2/src/server.c, correlaciona | T16–T19 e painel-rtt-nova | CORRETO no escopo documentado |
| Divisão de taxa por IP | A fila e o relógio compartilhados já existiam | Preservados. Testada entrada e saída de concorrente | V2/src/server.c, envia_objeto | T05–T08 | CORRETO |
| Taxa de transmissão incorreta | O código já usava kbps decimais e contabilizava bytes aceitos | Preservado | V2/src/server.c, carrega_taxas e envia_objeto | T01–T04, T09, T21 | CORRETO em loopback |
| Uso inadequado de usleep | Não havia usleep no caminho de envio | Preservado. O relógio absoluto inclui tempo de envio e de processamento até o próximo turno | V2/src/server.c, envia_objeto | T01–T08, T23 | NÃO SE APLICA |
| Rajadas elevadas | Não havia medição temporal recente. O código já limitava o bloco a cerca de 20 ms de dados e 8192 B | Medição em janelas de 100 ms e roteiro de captura | V2/src/server.c, envia_objeto e V2/tests/test_v2.py, janela_vazao | T23 | Validado no receptor em loopback. Captura de pacotes pendente |
| Vazão inconsistente na interface | O painel descartava linhas de transferências já encerradas e não tinha vazão global de corpo | Relógio amostrado junto dos contadores. Totais globais de HTML e objetos e uma última janela por IPv4 | V2/src/server.c, painel, serve e envia_objeto | T20, T22–T23 e curl/wget | CORRETO na medição de corpo em loopback |
| HTTP Pipelining incorreto | O buffer já preservava a sobra da leitura. Faltava prova direta na V2 | Testes com um TCP, três respostas ordenadas e BMP íntegro. Teste adicional fragmenta a primeira requisição | V2/src/server.c, read_header e serve | T12–T14 | CORRETO |
| Teto de requisições | Existia teto fixo e timeout. O código fechava o socket diretamente após a resposta final | Teto configurável, fechamento da escrita e descarte limitado de bytes excedentes | V2/src/server.c, main, serve e fecha_resposta | T15, inclusive cabeçalho excedente de 20 KiB | CORRETO no teste |
| robots.txt e outros pedidos adicionais | O servidor já verificava a lista de referências. favicon.ico usava MIME genérico | MIME de favicon.ico e testes com arquivos presentes | V2/src/http.c, mime e open_resource. V2/src/server.c, correlaciona | T17–T19 | CORRETO |
| Código monolítico | HTTP, acesso a arquivos, sockets, QoS e métricas estavam no mesmo fonte | HTTP e arquivos extraídos para módulo próprio | V2/src/http.c, http.h e Makefile | GCC e suíte completa | Melhorado. QoS e painel ainda vivem no servidor |
| Validação com IPTraf | A evidência anterior pertence à entrega histórica | Roteiro atualizado. IPTraf não está instalado neste ambiente | V2/COMO-VALIDAR.md | T25 | NÃO EXECUTADO |
| Controle de admissão | Reserva única por IP e capacidade em tempo de execução já implementadas | Preservado e revalidado após encerramento e desconexão | V2/src/server.c, admite e conclui | T10 e T24 | CORRETO |

Na matriz de 13 itens, a classificação inicial identificou quatro lacunas de
implementação corrigidas neste ciclo: amostra antiga de RTT, fechamento e
configuração do teto, visibilidade da vazão no painel e concentração do HTTP
no servidor. Cinco itens já estavam atendidos em código, considerando atraso,
divisão, taxa, tratamento de robots e admissão. Um apontamento era inaplicável
(uso de usleep) e três tinham lacuna experimental (rajadas, pipeline V2 e
IPTraf). A melhoria de MIME para favicon é adicional à contagem.

## Método e leitura das métricas

A thread conclui o cabeçalho do HTML no instante monotônico `t0` e o do
primeiro recurso local efetivamente observado no instante `t1`. Para associar
o recurso, a V2 usa o mesmo TCP ou, entre TCPs do mesmo IPv4, um Referer local
inequívoco e uma das referências extraídas do HTML. Pedidos sem vínculo,
HEAD e objetos identificados como já presentes no buffer do pipeline ficam
fora da amostra. Se a primeira imagem veio do cache, outro recurso
referenciado pode ser o primeiro observado. O RTT indireto é
`(t1 − t0) / 1.000.000` em ms quando o relógio está em ns. O painel exibe
metade como aproximação didática unidirecional, sob hipótese de simetria.
Ela inclui efeitos do HTTP, do processamento e da (possível) transferência
do HTML. A disponibilidade dos dados depende de cache, Referer e ausência de
ambiguidade. TCP já enfileirado no kernel pode ser indistinguível de chegada
posterior se o trecho ainda não estiver no buffer da aplicação.

Tempo de transmissão é serialização em bits dividida pela taxa efetiva.
Propagação depende do percurso e do meio. Atraso fim a fim soma propagação,
serialização, filas e processamento em uma direção. RTT envolve a ida e a
volta. Tempo de transferência do objeto inclui todo o envio e as esperas de
QoS e do TCP. Ele entra na estimativa de banda útil do último objeto completo,
em `8 × bytes / (1000 × duração_s)`, e fica separado do atraso. A vazão
observada usa essa mesma conversão com o delta de bytes na janela real.
OBJ_REAL conta bytes de corpo de objetos aceitos pelo TCP por IPv4. Na
primeira atualização de um IP, sua janela começa quando a entrada é criada,
e pode ser um pouco menor que a janela global.
GLOBAL_CORPO soma os corpos enviados de objetos e de HTML. A taxa configurada
e a capacidade reservada são parâmetros de política. Cabeçalhos, quadros,
ACKs e retransmissões aparecem conforme a ferramenta de captura utilizada.

Em `envia_objeto`, o horário lido antes da chamada não bloqueante de send
ancora o próximo prazo. A diferença até esse prazo já desconta o tempo
consumido por send e pelo código executado. A fórmula em nanossegundos é
`ceil(bytes_aceitos × 8.000.000 / taxa_kbps)`. O bloco máximo é
`min(8192, taxa_kbps × 20 / 8)` bytes, começando sem espera acumulada.
Em 500, 1000 e 2000 kbps isso limita cada turno a 1250, 2500 e 5000 bytes,
respectivamente. Blocos menores suavizam a aplicação e aumentam chamadas de
sistema e despertares. O prazo reinicia no instante efetivo de cada bloco,
sem crédito por ociosidade ou compensação tardia em rajada. TCP pode reagrupar
os bytes. O agendador não promete vazão física instantânea nem recuperação do
atraso de escalonamento.

## Validação dos 26 cenários

Comandos e ambientes:

- **V1:** `RESULTS_DIR=/tmp/farc-feedback-v1 make -C V1 test`.
- **V2, antes:** `RESULTS_DIR=/tmp/farc-feedback-baseline make -C V2 check`.
- **V2, depois:** `RESULTS_DIR=/tmp/farc-feedback-final-v2 make -C V2 check`.
- **V2 instrumentada:** binário compilado com `gcc -std=c11 -g -O1 -Wall -Wextra -Wpedantic -Werror -pthread -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie -no-pie V2/src/server.c V2/src/http.c -o /tmp/farc-feedback-san`. Execução com `ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 SERVER_BINARY=/tmp/farc-feedback-san RESULTS_DIR=/tmp/farc-feedback-final-san python3 V2/tests/test_v2.py`.
- **Ensaios manuais:** curl HTTP/1.1 e wget em paralelo na porta 18198; 96000 kbps por IP, ambos em loopback. `cmp` e `sha256sum` conferiram os BMPs. Tentativas de captura com `tcpdump -i lo -nn -s 0 -w tcpdump.pcap 'tcp port 18198'` e `dumpcap -P -i lo -a duration:6 -f 'tcp port 18198' -w dumpcap.pcap`.
- **Reprodução:** [roteiro de captura e pipeline](../V2/COMO-VALIDAR.md). Os JSONs e os artefatos referenciados abaixo estão em [evidencias/auditoria-feedback](../evidencias/auditoria-feedback/).

| ID | Comando / evidência | Configuração e esperado | Observado | Situação e alcance |
|---|---|---|---|---|
| T01 | V2, v2.json | Cadastrado 500 kbps, 256 KiB | 499,3 kbps | Aprovado em loopback |
| T02 | V2, v2.json | Cadastrado 1000 kbps, 256 KiB | 997,9 kbps | Aprovado em loopback |
| T03 | V2, v2.json | Cadastrado 2000 kbps, 1 MiB | 1996,3 kbps | Aprovado em loopback |
| T04 | V2, v2.json | IP não cadastrado, padrão 1000 kbps | 995,9 kbps | Aprovado em loopback |
| T05 | V2, v2.json | 2 TCPs, agregado 2000 kbps | 1991,3 kbps no lote | Aprovado em loopback |
| T06 | V2, v2.json | 4 TCPs, agregado 2000 kbps | 1991,3 kbps no lote | Aprovado em loopback |
| T07 | V2, v2.json | Início com 1 TCP e entrada de outro TCP do mesmo IPv4 | 1992,2 kbps sozinho, 996,1 e 996,1 kbps no par | Aprovado, janelas de cerca de 1,25 s |
| T08 | V2, v2.json | Saída da segunda conexão, recuperar taxa na primeira | 1992,2 kbps após saída | Aprovado em loopback |
| T09 | V2, v2.json | Duas origens IPv4, 2000 e 3000 kbps | 1997,0 e 2981,9 kbps | Aprovado em loopback, uma máquina |
| T10 | V2, v2.json | Capacidade 4000; IP de 3000 chega durante resposta de IP de 2000 | 503 sob carga, 200 depois | Aprovado |
| T11 | V1 e V2, JSONs | Reutilizar TCP sem mudar de socket | HTML e imagens no mesmo TCP com checksum | Aprovado |
| T12 | V2, pipeline-100-False.log | 3 GETs antes da primeira leitura | 200/404/200, BMP de 12.582.966 bytes com SHA-256 conferido, um socket | Aprovado |
| T13 | V1 e V2, pipeline-100-True.log | Primeiro cabeçalho fracionado em duas escritas | 200/404/200 em ordem e BMP íntegro | Aprovado |
| T14 | V2, pipeline-100-False.log | GETs curtos enviados juntos na mesma escrita | Três respostas completas em ordem | Aprovado, sem instrumentar a divisão interna de recv |
| T15 | V2, pipeline-3-False.log | Teto 3, quarta requisição já enfileirada | Terceira resposta completa, close e EOF | Aprovado |
| T16 | V2, v2.json | HTML e imagem referenciada, no mesmo TCP e entre TCPs com Referer | Amostras válidas de RTT; cache simulado pela escolha da segunda imagem | Aprovado para associação e unidade |
| T17 | V2, v2.json | HTML, robots.txt existente e imagem mais de 1 s depois | 200 para robots e RTT associado à imagem | Aprovado |
| T18 | V2, v2.json | HTML, fixture favicon.ico como recurso estático e imagem mais de 1 s depois | 200, MIME ICO e RTT associado à imagem | Aprovado |
| T19 | V2, v2.json | Imagem direta sem HTML | N/D | Aprovado |
| T20 | V2, v2.json | 12 MiB rotulados HTML, sem atraso artificial | 0,0555 s | Aprovado |
| T21 | V2 e clientes externos, v2.json e SHA-256 | Mesmo tamanho rotulado BMP a 24000 kbps | 4,3349 s na suíte, integridade confirmada | Aprovado |
| T22 | V2, painel-janelas.txt | 1000 kbps, janela global de cerca de 1 s versus cliente | 996,3 kbps no cliente; 977,3 e 1008,5 kbps nas janelas estáveis | Aprovado para bytes de corpo |
| T23 | V2, vazao-100ms.csv e SVG | Janelas de 100 ms no receptor, IP a 1000 kbps | 855,36 e 1110,72 kbps nas janelas interiores; maior leitura 2500 B | Aprovado no receptor. Captura física não executada |
| T24 | V2, v2.json | Abortar BMP e liberar reserva | Outro IP obtém 200 após a desconexão | Aprovado |
| T25 | Roteiro IPTraf | Comparar ferramenta e painel | IPTraf/IPTraf-ng indisponíveis | NÃO EXECUTADO |
| T26 | V2, v2.json | 32 TCPs simultâneos, 8 GETs por TCP | 256 respostas 200 e corpos íntegros | Aprovado em loopback |

Cenários obrigatórios: 25 executados, 25 aprovados, 0 reprovados na rodada final e 1 não executado (T25). Suítes: V2 inicial 25/25, V1 final 26/26, V2 final 35/35 e V2 instrumentada 35/35. Dois testes novos falharam na primeira execução por uso de HTTPConnection como gerenciador de contexto. Foram corrigidos com contextlib.closing e aprovados nas duas execuções finais. No ensaio com curl e wget, cada BMP teve 12.582.966 bytes e hashes iguais aos originais. O curl recebeu o BMP em 2,309879 s (43,58 Mbps úteis), enquanto o painel somou 88,60 Mbps de objetos em uma janela estável com dois clientes. A taxa do curl é individual, e a do painel nessa linha é agregada. Wireshark estava instalado. TCPdump e dumpcap não conseguiram abrir uma captura neste ambiente. As capturas antigas permanecem no repositório. Nenhum teste entre hosts distintos, Ethernet ou Wi-Fi foi executado nesta rodada.

## Avaliação técnica simulada

Estas notas são um parecer técnico próprio. Os comentários negativos que
ainda cabem concentram-se na avaliação em rede física, na interpretação da
aproximação de atraso e na organização residual da V2. O código pode ser
demonstrado com IPTraf e Wireshark pelo roteiro, mas esse uso ainda precisa
ser repetido presencialmente com o código atual. A maior exposição a perda
de nota é a ausência dessa evidência, seguida da associação de navegações
ambíguas atrás de NAT e da necessidade de apresentar a estimativa de atraso
com suas hipóteses.

| Categoria | Nota / 10 | Justificativa |
|---|---:|---|
| HTTP/1.1 | 9 | GET e HEAD, framing e erros exercitados. Servidor estático IPv4 para o escopo acadêmico |
| Conexões persistentes | 9 | Reuso, timeout e teto com fechamento sinalizado |
| HTTP Pipelining | 9 | Três respostas ordenadas, fragmentação, hashes e teto excedido no mesmo TCP |
| Concorrência | 9 | 32 TCPs simultâneos com 256 respostas corretas e testes sanitizados |
| Controle de vazão | 9 | 500, 1000 e 2000 kbps no cliente com relógio monotônico e envios parciais contabilizados |
| Compartilhamento de banda | 9 | Agregados com 2 e 4 conexões e redistribuição em execução |
| Controle de admissão | 9 | 503, reutilização da reserva pelo mesmo IPv4, recuperação após saída e padrão de 1000 |
| Estimativa de RTT | 8 | Método HTML–objeto testado. Cache, Referer, NAT e filas do TCP limitam a inferência |
| Cálculo de atraso | 7 | Hipótese de simetria explícita. Estimativa da navegação, sem validação física |
| Controle de rajadas | 8 | Blocos ligados à taxa e série de 100 ms. Segmentação física pendente |
| Monitoramento | 9 | Contadores separados e comparação com receptor. Captura e IPTraf atuais pendentes |
| Organização do código | 8 | Módulo HTTP separado. Arquivo principal conserva QoS, métrica, admissão e fluxo de conexões |
| Avaliação experimental | 7 | 25 cenários em loopback, sem IPTraf e sem topologia externa nesta auditoria |
| Documentação | 9 | Matriz, procedimentos, fórmulas, limites e logs. Texto oficial separado indisponível |

Arquivos desta rodada: `V2/src/server.c`, `V2/src/http.c`, `V2/src/http.h`,
`V2/Makefile`, `V2/tests/test_v2.py`, `V2/README.md`, `V2/COMO-VALIDAR.md`,
`.gitignore`, os dois documentos de auditoria e as novas evidências.
`documentos/revisao-validacao.md` recebeu o ajuste do comando de compilação
instrumentada. A V1 foi recompilada e testada sem mudanças no código nesta
rodada. OpenAI Codex auxiliou na auditoria, implementação, testes e relatórios.
