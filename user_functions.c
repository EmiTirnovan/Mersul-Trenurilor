#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/select.h> 

//acelasi struct functional
typedef struct {
    int logged_in;
    char username[32];
    char role[16];     
    char station[32];
} ClientState;

extern ClientState clients[FD_SETSIZE];
//struct pt date users
typedef struct {
    char name[32];
    char pass[32];
    char station[32];
    char role[16];
} User;

#define MAX_USERS 32
static User users[MAX_USERS];
static int user_count = 0;

//extract tags
static void extract_tag_value(const char *line, const char *tag, char *out, size_t out_size) {
    char open[64], close[64];
    snprintf(open, sizeof(open), "<%s>", tag);
    snprintf(close, sizeof(close), "</%s>", tag);

    const char *start = strstr(line, open);
    if (!start) return;
    start += strlen(open);

    const char *end = strstr(start, close);
    if (!end) return;

    size_t len = (size_t)(end - start);
    if (len >= out_size) len = out_size - 1;

    strncpy(out, start, len);
    out[len] = '\0';
}

//incarc user.xml
static void load_users_from_xml(const char *filename) {
    FILE *f = fopen(filename, "r");
    if (!f) {
        perror("[server] Nu pot deschide users.xml");
        return;
    }

    char line[256];
    User cur;
    memset(&cur, 0, sizeof(cur));
    user_count = 0;

    while (fgets(line, sizeof(line), f)) {
        char v[128]; v[0] = '\0';

        extract_tag_value(line, "name", v, sizeof(v));
        if (v[0]) strncpy(cur.name, v, sizeof(cur.name) - 1);

        v[0] = '\0';
        extract_tag_value(line, "pass", v, sizeof(v));
        if (v[0]) strncpy(cur.pass, v, sizeof(cur.pass) - 1);

        v[0] = '\0';
        extract_tag_value(line, "station", v, sizeof(v));
        if (v[0]) strncpy(cur.station, v, sizeof(cur.station) - 1);

        v[0] = '\0';
        extract_tag_value(line, "role", v, sizeof(v));
        if (v[0]) strncpy(cur.role, v, sizeof(cur.role) - 1);

        if (strstr(line, "</user>")) {
            if (cur.name[0] && cur.pass[0] && cur.role[0]) {
                if (user_count < MAX_USERS) users[user_count++] = cur;
            }
            memset(&cur, 0, sizeof(cur));
        }
    }

    fclose(f);
}

void users_init(const char *filename) {
    load_users_from_xml(filename);
}

int user_get_count(void) {
    return user_count;
}

int require_login(int fd, char *resp, size_t sz) {
    if (!clients[fd].logged_in) {
        snprintf(resp, sz, "ERR NOT_LOGGED_IN\n");
        return 0;
    }
    return 1;
}

int is_admin(int fd) {
    return clients[fd].logged_in && strcmp(clients[fd].role, "admin") == 0;
}

void user_cmd_login(int fd, const char *req, char *resp, size_t sz) {
    char u[32], p[32];
    if (sscanf(req, "LOGIN %31s %31s", u, p) != 2) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: LOGIN <user> <pass>\n");
        return;
    }

    for (int i = 0; i < user_count; i++) {
        if (strcmp(users[i].name, u) == 0 && strcmp(users[i].pass, p) == 0) {
            clients[fd].logged_in = 1;
            strncpy(clients[fd].username, u, sizeof(clients[fd].username) - 1);
            strncpy(clients[fd].role, users[i].role, sizeof(clients[fd].role) - 1);

// admin nu are statie, are caracterul '*' care poate fi schimbat ulterior cu o statie
            strncpy(clients[fd].station, users[i].station, sizeof(clients[fd].station) - 1);

            snprintf(resp, sz, "OK LOGIN user=%s role=%s station=%s\n",
                     clients[fd].username, clients[fd].role, clients[fd].station);
            return;
        }
    }

    snprintf(resp, sz, "ERR LOGIN invalid credentials\n");
}

//logout
int user_cmd_logout(int fd, char *resp, size_t sz) {
//resetez structura socketului, dar ramane deschis
    memset(&clients[fd], 0, sizeof(ClientState));
    snprintf(resp, sz, "OK LOGOUT. You can LOGIN again.\n");
    return 0; 
}

//get my user
void user_cmd_get_my_user(int fd, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;
    snprintf(resp, sz, "OK MY_USER name=%s role=%s station=%s\n",
             clients[fd].username, clients[fd].role, clients[fd].station);
}
//get my station
void user_cmd_get_my_station(int fd, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;
    snprintf(resp, sz, "OK MY_STATION %s\n", clients[fd].station);
}
//swicth station
void user_cmd_switch_station(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;
    if (!is_admin(fd)) {
        snprintf(resp, sz, "ERR ADMIN_ONLY\n");
        return;
    }

    char st[32];
    if (sscanf(req, "SWITCH_STATION %31s", st) != 1) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: SWITCH_STATION <station>\n");
        return;
    }

    strncpy(clients[fd].station, st, sizeof(clients[fd].station) - 1);
    snprintf(resp, sz, "OK STATION_SWITCHED %s\n", clients[fd].station);
}
