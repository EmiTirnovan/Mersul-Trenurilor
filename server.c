#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <arpa/inet.h>
#include <string.h>
#include <sys/select.h> 
#include <stdint.h>


#define PORT 2728
#define MAX_MSG 65536


extern int errno;

// structul generic pentru useri
typedef struct {
    int logged_in;
    char username[32];
    char role[16];    
    char station[32];   
} ClientState;

ClientState clients[FD_SETSIZE];


//incarc user si trenuri
void init_trains();
int process_command(int fd, const char *request, char *response, size_t resp_size);

// conversie IP - text
extern char *conv_addr(struct sockaddr_in address);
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

// trimite 4 bytes care transmit lungimea raspunsului
static int send_response_lp(int sd, const char *response) {
    uint32_t len = (uint32_t)strlen(response);   /* fără '\0' */
    uint32_t len_net = htonl(len);

    if (writen(sd, &len_net, (int)sizeof(len_net)) <= 0) return -1;
    if (len > 0) {
        if (writen(sd, response, (int)len) <= 0) return -1;
    }
    return 0;
}


int handle_client_message(int fd) {
    char buffer[MAX_MSG];
    int bytes = read(fd, buffer, sizeof(buffer) - 1);

    if (bytes < 0) {
        perror("[server] Eroare la read()");
        return 1;
    }
    if (bytes == 0) {
        return 1;
    }

    buffer[bytes] = '\0';
    buffer[strcspn(buffer, "\r\n")] = 0;

    if (buffer[0] == '\0')
        return 0;

    printf("[server] Primit (fd=%d): %s\n", fd, buffer);

    char response[MAX_MSG];
    memset(response, 0, sizeof(response));

    int should_close = process_command(fd, buffer, response, sizeof(response));

    if (send_response_lp(fd, response) < 0) {
    perror("[server] Eroare la send_response_lp()");
    return 1;
}
    if (should_close) return 1;

    return 0;
}

int main() {
    int sd, client, optval = 1;
    struct sockaddr_in server, from;
    fd_set readfds, actfds;
    int nfds;

//resetare stare clienti la pornire
    memset(clients, 0, sizeof(clients));

    init_trains();  // incarcam baza de date de trenuri si  useri

    if ((sd = socket(AF_INET, SOCK_STREAM, 0)) == -1) {
        perror("[server] Eroare la socket()");
        return errno;
    }

    setsockopt(sd, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval));

    bzero(&server, sizeof(server));
    server.sin_family = AF_INET;
    server.sin_addr.s_addr = htonl(INADDR_ANY);
    server.sin_port = htons(PORT);

    if (bind(sd, (struct sockaddr*)&server, sizeof(server)) == -1) {
        perror("[server] Eroare la bind()");
        return errno;
    }

    if (listen(sd, 5) == -1) {
        perror("[server] Eroare la listen()");
        return errno;
    }

    FD_ZERO(&actfds);
    FD_SET(sd, &actfds);
    nfds = sd;

    printf("[server] Pornit pe portul %d...\n", PORT);

    while (1) {
        readfds = actfds;

        if (select(nfds + 1, &readfds, NULL, NULL, NULL) < 0) {
            perror("[server] Eroare la select()");
            continue;
        }

        if (FD_ISSET(sd, &readfds)) {
            socklen_t len = sizeof(from);

            client = accept(sd, (struct sockaddr*)&from, &len);

            if (client < 0) {
                perror("[server] Eroare la accept()");
                continue;
            }

            FD_SET(client, &actfds);
            if (client > nfds)
                nfds = client;

    // initializare stare client la conectare
            memset(&clients[client], 0, sizeof(ClientState));

            printf("[server] Client conectat (fd=%d) de la %s.\n",
                   client, conv_addr(from));
        }

        for (int fd = 0; fd <= nfds; fd++) {
            if (fd != sd && FD_ISSET(fd, &readfds)) {
                if (handle_client_message(fd)) {
                    printf("[server] Clientul %d s-a deconectat.\n", fd);
                    close(fd);
                    FD_CLR(fd, &actfds);

                    // reset stare client la deconectare
                    memset(&clients[fd], 0, sizeof(ClientState));
                }
            }
        }
    }

    return 0;
}
