#ifndef FARC_HTTP_H
#define FARC_HTTP_H

#include <stddef.h>
#include <stdint.h>

#define PATH_MAX_LOCAL 4096

typedef struct {
    char method[16], target[PATH_MAX_LOCAL];
    char host[256], referer[PATH_MAX_LOCAL];
    int close, head;
} Request;

int header(int fd, int status, const char *mime, uint64_t size, int close_it);
int error_response(int fd, int status, int close_it, int head);
int parse_request(char *buf, size_t len, Request *r);
int resource_path(const char *target, int *status, char *path);
int open_resource(int root_fd, const char *target, int *status, char *path);
const char *mime(const char *path);

#endif
