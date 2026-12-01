#define _GNU_SOURCE
#include "http.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define HEADER_MAX 16384
#define CONNECTION_MAX 128
#define REQUEST_MAX 100
#define TIMEOUT_MS 10000
#define TAXA_PADRAO 1000   
#define MAX_TAXAS 100      
#define TAM_BLOCO 8192
#define QUANTUM_MS 20
#define NAV_MAX 8
#define REF_MAX 12
#define REF_PATH 512
#define NAV_NS INT64_C(30000000000)
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "flag de parada precisa ser lock-free");
static atomic_int stopping;
static int root_fd;
static long request_max = REQUEST_MAX;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t empty = PTHREAD_COND_INITIALIZER;
static pthread_cond_t turno = PTHREAD_COND_INITIALIZER;
static int clients[CONNECTION_MAX];
static int active = 0;
typedef struct { int fd, slot, ip_idx; uint64_t id; char ip[INET_ADDRSTRLEN]; } Client;

typedef struct { char ip[INET_ADDRSTRLEN]; long kbps; } Taxa;
static Taxa taxas[MAX_TAXAS];
static int n_taxas = 0;


typedef struct {
    uint64_t conexao;
    int64_t recebido;
    size_t total;
    char pagina[REF_PATH], host[256];
    char objetos[REF_MAX][REF_PATH];
} Navegacao;

typedef struct {
    char ip[INET_ADDRSTRLEN];
    int conexoes, respostas, objetos;
    long taxa;
    int64_t proximo_envio, t_amostra, t_rtt, t_html, t_banda;
    uint64_t senha, vez;
    double rtt, banda;
    uint64_t bytes, bytes_amostra, bytes_html, html_amostra;
    Navegacao paginas[NAV_MAX];
} InfoIP;

