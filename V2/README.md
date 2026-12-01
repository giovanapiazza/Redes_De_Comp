# Segunda versão — servidor HTTP/1.1 com QoS

Equipe: Giovana Piazza, Luis Felipe Maccalli e Vitor Moreira.

A V2 mantém o servidor concorrente e persistente da [V1](../V1/README.md) e
acrescenta admissão, limitação agregada por IPv4 e monitoramento em terminal.

## Compilar, executar e testar

```bash
cd V2
make
make fixtures
./server 8080 www 5000 taxas.txt 2> server.log
```

O formato é `./server PORTA DIRETORIO_WEB VAZAO_MAX_KBPS [ARQUIVO_TAXAS]`.
Dependências para compilar e executar: Linux, GCC e Make. Python 3 gera os
dois BMPs de 12 MiB e executa os testes. O arquivo de configuração aceita
uma linha `IPv4 KBPS` por endereço, comentários com `#` e linhas vazias.
Taxas e capacidade devem ser inteiros de 1 a 1.000.000.000 kbps. Omitir o
arquivo usa `taxas.txt`, se existir. O limite para IPs não cadastrados é
1000 kbps. A conversão é `bytes/s = kbps × 1000 / 8`.

```bash
curl --noproxy '*' --http1.1 -v \
  -o /dev/null http://127.0.0.1:8080/ \
  -o /dev/null http://127.0.0.1:8080/imagem1.bmp
make check
```

`make check`, `make teste` e `bash teste.sh` executam a mesma suíte, que sobe
seus próprios servidores. Os testes de pipeline usam um único socket e enviam
as requisições juntas antes de ler qualquer resposta. O diretório de saída padrão é `V2/results/`;
`RESULTS_DIR` permite escolher outro. Os roteiros de captura, wget e ensaios
em rede física estão no [guia experimental](COMO-VALIDAR.md).

## Admissão e ritmo de envio

- Uma resposta a um recurso existente exige que caiba a taxa integral do
  IP. O primeiro atendimento ativo reserva a taxa, os seguintes compartilham
  a reserva e a última resposta concluída ou abortada a libera. Um TCP ocioso
  continua apto a enviar requisições. Sem capacidade, a resposta é 503 com
  fechamento. Arquivos inexistentes ou requisições inválidas retornam seus
  próprios erros.
- Cada IPv4 tem uma fila FIFO de blocos e um próximo instante elegível de
  envio. O intervalo de um bloco é `8 × bytes / (1000 × taxa_kbps)` segundos.
  O relógio monotônico e o número de bytes aceitos pelo TCP determinam quando
  o próximo bloco pode sair. O primeiro bloco pode sair de imediato. Blocos
  usam `min(8192, taxa_kbps × 20 / 8)` bytes, com divisão inteira aplicada
  antes da leitura do arquivo. Em 500, 1000, 2000 e 3000 kbps, são 1250,
  2500, 5000 e 7500 bytes. O último bloco pode ser menor. O prazo anterior
  absorve atrasos de até meia duração do bloco. Após pausas maiores, o cálculo
  recomeça no instante atual. Uma conexão que aguarda espaço no TCP libera
  o turno e volta ao fim da fila quando pode escrever.
- HTML (`.html` e `.htm`) ocupa uma reserva durante a resposta e seu corpo
  é contado separadamente. A espera de QoS só se aplica a corpos de
  objetos. Capacidade reservada é um limite de admissão para taxas de
  objeto. O tráfego HTML, os cabeçalhos e os erros podem elevar a vazão da
  interface acima dessa capacidade por períodos curtos.

## Painel e estimativas

