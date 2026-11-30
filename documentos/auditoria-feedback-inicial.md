# Matriz inicial da auditoria pelo feedback

Base analisada: a árvore de trabalho após a primeira revisão, o PDF histórico,
os testes, os registros de loopback e os comentários fornecidos. O enunciado
separado segue ausente. A V1 mantém o servidor concorrente, e a V2 contém
HTTP, QoS, métricas e painel. A cópia histórica é preservada.

| Comentário do professor | Situação atual | Arquivo | Função | Evidência | Correção necessária |
|---|---|---|---|---|---|
| Atraso como tempo de envio | CORRETO | V2/src/server.c | correlaciona, painel, conclui | RTT é diferença de cabeçalhos; atraso é metade do intervalo, sob hipótese didática; duração do objeto entra apenas em BANDA | Tornar a hipótese visível no rótulo |
| Forma e localização do RTT | PARCIALMENTE CORRETO | V2/src/server.c | serve, correlaciona, le_referencias | Monotônico, referências locais, mesmo TCP ou Referer inequívoco. RTT anterior pode permanecer visível durante nova navegação sem amostra | Invalidar a amostra anterior quando a nova navegação começa; preservar correlação |
| Conexões concorrentes do mesmo IP | CORRETO | V2/src/server.c | acha_ip, envia_objeto | Relógio e fila FIFO por IP, registros anteriores de 2 e 4 fluxos | Medir entrada e saída dinâmica |
| Taxa / uso de usleep | CORRETO | V2/src/server.c | envia_objeto | Prazo calculado antes de send pelo número de bytes aceitos e espera absoluta monotônica; aceita envios parciais | Preservar e medir 500, 1000 e 2000 kbps |
| Rajadas elevadas | NÃO VALIDADO | V2/src/server.c | envia_objeto | Blocos no máximo proporcionais a 20 ms e limitados a 8192 B. Suíte anterior mede médias, sem distribuição temporal recente | Medir janelas no cliente e repetir captura se possível |
| Vazão estranha no painel | PARCIALMENTE CORRETO | V2/src/server.c | painel, serve, envia_objeto | REAL inclui objetos. Painel oculta IPs que completam antes da amostra; faltam taxas globais e HTML em janela; relógio amostrado antes do mutex | Alinhar relógio e contadores e divulgar totais globais |
| Pipelining | NÃO VALIDADO na V2 | V1/src/server.c e V2/src/server.c | read_header, serve | Buffer preservado. V1 tem teste; suíte V2 prova somente reutilização sequencial | Demonstrar em um TCP, com integridade e fragmentação |
| Teto persistente | PARCIALMENTE CORRETO | V2/src/server.c | serve | Teto de 100, fecha na resposta 100, timeout de 10 s. Sem configuração ou teste V2 com sobra no pipeline | Tornar configuração opcional e testar a última resposta seguida do fechamento |
| robots.txt | CORRETO no caso previsto | V2/src/server.c | open_resource, correlaciona | Ausência retorna 404; arquivo existente usa fluxo normal; lista de referências protege RTT | Demonstrar inclusive arquivo existente, favicon e imagem direta |
| Código monolítico | INCORRETO | V2/src/server.c | main, serve e funções auxiliares | HTTP, sockets, métricas, admissão, painel e HTML em uma unidade de cerca de 730 linhas | Extrair lógica HTTP e resolução de arquivos |
| Admissão | CORRETO | V2/src/server.c | admite, conclui | Reserva única por IP enquanto respostas estão em curso; 503 sob excesso; só objetos são paced | Revalidar |
| IPTraf | NÃO VALIDADO nesta revisão | V2/COMO-VALIDAR.md | roteiro | Captura e IPTraf históricos, sem nova série no código atual | Checar ferramentas e acesso de captura |
