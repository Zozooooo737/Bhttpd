#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <regex.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <signal.h>

#define DEFAULT_PORT 26130
#define BUFFER_SIZE  4096

#define REQUEST_REGEX "^(GET|HEAD|POST) (/[^ \r\n]*) HTTP/1\\.0(\r?\n|$)"

static void usage(FILE *out, const char *prog) {
    fprintf(out,
        "Usage: %s [-c file] [-d] [-h] [-l file] [-p port] [-r dir] [-s file] [-S] [-w mode]\n"
        "  -c <file>  chemin du fichier de configuration\n"
        "  -d         active le mode de debogage\n"
        "  -h         affiche cette aide et quitte\n"
        "  -l <file>  chemin du fichier de logs\n"
        "  -p <port>  port d'ecoute (1-65535)\n"
        "  -r <dir>   repertoire des fichiers a servir\n"
        "  -s <file>  chemin du fichier socket\n"
        "  -S         active l'ecoute sur le socket UNIX par defaut\n"
        "  -w <mode>  mode de concurrence : poll, fork ou thread\n",
        prog);
}

static ssize_t send_response(int fd, const char *status, const char *body, int send_body) {
    char date[64];
    time_t now = time(NULL);
    struct tm tm_utc;
    if (gmtime_r(&now, &tm_utc) == NULL
        || strftime(date, sizeof(date), "%a, %d %b %Y %H:%M:%S GMT", &tm_utc) == 0) {
        return -1;
    }

    char response[2048]; 
    int len = snprintf(response, sizeof(response),
        "HTTP/1.0 %s\r\n"
        "Date: %s\r\n"
        "Server: bhttpd/0.1\r\n"
        "Content-Type: text/html\r\n"
        "Content-Length: %zu\r\n"
        "\r\n"
        "%s",
        status, date, strlen(body), send_body ? body : "");
    if (len < 0 || (size_t)len >= sizeof(response)) {
        return -1;
    }
    return send(fd, response, (size_t)len, MSG_NOSIGNAL);
}

static void write_log(const char *logfile, const char *request, int code, ssize_t size) {
    if (logfile == NULL) {
        return;
    }
    char date[32];
    time_t now = time(NULL);
    struct tm tm_local;
    if (localtime_r(&now, &tm_local) == NULL
        || strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", &tm_local) == 0) {
        return;
    }
    char line[BUFFER_SIZE + 64];
    int len = snprintf(line, sizeof(line), "%s \"%.*s\" %d %zd\n",
        date, (int)strcspn(request, "\r\n"), request, code, size < 0 ? 0 : size);
    if (len < 0 || (size_t)len >= sizeof(line)) {
        return;
    }
    int log_fd = open(logfile, O_WRONLY | O_CREAT | O_APPEND, S_IRUSR | S_IWUSR | S_IRGRP);
    if (log_fd == -1) {
        perror("open log");
        return;
    }
    if (write(log_fd, line, (size_t)len) == -1) {
        perror("write log");
    }
    close(log_fd);
}

