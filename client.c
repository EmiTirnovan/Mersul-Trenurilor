#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <netdb.h>
#include <string.h>
#include <stdint.h>  

extern int errno;

static int readn(int sd, void *buf, int n) {
    int left = n;
    char *p = (char*)buf;
    while (left > 0) {
        int r = read(sd, p, left);
        if (r <= 0) return r;
        left -= r;
        p += r;
    }
    return n;
}

static int writen(int sd, const void *buf, int n) {
    int left = n;
    const char *p = (const char*)buf;
    while (left > 0) {
        int w = write(sd, p, left);
        if (w <= 0) return w;
        left -= w;
        p += w;
    }
    return n;
}

int main(int argc, char *argv[]) {
    int sd;
    struct sockaddr_in server;
    char msg[256];
    int port;

    if (argc != 3) {
        printf("Sintaxa: %s <ip> <port>\n", argv[0]);
        return -1;
    }

    port = atoi(argv[2]);

    if ((sd = socket(AF_INET, SOCK_STREAM, 0)) == -1) {
        perror("Eroare la socket()");
        return errno;
    }

    memset(&server, 0, sizeof(server));
    server.sin_family = AF_INET;
    server.sin_addr.s_addr = inet_addr(argv[1]);
    server.sin_port = htons(port);

    if (connect(sd, (struct sockaddr*)&server, sizeof(server)) == -1) {
        perror("Eroare la connect()");
        return errno;
    }

    printf("[client] Conectat la server.\n");

    while (1) {
        printf("[client] Introdu comanda: ");
        fflush(stdout);

        memset(msg, 0, sizeof(msg));
        if (!fgets(msg, sizeof(msg) - 1, stdin)) break;

        if (writen(sd, msg, (int)strlen(msg)) <= 0) {
            perror("Eroare la write()");
            break;
        }

        uint32_t len_net = 0;
        int r = readn(sd, &len_net, (int)sizeof(len_net));
        if (r <= 0) {
            printf("[client] Serverul s-a închis.\n");
            break;
        }

        uint32_t len = ntohl(len_net);

        if (len > 1024 * 1024) {
            printf("[client] Răspuns prea mare (%u bytes). Închid.\n", len);
            break;
        }

        char *response = (char*)malloc(len + 1);
        if (!response) {
            perror("malloc");
            break;
        }

        r = readn(sd, response, (int)len);
        if (r <= 0) {
            free(response);
            printf("[client] Serverul s-a închis.\n");
            break;
        }

        response[len] = '\0';
        printf("[SERVER] Raspuns:\n%s\n", response);

        free(response);
    }

    close(sd);
    return 0;
}
