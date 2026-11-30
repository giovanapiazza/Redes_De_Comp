#define _GNU_SOURCE
#include "http.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int send_all(int fd, const void *data, size_t size) {
    const char *p = data;
    while (size) {
        ssize_t n = send(fd, p, size, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; size -= (size_t)n;
    }
    return 0;
}
static const char *reason(int status) {
    switch (status) {
        case 200: return "OK"; case 400: return "Bad Request";
        case 403: return "Forbidden"; case 404: return "Not Found";
        case 405: return "Method Not Allowed"; case 408: return "Request Timeout";
        case 414: return "URI Too Long"; case 417: return "Expectation Failed";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error"; case 501: return "Not Implemented";
        case 503: return "Service Unavailable"; case 505: return "HTTP Version Not Supported";
        default: return "Error";
    }
}
int header(int fd, int status, const char *mime, uint64_t size, int close_it) {
    char buf[1024], date[80]; time_t t = time(NULL); struct tm tm;
    gmtime_r(&t, &tm); strftime(date, sizeof date, "%a, %d %b %Y %H:%M:%S GMT", &tm);
    int n = snprintf(buf, sizeof buf,
        "HTTP/1.1 %d %s\r\nDate: %s\r\nServer: Redes-MVP2\r\n"
        "Content-Type: %s\r\nContent-Length: %llu\r\nConnection: %s\r\n%s\r\n",
        status, reason(status), date, mime, (unsigned long long)size,
        close_it ? "close" : "keep-alive", status == 405 ? "Allow: GET, HEAD\r\n" : "");
    return send_all(fd, buf, (size_t)n);
}
int error_response(int fd, int status, int close_it, int head) {
    char body[160]; int n = snprintf(body, sizeof body, "%d %s\n", status, reason(status));
    int result = header(fd, status, "text/plain; charset=utf-8", (uint64_t)n, close_it);
    return result == 0 && !head ? send_all(fd, body, (size_t)n) : result;
}
static int token_char(unsigned char c) {
    return isalnum(c) || strchr("!#$%&'*+-.^_`|~", c) != NULL;
}
static int contains_close(char *value) {
    char *save = NULL;
    for (char *p = strtok_r(value, ",", &save); p; p = strtok_r(NULL, ",", &save)) {
        while (*p == ' ' || *p == '\t') p++;
        char *end = p + strlen(p);
        while (end > p && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
        if (!strcasecmp(p, "close")) return 1;
    }
    return 0;
}
int parse_request(char *buf, size_t len, Request *r) {
    memset(r, 0, sizeof *r);
    if (memchr(buf, 0, len)) return 400;
    char *line_end = strstr(buf, "\r\n");
    if (!line_end) return 400;
    *line_end = 0;
    char *space = strchr(buf, ' ');
    if (!space) return 400;
    *space++ = 0;
    char *version = strchr(space, ' ');
    if (!version) return 400;
    *version++ = 0;
    if (strchr(version, ' ') || strchr(version, '\t')) return 400;
    if (strcmp(version, "HTTP/1.1")) return 505;
    size_t method_len = strlen(buf), target_len = strlen(space);
    if (!method_len || method_len >= sizeof r->method) return 400;
    for (size_t i = 0; i < method_len; i++) if (!token_char((unsigned char)buf[i])) return 400;
    if (target_len >= sizeof r->target) return 414;
    if (!target_len || space[0] != '/') return 400;
    for (size_t i = 0; i < target_len; i++)
        if ((unsigned char)space[i] <= 32 || (unsigned char)space[i] == 127) return 400;
    strcpy(r->method, buf); strcpy(r->target, space);
    r->head = !strcmp(r->method, "HEAD");
    int hosts = 0, lengths = 0, te = 0, expect = 0, body = 0;
    char *p = line_end + 2;
    while (*p) {
        char *end = strstr(p, "\r\n"); if (!end) return 400;
        *end = 0; if (!*p) break;
        char *colon = strchr(p, ':'); if (!colon || colon == p) return 400;
        for (char *q = p; q < colon; q++) if (!token_char((unsigned char)*q)) return 400;
        *colon++ = 0;
        while (*colon == ' ' || *colon == '\t') colon++;
        char *tail = colon + strlen(colon);
        while (tail > colon && (tail[-1] == ' ' || tail[-1] == '\t')) *--tail = 0;
        for (char *q = colon; *q; q++)
            if (((unsigned char)*q < 32 && *q != '\t') || (unsigned char)*q == 127) return 400;
        if (!strcasecmp(p, "Host")) {
            hosts++;
            if (!*colon || strlen(colon) >= sizeof r->host || strpbrk(colon, " \t,/@?#"))
                return 400;
            strcpy(r->host, colon);
        }
        if (!strcasecmp(p, "Referer") && strlen(colon) < sizeof r->referer)
            strcpy(r->referer, colon);
        if (!strcasecmp(p, "Connection")) r->close |= contains_close(colon);
        if (!strcasecmp(p, "Transfer-Encoding")) te = 1;
        if (!strcasecmp(p, "Expect")) expect = 1;
        if (!strcasecmp(p, "Content-Length")) {
            lengths++; if (!*colon) return 400;
            for (char *q = colon; *q; q++) { if (!isdigit((unsigned char)*q)) return 400; if (*q != '0') body = 1; }
        }
        p = end + 2;
    }
    if (hosts != 1 || lengths > 1 || (te && lengths)) return 400;
    if (te) return 501;
    if (expect) return 417;
    if (strcmp(r->method, "GET") && !r->head) return 405;
    if (body) return 400;
    return 200;
}
static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
int resource_path(const char *target, int *status, char *path) {
    size_t j = 0;
    for (size_t i = 1; target[i] && target[i] != '?'; i++) {
        unsigned char c = (unsigned char)target[i];
        if (c == '%') {
            if (!target[i+1] || !target[i+2]) { *status = 400; return -1; }
            int a = hex(target[i+1]), b = hex(target[i+2]);
            if (a < 0 || b < 0) { *status = 400; return -1; }
            c = (unsigned char)(16*a+b); i += 2;
        }
        if (c <= 32 || c == 127 || c == '\\' || c == '#') { *status = 400; return -1; }
        if (j + 12 >= PATH_MAX_LOCAL) { *status = 414; return -1; }
        path[j++] = (char)c;
    }
    if (j == 0 || path[j-1] == '/') { memcpy(path+j, "index.html", 10); j += 10; }
    path[j] = 0;
    return 0;
}
int open_resource(int root_fd, const char *target, int *status, char *path) {
    if (resource_path(target, status, path) < 0) return -1;
    char copy[PATH_MAX_LOCAL]; strcpy(copy, path);
    char *save = NULL, *part = strtok_r(copy, "/", &save);
    int fd = dup(root_fd);
    if (fd < 0) { *status = 500; return -1; }
    while (part) {
        if (!strcmp(part, "..") || !strcmp(part, ".")) { close(fd); *status = 403; return -1; }
        char *next = strtok_r(NULL, "/", &save);
        int nfd = openat(fd, part, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | (next ? O_DIRECTORY : 0));
        int err = errno; close(fd);
        if (nfd < 0) { *status = (err == ENOENT ? 404 : err == EMFILE || err == ENFILE ? 500 : 403); return -1; }
        fd = nfd; part = next;
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); *status = 403; return -1; }
    return fd;
}
const char *mime(const char *path) {
    const char *ext = strrchr(path, '.'); if (!ext) return "application/octet-stream";
    if (!strcasecmp(ext, ".html") || !strcasecmp(ext, ".htm")) return "text/html; charset=utf-8";
    if (!strcasecmp(ext, ".css")) return "text/css; charset=utf-8";
    if (!strcasecmp(ext, ".js")) return "text/javascript; charset=utf-8";
    if (!strcasecmp(ext, ".txt")) return "text/plain; charset=utf-8";
    if (!strcasecmp(ext, ".png")) return "image/png";
    if (!strcasecmp(ext, ".jpg") || !strcasecmp(ext, ".jpeg")) return "image/jpeg";
    if (!strcasecmp(ext, ".ico")) return "image/vnd.microsoft.icon";
    if (!strcasecmp(ext, ".bmp")) return "image/bmp";
    return "application/octet-stream";
}