static void handle_request(int fd, int debug, const regex_t *re, const char *rootdir, const char *logfile) {
    char buffer[BUFFER_SIZE];
    ssize_t n = recv(fd, buffer, BUFFER_SIZE - 1, 0);
    if (n <= 0) {
        return;
    }
    buffer[n] = '\0';
    if (debug) {
        fprintf(stderr, "[dbg] requete=%.*s\n", (int)strcspn(buffer, "\r\n"), buffer);
    }

    char path[256] = {0};
    regmatch_t m[3];
    int rc = regexec(re, buffer, 3, m, 0);
    if (rc != 0 && rc != REG_NOMATCH) {
        fprintf(stderr, "regexec failed\n");
        return;
    }
    if (rc == REG_NOMATCH || (size_t)(m[2].rm_eo - m[2].rm_so) >= sizeof(path)) {
        if (debug) {
            fprintf(stderr, "[dbg] requete invalide -> 400\n");
        }
        ssize_t sent = send_response(fd, "400 Bad Request",
            "<title>400 Bad Request</title>\n"
            "<h1>400 Bad Request</h1>\n"
            "<p>Requete invalide.</p>\n"
            "<hr>\n"
            "<p>Enzo BOTTURA - BIC 2</p>\n", 1);
        write_log(logfile, buffer, 400, sent);
    } else {
        char method[8] = {0};
        snprintf(method, sizeof(method), "%.*s" ,(int)(m[1].rm_eo - m[1].rm_so), buffer + m[1].rm_so);
        snprintf(path, sizeof(path), "%.*s", (int)(m[2].rm_eo - m[2].rm_so), buffer + m[2].rm_so);
        if (debug) {
            fprintf(stderr, "[dbg] methode=%s chemin=%s\n", method, path);
        }
        char fullpath[1024];
        snprintf(fullpath, sizeof(fullpath), "%s%s", rootdir, path);
        int file_fd = open(fullpath, O_RDONLY);
        if (file_fd == -1 && errno == EACCES) {
            if (debug) {
                fprintf(stderr, "[dbg] fichier=%s non lisible -> 403\n", fullpath);
            }
            ssize_t sent = send_response(fd, "403 Forbidden",
                "<title>403 Forbidden</title>\n"
                "<h1>403 Forbidden</h1>\n"
                "<p>Acces refuse.</p>\n"
                "<hr>\n"
                "<p>Enzo BOTTURA - BIC 2</p>\n",
                strcmp(method, "HEAD") != 0);
            write_log(logfile, buffer, 403, sent);
            return;
        }
        if (file_fd == -1 && errno == ENOENT) {
            if (debug) {
                fprintf(stderr, "[dbg] fichier=%s inexistant -> 404\n", fullpath);
            }
            ssize_t sent = send_response(fd, "404 Not Found",
                "<title>404 Not Found</title>\n"
                "<h1>404 Not Found</h1>\n"
                "<p>Fichier introuvable.</p>\n"
                "<hr>\n"
                "<p>Enzo BOTTURA - BIC 2</p>\n",
                strcmp(method, "HEAD") != 0);
            write_log(logfile, buffer, 404, sent);
            return;
        }
        if (file_fd != -1) {
            close(file_fd);
        }
        ssize_t sent = send_response(fd, "200 OK",
            "<title>200 OK</title>\n"
            "<h1>200 OK</h1>\n"
            "<hr>\n"
            "<p>Hello World!</p>\n"
            "<p>Enzo BOTTURA - BIC 2</p>\n",
            strcmp(method, "HEAD") != 0);
        write_log(logfile, buffer, 200, sent);
    }
}