static InfoIP ips[CONNECTION_MAX];
static long vazao_max, vazao_usada;
static uint64_t recusas, enviados_objetos, enviados_html;
static void stop_signal(int sig) { (void)sig; stopping = 1; }
static int64_t now_ns(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
static int64_t now_ms(void) { return now_ns() / 1000000; }
static int read_header(int fd, char *buf, size_t *used, size_t *length) {
    int64_t deadline = now_ms() + TIMEOUT_MS;
    for (;;) {
        for (size_t i = 0; i + 3 < *used; i++) {
            if (memcmp(buf + i, "\r\n\r\n", 4) == 0) { *length = i + 4; return 200; }
        }
        if (*used == HEADER_MAX) return 431;
        int64_t remaining = deadline - now_ms();
        if (remaining <= 0) return *used ? 408 : 0;
        struct pollfd p = {fd, POLLIN, 0};
        int ready = poll(&p, 1, (int)remaining);
        if (ready < 0 && errno == EINTR) continue;
        if (ready == 0) return *used ? 408 : 0;
        if (ready < 0) return 0;
        ssize_t n = recv(fd, buf + *used, HEADER_MAX - *used, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        *used += (size_t)n;
    }
}
static int numero_positivo(const char *texto, long *valor) {
    if (!texto || !*texto) return 0;
    for (const char *p = texto; *p; p++) if (!isdigit((unsigned char)*p)) return 0;
    char *fim; errno = 0; long n = strtol(texto, &fim, 10);
    if (errno || *fim || n < 1 || n > 1000000000L) return 0;
    *valor = n; return 1;
}
static int carrega_taxas(const char *arquivo, int obrigatorio) {
    FILE *f = fopen(arquivo, "r");
    if (!f) {
        if (!obrigatorio && errno == ENOENT) return 0;
        perror(arquivo); return -1;
    }
    char linha[512]; int numero = 0;
    while (fgets(linha, sizeof linha, f)) {
        numero++;
        if (!strchr(linha, '\n') && !feof(f)) goto invalida;
        char *comentario = strchr(linha, '#'); if (comentario) *comentario = 0;
        char ip[64], texto[64], extra; long taxa;
        int campos = sscanf(linha, "%63s %63s %c", ip, texto, &extra);
        if (campos == EOF) continue;
        struct in_addr endereco;
        if (campos != 2 || inet_pton(AF_INET, ip, &endereco) != 1 ||
            !numero_positivo(texto, &taxa) || n_taxas == MAX_TAXAS) goto invalida;
        char canonico[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &endereco, canonico, sizeof canonico);
        for (int i = 0; i < n_taxas; i++) if (!strcmp(taxas[i].ip, canonico)) goto invalida;
        strcpy(taxas[n_taxas].ip, canonico); taxas[n_taxas++].kbps = taxa;
        continue;
    invalida:
        fprintf(stderr, "Arquivo de taxas invalido: %s, linha %d\n", arquivo, numero);
        fclose(f); return -1;
    }
    int erro = ferror(f); fclose(f); return erro ? -1 : 0;
}
static long busca_taxa(const char *ip) {
    for (int i = 0; i < n_taxas; i++)
        if (strcmp(taxas[i].ip, ip) == 0) return taxas[i].kbps;
    return TAXA_PADRAO;
}
static int acha_ip(const char *ip) {
    int livre = -1;
    int pendente = -1;
    for (int i = 0; i < CONNECTION_MAX; i++) {
        if (strcmp(ips[i].ip, ip) == 0) return i;
        if (ips[i].conexoes) continue;
        if (!ips[i].ip[0]) {
            livre = i;
        } else if (ips[i].bytes == ips[i].bytes_amostra &&
                   ips[i].bytes_html == ips[i].html_amostra) {
            if (livre < 0) livre = i;
        } else {
            pendente = i;
        }
    }
    // Se a tabela estiver cheia, preserve primeiro as linhas ainda não amostradas.
    if (livre < 0) livre = pendente;
    if (livre >= 0) {
        memset(&ips[livre], 0, sizeof ips[livre]);
        strcpy(ips[livre].ip, ip);
        ips[livre].taxa = busca_taxa(ip);
        ips[livre].t_amostra = now_ns();
    }
    return livre;
}
static int admite(InfoIP *ip, int objeto) {
    pthread_mutex_lock(&lock);
    int aceito = ip->respostas || ip->taxa <= vazao_max - vazao_usada;
    if (aceito) {
        if (ip->respostas++ == 0) vazao_usada += ip->taxa;
        ip->objetos += objeto;
    } else recusas++;
    pthread_mutex_unlock(&lock);
    return aceito;
}

static void conclui(InfoIP *ip, int objeto, uint64_t bytes, int64_t tempo) {
    pthread_mutex_lock(&lock);
    if (objeto && tempo > 0 && bytes) {
        ip->banda = bytes * 8e6 / tempo;
        ip->t_banda = now_ns();
    }
    ip->objetos -= objeto;
    if (--ip->respostas == 0) vazao_usada -= ip->taxa;
    pthread_mutex_unlock(&lock);
}

static size_t tamanho_bloco(const InfoIP *ip) {
    // A configuração aceita apenas taxas inteiras a partir de 1 kbps.
    uint64_t quantum = (uint64_t)ip->taxa * QUANTUM_MS / 8;
    return quantum < TAM_BLOCO ? (size_t)quantum : TAM_BLOCO;
}

static ssize_t envia_objeto(Client *c, const char *data, size_t size) {
    InfoIP *ip = &ips[c->ip_idx];

    int64_t limite_tcp = 0;
    while (!stopping) {
        if (limite_tcp && now_ms() >= limite_tcp) return -1;
        pthread_mutex_lock(&lock);

        uint64_t minha_vez = ip->senha++;
        while (!stopping && minha_vez != ip->vez) pthread_cond_wait(&turno, &lock);
        if (stopping) { pthread_mutex_unlock(&lock); return -1; }
        int64_t agora = now_ns(), prazo = ip->proximo_envio;
        while (!stopping && agora < prazo) {
            pthread_mutex_unlock(&lock);
            struct timespec t = {prazo / 1000000000, prazo % 1000000000};
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL);
            pthread_mutex_lock(&lock);
            agora = now_ns();
        }

        ssize_t n = stopping ? -1 : send(c->fd, data, size, MSG_NOSIGNAL | MSG_DONTWAIT);
        int erro = stopping ? ECANCELED : errno;
        if (n > 0) {
            int64_t duracao = ((int64_t)n * 8000000 + ip->taxa - 1) / ip->taxa;
            // Absorve atrasos curtos. Uma pausa maior reinicia o ritmo sem crédito.
            int64_t base = prazo >= agora - duracao / 2 ? prazo : agora;
            ip->proximo_envio = base + duracao;
            ip->bytes += (uint64_t)n;
            enviados_objetos += (uint64_t)n;
        }
        ip->vez++;
        if (ip->vez != ip->senha) pthread_cond_broadcast(&turno);
        pthread_mutex_unlock(&lock);
        if (n >= 0) return n;
        if (erro == EINTR) continue;
        if (erro != EAGAIN && erro != EWOULDBLOCK) return -1;
        // O cliente fica fora da fila enquanto o TCP não tem espaço.
        if (!limite_tcp) limite_tcp = now_ms() + TIMEOUT_MS;
        for (;;) {
            int64_t restante = limite_tcp - now_ms();
            if (stopping || restante <= 0) return -1;
            struct pollfd socket = {c->fd, POLLOUT, 0};
            int pronto = poll(&socket, 1, (int)restante);
            if (pronto < 0 && errno == EINTR) continue;
            if (pronto <= 0 || socket.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
            break;
        }
    }
    return -1;
}

static void *painel(void *arg) {
    (void)arg;
    uint64_t objetos_anteriores = 0, html_anterior = 0;
    int64_t ultima_amostra = now_ns();
    while (!stopping) {
        struct Linha {
            char ip[INET_ADDRSTRLEN];
            int con, respostas, objetos;
            long taxa;
            double rtt, banda, real;
            uint64_t bytes, html;
        } linhas[CONNECTION_MAX];
        int total = 0;
        pthread_mutex_lock(&lock);
        int64_t agora = now_ns();
        int64_t janela = agora - ultima_amostra;
        double real_objetos = janela > 0 ? (enviados_objetos - objetos_anteriores) * 8e6 / janela : 0;
        double real_html = janela > 0 ? (enviados_html - html_anterior) * 8e6 / janela : 0;
        ultima_amostra = agora;
        objetos_anteriores = enviados_objetos;
        html_anterior = enviados_html;
        long usada = vazao_usada;
        int sockets = active;
        uint64_t negadas = recusas;
        for (int i = 0; i < CONNECTION_MAX; i++) {
            InfoIP *ip = &ips[i];
            if (!ip->ip[0]) continue;
            int64_t intervalo = agora - ip->t_amostra;
            uint64_t delta = ip->bytes - ip->bytes_amostra;
            uint64_t delta_html = ip->bytes_html - ip->html_amostra;
            double real = intervalo > 0 ? delta * 8e6 / intervalo : 0;
            ip->bytes_amostra = ip->bytes;
            ip->html_amostra = ip->bytes_html;
            ip->t_amostra = agora;
            if (!ip->respostas && !delta && !delta_html) continue;
            struct Linha *linha = &linhas[total++];
            *linha = (struct Linha){.con = ip->conexoes, .respostas = ip->respostas,
                .objetos = ip->objetos, .taxa = ip->taxa, .banda = agora - ip->t_banda <= NAV_NS ? ip->banda : 0, .real = real,
                .rtt = ip->t_rtt && agora - ip->t_rtt <= NAV_NS ? ip->rtt : -1,
                .bytes = ip->bytes, .html = ip->bytes_html};
            strcpy(linha->ip, ip->ip);
        }
        pthread_mutex_unlock(&lock);
        if (isatty(STDOUT_FILENO)) printf("\033[2J\033[H");
        printf("===== Servidor HTTP com QoS (V2) =====\n");
        printf("Capacidade: %ld | Reservada: %ld | Disponivel: %ld kbps | TCP: %d | Recusas: %llu\n",
               vazao_max, usada, vazao_max - usada, sockets, (unsigned long long)negadas);
        printf("GLOBAL_CORPO(kbps) objetos=%.1f html=%.1f total=%.1f janela=%.3fs\n",
               real_objetos, real_html, real_objetos + real_html, janela / 1e9);
        puts("IP              TCP RESP OBJ LIMITE(kbps) RTT_IND(ms) ATRASO_EST(ms) BANDA(kbps) OBJ_REAL(kbps) OBJ(B) HTML(B)");
        for (int i = 0; i < total; i++) {
            struct Linha *r = &linhas[i];
            printf("%-15s %3d %4d %3d %12ld ", r->ip, r->con, r->respostas, r->objetos, r->taxa);
            if (r->rtt < 0) printf("%7s %10s ", "N/D", "N/D");
            else printf("%7.3f %10.3f ", r->rtt, r->rtt / 2);
            if (r->banda <= 0) printf("%11s ", "N/D");
            else printf("%11.1f ", r->banda);
            printf("%10.1f %llu %llu\n", r->real, (unsigned long long)r->bytes,
                   (unsigned long long)r->html);
        }
        fflush(stdout);
        sleep(1);
    }
    return NULL;
}
static int caminho_referencia(const char *url, const char *pagina,
                              const char *host, char *destino) {
    char alvo[PATH_MAX_LOCAL], caminho[PATH_MAX_LOCAL];
    if (!strncasecmp(url, "http://", 7)) url += 7;
    else if (!strncmp(url, "//", 2)) url += 2;
    else {
        if (!*url || *url == '#' || *url == '?' || strchr(url, ':')) return 0;
        int n = *url == '/' ? snprintf(alvo, sizeof alvo, "%s", url) :
            snprintf(alvo, sizeof alvo, "/%.*s%s",
                strrchr(pagina, '/') ? (int)(strrchr(pagina, '/') - pagina + 1) : 0,
                pagina, url);
        if (n < 0 || (size_t)n >= sizeof alvo) return 0;
        goto normaliza;
    }
    const char *barra = strchr(url, '/');
    size_t tamanho = barra ? (size_t)(barra - url) : strlen(url);
    if (tamanho != strlen(host) || strncasecmp(url, host, tamanho)) return 0;
    int n = snprintf(alvo, sizeof alvo, "%s", barra ? barra : "/");
    if (n < 0 || (size_t)n >= sizeof alvo) return 0;

normaliza:;
    char *fragmento = strchr(alvo, '#');
    if (fragmento) *fragmento = 0;
    int status = 200;
    if (resource_path(alvo, &status, caminho) < 0) return 0;

    char *saida = caminho;
    for (const char *p = caminho; *p; p++)
        if (*p != '/' || (saida != caminho && saida[-1] != '/')) *saida++ = *p;
    *saida = 0;
    if (strlen(caminho) >= REF_PATH) return 0;
    strcpy(destino, caminho);
    return 1;
}

static void le_referencias(int fd, const Request *r, Navegacao *nav) {
    char html[65537];
    ssize_t n = pread(fd, html, sizeof html - 1, 0);
    if (n <= 0) return;
    html[n] = 0;
    const char *p = html;
    while ((p = strchr(p, '<')) && nav->total < REF_MAX) {
        if (!strncmp(p, "<!--", 4)) {
            p = strstr(p + 4, "-->");
            if (!p) break;
            p += 3;
            continue;
        }
        const char *tag = ++p;
        while (isalnum((unsigned char)*p)) p++;
        size_t len = (size_t)(p - tag);
        const char *atributo = NULL;
        if (len == 4 && !strncasecmp(tag, "link", len)) atributo = "href";
        if ((len == 3 && !strncasecmp(tag, "img", len)) ||
            (len == 5 && (!strncasecmp(tag, "audio", len) || !strncasecmp(tag, "video", len))) ||
            (len == 6 && (!strncasecmp(tag, "source", len) || !strncasecmp(tag, "iframe", len) ||
                          !strncasecmp(tag, "script", len)))) atributo = "src";
        if (*p && !isspace((unsigned char)*p) && *p != '/' && *p != '>') atributo = NULL;
        int bruto = (len == 6 && !strncasecmp(tag, "script", len)) ||
                    (len == 5 && !strncasecmp(tag, "style", len));
        while (*p && *p != '>' && *p != '<' && nav->total < REF_MAX) {
            if (isspace((unsigned char)*p) || *p == '/') { p++; continue; }
            const char *nome = p;
            while (*p && !isspace((unsigned char)*p) && !strchr("=<>", *p)) p++;
            size_t tamanho = (size_t)(p - nome);
            while (isspace((unsigned char)*p)) p++;
            if (*p != '=') continue;
            p++;
            while (isspace((unsigned char)*p)) p++;
            char aspas = (*p == '\'' || *p == '"') ? *p++ : 0;
            const char *url = p;
            while (*p && (aspas ? *p != aspas : !isspace((unsigned char)*p) && !strchr("<>", *p))) p++;
            size_t bytes = (size_t)(p - url);
            if (aspas && *p == aspas) p++;
            if (atributo && tamanho == strlen(atributo) && !strncasecmp(nome, atributo, tamanho) &&
                bytes && bytes < REF_PATH) {
                char valor[REF_PATH];
                memcpy(valor, url, bytes);
                valor[bytes] = 0;
                if (caminho_referencia(valor, nav->pagina, r->host, nav->objetos[nav->total]))
                    nav->total++;
            }
        }
        if (bruto && *p == '>') {
            p = strcasestr(p + 1, len == 6 ? "</script" : "</style");
            if (!p) break;
            p++;
        }
    }
}

static int objeto_da_pagina(const Navegacao *nav, const char *objeto) {
    for (size_t i = 0; i < nav->total; i++)
        if (!strcmp(nav->objetos[i], objeto)) return 1;
    return 0;
}

static void correlaciona(Client *c, const Request *r, int fd, int html, int64_t recebido) {
    InfoIP *ip = &ips[c->ip_idx];
    char caminho[REF_PATH], referer[REF_PATH];
    int local = caminho_referencia(r->target, "", r->host, caminho);
    if (!local) return;
    int tem_referer = r->referer[0] != 0;
    int ref_local = tem_referer && caminho_referencia(r->referer, "", r->host, referer);
    Navegacao nova = {.conexao = c->id, .recebido = recebido};
    if (html) {
        strcpy(nova.pagina, caminho);
        strcpy(nova.host, r->host);
        le_referencias(fd, r, &nova);
    }

    pthread_mutex_lock(&lock);
    Navegacao *mesma = NULL, *unica = NULL, *antiga = &ip->paginas[0];
    int candidatas = 0;
    for (int i = 0; i < NAV_MAX; i++) {
        Navegacao *nav = &ip->paginas[i];
        if (nav->recebido < antiga->recebido) antiga = nav;
        if (nav->conexao == c->id) mesma = nav;
        if (recebido <= nav->recebido || recebido - nav->recebido > NAV_NS ||
            strcasecmp(nav->host, r->host) || !objeto_da_pagina(nav, caminho)) continue;
        if ((!tem_referer && nav->conexao == c->id) ||
            (ref_local && !strcmp(referer, nav->pagina))) {
            candidatas++;
            unica = nav;
        }
    }
    if (candidatas == 1) {
        if (recebido > ip->t_rtt && recebido > ip->t_html) {
            ip->t_rtt = recebido;
            ip->rtt = (recebido - unica->recebido) / 1e6;
        }
        unica->total = 0;
    }
    if (html) {
        *(mesma ? mesma : antiga) = nova;
        if (recebido > ip->t_html) ip->t_html = recebido;
        if (recebido > ip->t_rtt) ip->t_rtt = 0;
    }
    pthread_mutex_unlock(&lock);
}

static void fecha_resposta(int fd) {
    if (shutdown(fd, SHUT_WR) < 0) return;
    int64_t deadline = now_ms() + 200;
    char dados[4096];
    while (!stopping) {
        int64_t restante = deadline - now_ms();
        if (restante <= 0) return;
        struct pollfd entrada = {fd, POLLIN, 0};
        int pronto = poll(&entrada, 1, (int)restante);
        if (pronto < 0 && errno == EINTR) continue;
        if (pronto <= 0) return;
        ssize_t lidos = recv(fd, dados, sizeof dados, MSG_DONTWAIT);
        if (lidos < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (lidos <= 0) return;
    }
}

static void *serve(void *arg) {
    Client *c = arg; char buffer[HEADER_MAX + 1]; size_t used = 0;
    for (int count = 1; count <= request_max && !stopping; count++) {
        int sobreposta = used != 0;
        size_t len = 0; int status = read_header(c->fd, buffer, &used, &len);
        if (status == 0) break;
        if (status != 200) { error_response(c->fd, status, 1, 0); break; }
        int64_t recebido = now_ns();
        char request_buf[HEADER_MAX + 1]; memcpy(request_buf, buffer, len); request_buf[len] = 0;
        memmove(buffer, buffer+len, used-len); used -= len;
        Request r; status = parse_request(request_buf, len, &r);
        if (status != 200) { error_response(c->fd, status, 1, r.head); break; }
        int close_it = r.close || count == request_max;
        char path[PATH_MAX_LOCAL]; int file = open_resource(root_fd, r.target, &status, path);
        uint64_t bytes = 0; int result = 0;
        if (file < 0) result = error_response(c->fd, status, close_it, r.head);
        else {
            struct stat st;
            if (fstat(file, &st)) { status = 500; result = error_response(c->fd, status, 1, r.head); close_it = 1; }
            else {
                const char *tipo = mime(path);
                int html = !strncmp(tipo, "text/html", 9);
                int objeto = !html && !r.head && st.st_size > 0;
                InfoIP *ip = &ips[c->ip_idx];
                if (!admite(ip, objeto)) {
                    status = 503;
                    close_it = 1;
                    result = error_response(c->fd, status, close_it, r.head);
                } else {
                    if (!r.head && (html || !sobreposta)) correlaciona(c, &r, file, html, recebido);
                    int64_t inicio = now_ns();
                    result = header(c->fd, 200, tipo, (uint64_t)st.st_size, close_it);
                    char chunk[TAM_BLOCO];
                    uint64_t left = (uint64_t)st.st_size;
                    size_t bloco = objeto ? tamanho_bloco(ip) : sizeof chunk;
                    while (!r.head && result == 0 && left) {
                        size_t amount = left < bloco ? (size_t)left : bloco;
                        ssize_t n = read(file, chunk, amount);
                        if (n < 0 && errno == EINTR) continue;
                        if (n <= 0) { result = -1; break; }
                        size_t pos = 0;
                        while (pos < (size_t)n) {
                            ssize_t enviados = objeto ? envia_objeto(c, chunk + pos, (size_t)n - pos)
                                : send(c->fd, chunk + pos, (size_t)n - pos, MSG_NOSIGNAL);
                            if (!objeto && enviados < 0 && errno == EINTR) continue;
                            if (enviados <= 0) { result = -1; break; }
                            if (html) {
                                pthread_mutex_lock(&lock);
                                ip->bytes_html += (uint64_t)enviados;
                                enviados_html += (uint64_t)enviados;
                                pthread_mutex_unlock(&lock);
                            }
                            pos += (size_t)enviados;
                            bytes += (uint64_t)enviados;
                            left -= (uint64_t)enviados;
                        }
                    }
                    conclui(ip, objeto, bytes, result == 0 ? now_ns() - inicio : 0);
                }
            }
            close(file);
        }
        // log foi pro stderr, o stdout agora eh do painel. pra salvar: ./server ... 2> server.log
        pthread_mutex_lock(&lock);
        int active_snapshot = active;
        pthread_mutex_unlock(&lock);
        fprintf(stderr, "ip=%s socket=%d request=%d method=%s target=%s status=%d bytes=%llu connection=%s active=%d\n",
            c->ip, c->fd, count, r.method, r.target, status, (unsigned long long)bytes,
            close_it ? "close" : "keep-alive", active_snapshot);
        if (close_it && result == 0) fecha_resposta(c->fd);
        if (close_it || result < 0) break;
    }
    pthread_mutex_lock(&lock);
    ips[c->ip_idx].conexoes--;
    close(c->fd); clients[c->slot] = -1; active--;
    if (active == 0) pthread_cond_signal(&empty);
    pthread_mutex_unlock(&lock); free(c); return NULL;
}
int main(int argc, char **argv) {
    if (argc != 4 && argc != 5) {
        fprintf(stderr, "Uso: %s PORTA DIRETORIO_WEB VAZAO_MAX_KBPS [ARQUIVO_TAXAS]\n", argv[0]);
        return 1;
    }
    if (!numero_positivo(argv[3], &vazao_max)) { fprintf(stderr, "Vazao invalida\n"); return 1; }
    if (carrega_taxas(argc == 5 ? argv[4] : "taxas.txt", argc == 5)) return 1;
    const char *teto = getenv("FARC_MAX_REQUESTS");
    if (teto && !numero_positivo(teto, &request_max)) {
        fprintf(stderr, "FARC_MAX_REQUESTS invalido\n");
        return 1;
    }
    char *end; errno = 0; long port = strtol(argv[1], &end, 10);
    if (errno || !*argv[1] || *end || port < 1 || port > 65535) { fprintf(stderr, "Porta invalida\n"); return 1; }
    root_fd = open(argv[2], O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (root_fd < 0) { perror("diretorio web"); return 1; }
    for (int i = 0; i < CONNECTION_MAX; i++) clients[i] = -1;
    struct sigaction sa = {0}; sa.sa_handler = stop_signal; sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL); sigaction(SIGTERM, &sa, NULL); signal(SIGPIPE, SIG_IGN);

    int listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listener < 0) { perror("socket"); close(root_fd); return 1; }
    int yes = 1; setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (bind(listener, (struct sockaddr *)&address, sizeof address) || listen(listener, 128)) {
        perror("bind/listen"); close(listener); close(root_fd); return 1;
    }
    printf("MVP2 HTTP/1.1 QoS porta=%ld raiz=%s vazao_max=%ld kbps\n", port, argv[2], vazao_max); fflush(stdout);
    pthread_t thread_painel;
    int rc_painel = pthread_create(&thread_painel, NULL, painel, NULL);
    if (rc_painel) {
        fprintf(stderr, "painel: %s\n", strerror(rc_painel));
        close(listener); close(root_fd); return 1;
    }
    uint64_t proxima_conexao = 0;
    while (!stopping) {
        struct pollfd p = {listener, POLLIN, 0}; int ready = poll(&p, 1, 500);
        if (ready <= 0) { if (ready < 0 && errno != EINTR) break; continue; }
        struct sockaddr_in peer; socklen_t size = sizeof peer;
        int fd = accept4(listener, (struct sockaddr *)&peer, &size, SOCK_CLOEXEC);
        if (fd < 0) { if (errno == EINTR) continue; perror("accept"); break; }
        struct timeval timeout = {.tv_sec = TIMEOUT_MS / 1000};
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof ip);
        pthread_mutex_lock(&lock);
        int slot = -1;
        for (int i = 0; i < CONNECTION_MAX; i++) if (clients[i] == -1) { slot = i; break; }
        int idx = slot >= 0 ? acha_ip(ip) : -1;
        if (idx >= 0) { clients[slot] = fd; active++; ips[idx].conexoes++; }
        else recusas++;
        pthread_mutex_unlock(&lock);
        if (idx < 0) {
            error_response(fd, 503, 1, 0); close(fd); continue;
        }
        Client *c = malloc(sizeof *c);
        if (c) { c->fd = fd; c->slot = slot; c->ip_idx = idx; c->id = ++proxima_conexao; strcpy(c->ip, ip); }
        pthread_t thread; int rc = c ? pthread_create(&thread, NULL, serve, c) : ENOMEM;
        if (rc) {
            error_response(fd, 503, 1, 0);
            pthread_mutex_lock(&lock); close(fd); clients[slot] = -1; active--;
            ips[idx].conexoes--; recusas++;
            pthread_mutex_unlock(&lock); free(c);
        } else pthread_detach(thread);
    }
    stopping = 1;
    close(listener);
    pthread_mutex_lock(&lock);

    for (int i = 0; i < CONNECTION_MAX; i++) if (clients[i] >= 0) shutdown(clients[i], SHUT_RDWR);
    pthread_cond_broadcast(&turno);
    while (active) pthread_cond_wait(&empty, &lock);
    pthread_mutex_unlock(&lock);
    pthread_join(thread_painel, NULL);
    close(root_fd); return 0;
}
