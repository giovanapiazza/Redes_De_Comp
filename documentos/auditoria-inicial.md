# Auditoria inicial FARC 2026/2

Base da revisão: requisitos fornecidos pelo solicitante, PDF da terceira entrega e histórico Git. O enunciado original e a devolutiva do docente não foram localizados. A terceira entrega contém a V2. O terceiro MVP mencionado no enunciado requer esclarecimento.

| Requisito do professor | Implementação atual | Arquivo e função | Situação | Correção necessária |
|---|---|---|---|---|
| C, Linux, TCP, Pthreads | Thread por socket com limite de 128 | Ambas, main e serve | ATENDE | Preservar arquitetura |
| Compilação | GCC C11 com avisos como erros, ambas compiladas | Makefiles | ATENDE | Preservar |
| Independência e limpeza | Descritores fechados, porém log/painel sob mutex e falha de criação do painel ignorada | Ambas, serve; V2, painel e main | ATENDE PARCIALMENTE | Tirar E/S do mutex e corrigir encerramento |
| HTTP, binários, requisições inválidas | GET/HEAD, Host, tamanho, MIME, timeouts, leitura e envio em laço. Erros de envio de respostas de erro são descartados | Ambas, parse_request, read_header, send_all, serve | ATENDE PARCIALMENTE | Propagar falha de escrita e reconhecer .htm |
| Persistência | Buffer remanescente preservado e fechamento explícito; suíte V1 cobre pipeline, fragmentação e timeout | Ambas, read_header e serve | IMPLEMENTADO, MAS NÃO VALIDADO | Rodar suítes na revisão |
| Confinamento dos recursos | openat e O_NOFOLLOW, acesso apenas a arquivos regulares | Ambas, open_resource | IMPLEMENTADO, MAS NÃO VALIDADO | Rodar suíte V1 |
| Configuração e taxa padrão | IPv4 da conexão, taxa inteira validada e padrão 1000 | V2, carrega_taxas, busca_taxa, main | IMPLEMENTADO, MAS NÃO VALIDADO | Rodar testes |
| Exclusão do HTML | HTML ignorado pelo limitador e também pela contagem de tráfego | V2, mime e serve | ATENDE PARCIALMENTE | Contar corpo HTML separadamente |
| Compartilhamento por IP | Número de sockets muda durante a espera calculada após o envio; sockets ociosos dividem a taxa | V2, serve | ATENDE PARCIALMENTE | Um escalonamento agregado por IP |
| Admissão | Uma reserva por IP desde accept até último socket fechar; leitura sem mutex no log de recusa | V2, main e serve | ATENDE PARCIALMENTE | Reservar durante respostas, liberar ao concluir ou falhar |
| Correlação HTML–objeto | Qualquer não HTML consome a amostra, inclusive HEAD; um único HTML por IP | V2, serve | NÃO ATENDE | Correlacionar recurso presente na página e timestamp monotônico do cabeçalho |
| Atraso e largura de banda | RTT/2 e tamanho HTML/intervalo com mínimo artificial de 1 ms | V2, serve e painel | ATENDE PARCIALMENTE | Remover piso e estimar banda pela vazão útil de objetos |
| Painel | Atualização de 1 s, I/O sob mutex, sem recusas ou capacidade disponível | V2, painel | ATENDE PARCIALMENTE | Snapshot e dados reais de atendimento |
| Página de teste | Dois BMPs determinísticos de cerca de 12 MiB | Ambas, www/index.html e tools/generate_images.py | IMPLEMENTADO, MAS NÃO VALIDADO | Gerar e verificar integridade |
| Testes e rede | Suítes e PCAP histórico, sem Ethernet/Wi-Fi; suíte V2 sobrescreve registros versionados | Ambas, tests; evidencias | ATENDE PARCIALMENTE | Separar evidência atual, cobrir quatro conexões e associação negativa |
| Artefatos | Git, relatório PDF, plano prático e menções a Trello, cronograma e rodízio Scrum. Sem exportação do quadro, atribuições nominais, Gantt, requisitos ou casos de uso formais | README, COMO-VALIDAR e PDF | ATENDE PARCIALMENTE | Registrar lacunas sem reconstruir histórico |
| Relatório e autoria | PDF de estilo SBC com seções e evidência histórica. Fontes ausentes na árvore atual, referências e apoio de IA presentes | PDF e READMEs | ATENDE PARCIALMENTE | Suplementar com evidência desta revisão |