int main(int argc, char *argv[]) {
    int port = DEFAULT_PORT;
    int port_set = 0;
    int debug = 0;
    const char *conffile = NULL;
    const char *logfile = NULL;
    const char *sockfile = NULL;
    const char *rootdir = NULL;
    int unixsock_on = 0;
    const char *wmode = NULL;
    int opt;

    opterr = 0;
    while ((opt = getopt(argc, argv, ":c:dhl:p:r:s:Sw:")) != -1) {
        switch (opt) {
        case 'c':
            conffile = optarg;
            break;
        case 'd':
            debug = 1;
            break;
        case 'h':
            usage(stdout, argv[0]);
            return EXIT_SUCCESS;
        case 'l':
            logfile = optarg;
            break;
        case 'p': {
            char *end;
            errno = 0;
            long v = strtol(optarg, &end, 10);
            if (errno != 0 || end == optarg || *end != '\0' || v < 1 || v > 65535) {
                fprintf(stderr, "Invalid argument: %s\n", optarg);
                return EXIT_FAILURE;
            }
            port = (int)v;
            port_set = 1;
            break;
        }
        case 'r':
            rootdir = optarg;
            break;
        case 's':
            sockfile = optarg;
            break;
        case 'S':
            unixsock_on = 1;
            break;
        case 'w':
            if (strcmp(optarg, "poll") != 0 && strcmp(optarg, "fork") != 0
                && strcmp(optarg, "thread") != 0) {
                fprintf(stderr, "bhttpd: Invalid working mode -- %s\n", optarg);
                return EXIT_FAILURE;
            }
            wmode = optarg;
            break;
        case ':':
            fprintf(stderr, "Invalid argument: option -%c requires an argument\n", optopt);
            return EXIT_FAILURE;
        default:
            fprintf(stderr, "Invalid option\n");
            usage(stderr, argv[0]);
            return EXIT_FAILURE;
        }
    }

    if (conffile != NULL) {
        FILE *conf = fopen(conffile, "r");
        if (conf == NULL) {
            fprintf(stderr, "bhttpd: %s: %s\n", conffile, strerror(errno));
            return EXIT_FAILURE;
        }
        char line[512];
        char key[64];
        char value[256];
        while (fgets(line, sizeof(line), conf) != NULL) {
            if (sscanf(line, " %63[^= \t\r\n] = %255s", key, value) != 2) {
                continue;
            }
            if (strcmp(key, "port") == 0 && !port_set) {
                char *end;
                errno = 0;
                long v = strtol(value, &end, 10);
                if (errno != 0 || end == value || *end != '\0' || v < 1 || v > 65535) {
                    fprintf(stderr, "Invalid argument: %s\n", value);
                    fclose(conf);
                    return EXIT_FAILURE;
                }
                port = (int)v;
            }
        }
        fclose(conf);
    }

    char default_root[512];
    if (rootdir == NULL) {
        const char *home = getenv("HOME");
        if (home == NULL) {
            fprintf(stderr, "HOME not set\n");
            return EXIT_FAILURE;
        }
        snprintf(default_root, sizeof(default_root), "%s/opt/bhttpd/srv", home);
        rootdir = default_root;
    }

    if (debug) {
        fprintf(stderr, "[dbg] port=%d cfgfile=%s rootdir=%s logfile=%s unixsock=%s unixsock_on=%d wmode=%s\n",
                port,
                conffile ? conffile : "(none)",
                rootdir ? rootdir : "(none)",
                logfile ? logfile : "(none)",
                sockfile ? sockfile : "(none)",
                unixsock_on,
                wmode ? wmode : "(none)");
    }

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        perror("socket");
        return EXIT_FAILURE;
    }

    int one = 1;
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) == -1) {
        perror("setsockopt");
        close(server_fd);
        return EXIT_FAILURE;
    }

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons((unsigned short)port),
        .sin_addr.s_addr = htonl(INADDR_LOOPBACK)
    };
    if (bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
        perror("bind");
        close(server_fd);
        return EXIT_FAILURE;
    }

    if (listen(server_fd, 10) == -1) {
        perror("listen");
        close(server_fd);
        return EXIT_FAILURE;
    }

    regex_t re;
    if (regcomp(&re, REQUEST_REGEX, REG_EXTENDED) != 0) {
        fprintf(stderr, "regcomp failed\n");
        close(server_fd);
        return EXIT_FAILURE;
    }

    printf("Serveur demarre sur le port %d\n", port);
    fflush(stdout);
    
    if (signal(SIGCHLD, SIG_IGN) == SIG_ERR) {
        perror("signal");
        regfree(&re);
        close(server_fd);
        return EXIT_FAILURE;
    }

    while (1) {
        int client_fd = accept(server_fd, NULL, NULL);
        if (client_fd == -1) {
            perror("accept");
            continue;
        }
        pid_t pid = fork();
        switch (pid) {
        case -1:
            perror("fork");
            break;
        case 0:
            close(server_fd);
            handle_request(client_fd, debug, &re, rootdir, logfile);
            close(client_fd);
            regfree(&re);
            _exit(EXIT_SUCCESS);
        default:
            break;
        }
        close(client_fd);
    }

    regfree(&re);
    return EXIT_SUCCESS;
}