O painel atualiza a cada segundo. As linhas representam IPs com resposta em
curso ou bytes de corpo enviados na última janela, inclusive HTML. Uma linha
pode ter TCP/RESP/OBJ zerados quando a transferência terminou entre amostras.
Mostra sockets TCP, respostas e transferências de objetos em curso,
limite configurado, capacidade total/reservada/disponível, recusas e bytes de
corpo. OBJ_REAL usa a diferença de bytes de objetos entre amostras. GLOBAL_CORPO
informa objetos, HTML e soma a partir de contadores independentes do ciclo de
vida das entradas por IP. Sua duração é a janela em segundos medida sob mutex.
Os contadores são mantidos enquanto houver espaço para aquele IP na tabela.
Na reutilização das 128 entradas, o servidor prioriza as livres ou já
amostradas. Se todas as entradas reutilizáveis contiverem bytes pendentes,
o total global preserva esses bytes e o painel pode perder a linha por IP.

- **RTT indireto** em ms = timestamp do cabeçalho do primeiro objeto
  referenciado solicitado menos timestamp do cabeçalho do HTML, em
  `CLOCK_MONOTONIC`. Na mesma conexão, o servidor pode inferir o vínculo se
  o objeto estiver na página. Entre conexões do mesmo IPv4, exige `Referer`
  local da página e um candidato inequívoco. HEAD, objetos alheios e
  requisições de objeto já identificadas no buffer de pipeline não geram
  amostra. O primeiro objeto observado pode ser a segunda imagem se a
  primeira veio do cache. A tabela guarda as últimas oito navegações por IP
  por até 30 s para correlação. A inspeção lê até 64 KiB de HTML e extrai
  até 12 referências locais em atributos suportados. Não resolve URLs
  geradas por JavaScript, `srcset` ou `<base>`. IPs compartilhados por
  NAT, ausência de Referer em conexões distintas e sobreposição de
  navegações podem impedir a associação. A resolução de exibição é de
  0,001 ms. Uma nova página invalida a amostra anterior do IP quando foi recebida
  depois dela. O intervalo inclui transferências, escalonamento e processamento
  do cliente e do servidor.
- **Atraso fim a fim didático** em ms = RTT indireto / 2, sob hipótese de
  simetria. Tem as mesmas fontes de viés e serve como aproximação,
  dependente da navegação.
- **BANDA** em kbps = `8 × bytes_do_último_objeto_completo /
  (1000 × duração_em_segundos)`. Duração medida no servidor, do início da
  resposta até o último byte do corpo aceito pelo TCP. Estima banda útil da
  transferência no regime observado, condicionada ao QoS, à concorrência,
  ao buffer do socket e à rede. Capacidade física do enlace e vazão
  recebida pelo cliente requerem medições próprias.
- **OBJ_REAL** em kbps = `8 × delta_bytes_objetos / (1000 × delta_segundos)`.
  É o envio agregado do IP na janela atual. O painel exibe `N/D` para
  estimativas ainda indisponíveis ou com mais de 30 s.

O servidor é didático, IPv4, sem TLS, com GET e HEAD, até 128 conexões e
cabeçalhos de até 16 KiB. O teto padrão é 100 requisições por TCP e pode ser
alterado com `FARC_MAX_REQUESTS=3 ./server 8080 www 5000 taxas.txt`. Após a
última resposta, o servidor anuncia `Connection: close` e descarta bytes
pendentes por até 200 ms para favorecer o encerramento ordenado. O prazo
para completar o próximo cabeçalho é de 10 s.

`src/http.c` analisa requisições, monta respostas, resolve caminhos e fornece
MIME. `src/server.c` reúne fluxo TCP, threads, admissão, ritmo e medição.
A [auditoria pelo feedback](../documentos/auditoria-feedback-final.md)
registra a evidência por cenário e as notas técnicas desta revisão.

## Autoria e referências

A equipe registrou apoio de OpenAI ChatGPT e Anthropic Claude no código,
testes e relatório da entrega anterior. Nesta revisão, OpenAI Codex auxiliou
nas alterações de HTTP e encerramento, QoS, correlação e métricas, painel,
geradores, testes, roteiros e documentação.

Materiais da disciplina 2026/2, Forouzan e Mosharraf, RFC 9110 e RFC 9112
são as referências indicadas na entrega. Os resultados antigos continuam no
[PDF original](../documentos/relatorio-terceira-entrega-final.pdf). Consulte o
[suplemento técnico](../documentos/revisao-validacao.md) para esta revisão.
