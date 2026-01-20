#include <stdio.h>
#include <string.h>
#include <sys/select.h> 
#include <arpa/inet.h>
#include <string.h>
#include <stdio.h>

//conversie IP port in string
char *conv_addr(struct sockaddr_in address) {
    static char str[25];
    char port[7];

    strcpy(str, inet_ntoa(address.sin_addr));
    sprintf(port, ":%d", ntohs(address.sin_port));
    strcat(str, port);

    return str;
}


#define MAX_MSG 2048
//struct de stare pe client la fel ca in servre.c
typedef struct {
    int logged_in;
    char username[32];
    char role[16];  
    char station[32];  
} ClientState;

extern ClientState clients[FD_SETSIZE];

//user functions
void users_init(const char *filename);
int  user_get_count(void);

int  require_login(int fd, char *resp, size_t sz);
void user_cmd_login(int fd, const char *req, char *resp, size_t sz);
int  user_cmd_logout(int fd, char *resp, size_t sz);

void user_cmd_get_my_user(int fd, char *resp, size_t sz);
void user_cmd_get_my_station(int fd, char *resp, size_t sz);
void user_cmd_switch_station(int fd, const char *req, char *resp, size_t sz);

//train functions
void trains_init(const char *filename);
int  train_get_count(void);

void train_build_today_list(char *response, size_t bufsize);
void train_cmd_get_conductor(int fd, const char *req, char *resp, size_t sz);
void train_cmd_get_cargo(int fd, const char *req, char *resp, size_t sz);
void train_cmd_switch_conductor(int fd, const char *req, char *resp, size_t sz);
void train_cmd_switch_cargo(int fd, const char *req, char *resp, size_t sz);
void train_cmd_get_station(int fd, const char *req, char *resp, size_t sz);
void train_cmd_update_delay(int fd, const char *req, char *resp, size_t sz);
void train_cmd_get_info(int fd, const char *req, char *resp, size_t sz);
void train_cmd_get_departures_next_hour(int fd, const char *req, char *resp, size_t sz);
void train_cmd_get_arrivals_next_hour(int fd, const char *req, char *resp, size_t sz);
void train_cmd_get_eta(int fd, const char *req, char *resp, size_t sz);
void train_cmd_help(int fd, char *resp, size_t sz);
void train_cmd_get_route(int fd, const char *req, char *resp, size_t sz);
void train_cmd_get_status(int fd, const char *req, char *resp, size_t sz);
void train_cmd_get_board(int fd, const char *req, char *resp, size_t sz);



//initializare
void init_trains() {
    trains_init("trains.xml");
    users_init("users.xml");

    printf("[server] Server pornit. Gata de comenzi. Trenuri=%d, Useri=%d\n",
           train_get_count(), user_get_count());
}

//procesarea comenzilor
int process_command(int fd, const char *request, char *response, size_t resp_size) {

//login
    if (strncmp(request, "LOGIN", 5) == 0) {
        user_cmd_login(fd, request, response, resp_size);
        return 0;
    }
// quit
    if (strcmp(request, "QUIT") == 0) {
        snprintf(response, resp_size, "OK QUIT\n");
        return 1;
    }

//logout
    if (strcmp(request, "LOGOUT") == 0) {
        return user_cmd_logout(fd, response, resp_size);
    }

    if (strcmp(request, "HELP") == 0) {
    train_cmd_help(fd, response, resp_size);
    return 0;
}

// necesita login
    if (!require_login(fd, response, resp_size)) return 0;

//comenzile pentru useri
    if (strcmp(request, "GET_MY_USER") == 0) {
        user_cmd_get_my_user(fd, response, resp_size);
    }
    else if (strcmp(request, "GET_MY_STATION") == 0) {
        user_cmd_get_my_station(fd, response, resp_size);
    }
    else if (strncmp(request, "SWITCH_STATION", 14) == 0) {
        user_cmd_switch_station(fd, request, response, resp_size);
    }

//comenzile pentru trenuri
    else if (strcmp(request, "GET_TODAY") == 0) {
        train_build_today_list(response, resp_size);
    }
    else if (strncmp(request, "GET_CONDUCTOR", 13) == 0) {
        train_cmd_get_conductor(fd, request, response, resp_size);
    }
    else if (strncmp(request, "GET_CARGO", 8) == 0) {
        train_cmd_get_cargo(fd, request, response, resp_size);
    }
    else if (strncmp(request, "SWITCH_CONDUCTOR", 16) == 0) {
        train_cmd_switch_conductor(fd, request, response, resp_size);
    }
    else if (strncmp(request, "SWITCH_CARGO", 12) == 0) {
        train_cmd_switch_cargo(fd, request, response, resp_size);
    }
    else if (strncmp(request, "GET_STATION", 11) == 0) {
        train_cmd_get_station(fd, request, response, resp_size);
    }
    else if (strncmp(request, "UPDATE_DELAY", 12) == 0 || strncmp(request, "REPORT_DELAY", 12) == 0) {
        train_cmd_update_delay(fd, request, response, resp_size);
    }
    else if (strncmp(request, "GET_INFO", 8) == 0) {
        train_cmd_get_info(fd, request, response, resp_size);
    }
    else if (strncmp(request, "GET_DEPARTURES_NEXT_HOUR", 24) == 0) {
        train_cmd_get_departures_next_hour(fd, request, response, resp_size);
    }
    else if (strncmp(request, "GET_ARRIVALS_NEXT_HOUR", 22) == 0) {
        train_cmd_get_arrivals_next_hour(fd, request, response, resp_size);
    }
    else if (strncmp(request, "GET_ETA", 7) == 0) {
        train_cmd_get_eta(fd, request, response, resp_size);
    }
    else if (strncmp(request, "GET_ROUTE", 9) == 0) {
    train_cmd_get_route(fd, request, response, resp_size);
    }
    else if (strncmp(request, "GET_STATUS", 10) == 0) {
    train_cmd_get_status(fd, request, response, resp_size);
    }
    else if (strncmp(request, "GET_BOARD", 9) == 0) {
        train_cmd_get_board(fd, request, response, resp_size);
    }
    else {
        snprintf(response, resp_size, "ERR UNKNOWN_COMMAND %s\n", request);
    }

    return 0;
}
