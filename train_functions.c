#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <sys/select.h>

// struct pt useri
typedef struct {
    int logged_in;
    char username[32];
    char role[16]; 
    char station[32];  
} ClientState;

extern ClientState clients[FD_SETSIZE];

//preluat din user_func
extern int require_login(int fd, char *resp, size_t sz);
extern int is_admin(int fd);

//struct pt trenuri
#define MAX_STOPS 16
typedef struct {
    char station[32];
    char arr_time[6];   /* HH:MM sau "" */
    char dep_time[6];   /* HH:MM sau "" */
} Stop;

typedef struct {
    int id;
    char code[16];
    char from[32];
    char to[32];
    char conductor[64];
    char cargo[32];

    int delay_min;      //delay global setat prin UPDATE_DELAY

    Stop stops[MAX_STOPS];
    int stop_count;
} Train;

#define MAX_TRAINS 32
static Train trains[MAX_TRAINS];
static int train_count = 0;

//extract din XML, practic parser-ul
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

// functie de utilitate pentru transformare ora
static int hhmm_to_minutes(const char *hhmm) {
    int h, m;
    if (!hhmm || !hhmm[0]) return -1;
    if (sscanf(hhmm, "%d:%d", &h, &m) != 2) return -1;
    return h * 60 + m;
}

static int get_current_minutes() {
    time_t now = time(NULL);
    struct tm *tmv = localtime(&now);
    return tmv->tm_hour * 60 + tmv->tm_min;
}

static int norm_day_min(int m) {
    // normalizez minutele
    int r = m % 1440;
    if (r < 0) r += 1440;
    return r;
}

static void minutes_to_hhmm(int m, char out[6]) {
    m = norm_day_min(m);
    snprintf(out, 6, "%02d:%02d", (m / 60) % 24, m % 60);
}

static int in_window_mod_day(int t, int start, int end) {
    t = norm_day_min(t);
    start = norm_day_min(start);
    end = norm_day_min(end);

    if (start <= end) return (t >= start && t <= end);
    // trec de miezul noptii
    return (t >= start || t <= end);
}

//gasesc trenul duopa ID
static Train *find_train_by_id(int id) {
    for (int i = 0; i < train_count; i++) {
        if (trains[i].id == id) return &trains[i];
    }
    return NULL;
}

static Stop *find_stop(Train *t, const char *station) {
    if (!t) return NULL;
    for (int i = 0; i < t->stop_count; i++) {
        if (strcmp(t->stops[i].station, station) == 0) return &t->stops[i];
    }
    return NULL;
}

static Stop *find_last_stop_with_arr(Train *t) {
    if (!t) return NULL;
    for (int i = t->stop_count - 1; i >= 0; i--) {
        if (t->stops[i].arr_time[0]) return &t->stops[i];
    }
    return NULL;
}

//verficiare daca trenul este acum in statie, luat dupa arr si dep
static int train_is_in_station_now(const Train *t, const char *station) {
    if (!t || !station || !station[0]) return 0;

    int now = get_current_minutes();

    for (int i = 0; i < t->stop_count; i++) {
        if (strcmp(t->stops[i].station, station) != 0) continue;

        int arr = hhmm_to_minutes(t->stops[i].arr_time);
        int dep = hhmm_to_minutes(t->stops[i].dep_time);

        if (arr != -1) arr += t->delay_min;
        if (dep != -1) dep += t->delay_min;

        if (arr == -1 && dep == -1) return 0;
        if (arr == -1) arr = dep;
        if (dep == -1) dep = arr;
        if (now >= arr && now <= dep) return 1;
        return 0;
    }

    return 0;
}

// parserul adevarat pe linii a trains.xml
static void load_trains_from_xml(const char *filename) {
    FILE *f = fopen(filename, "r");
    if (!f) {
        perror("[server] Nu pot deschide trains.xml");
        exit(1);
    }

    char line[256];
    Train cur;
    Stop cur_stop;
    int in_train = 0;
    int in_stop = 0;

    memset(&cur, 0, sizeof(cur));
    memset(&cur_stop, 0, sizeof(cur_stop));
    train_count = 0;

    while (fgets(line, sizeof(line), f)) {
        char v[128]; v[0] = '\0';

        if (strstr(line, "<train>")) {
            in_train = 1;
            memset(&cur, 0, sizeof(cur));
            cur.stop_count = 0;
            cur.delay_min = 0;
            continue;
        }

        if (!in_train) continue;

        extract_tag_value(line, "id", v, sizeof(v));
        if (v[0]) cur.id = atoi(v);

        v[0] = '\0';
        extract_tag_value(line, "code", v, sizeof(v));
        if (v[0]) strncpy(cur.code, v, sizeof(cur.code) - 1);

        v[0] = '\0';
        extract_tag_value(line, "from", v, sizeof(v));
        if (v[0]) strncpy(cur.from, v, sizeof(cur.from) - 1);

        v[0] = '\0';
        extract_tag_value(line, "to", v, sizeof(v));
        if (v[0]) strncpy(cur.to, v, sizeof(cur.to) - 1);

        v[0] = '\0';
        extract_tag_value(line, "conductor", v, sizeof(v));
        if (v[0]) strncpy(cur.conductor, v, sizeof(cur.conductor) - 1);

        v[0] = '\0';
        extract_tag_value(line, "cargo", v, sizeof(v));
        if (v[0]) strncpy(cur.cargo, v, sizeof(cur.cargo) - 1);

        if (strstr(line, "<stop>")) {
            in_stop = 1;
            memset(&cur_stop, 0, sizeof(cur_stop));
            continue;
        }

        if (in_stop) {
            v[0] = '\0';
            extract_tag_value(line, "station", v, sizeof(v));
            if (v[0]) strncpy(cur_stop.station, v, sizeof(cur_stop.station) - 1);

            v[0] = '\0';
            extract_tag_value(line, "arr", v, sizeof(v));
            if (v[0]) strncpy(cur_stop.arr_time, v, sizeof(cur_stop.arr_time) - 1);

            v[0] = '\0';
            extract_tag_value(line, "dep", v, sizeof(v));
            if (v[0]) strncpy(cur_stop.dep_time, v, sizeof(cur_stop.dep_time) - 1);

            v[0] = '\0';
            extract_tag_value(line, "delay", v, sizeof(v));
            if (v[0]) cur.delay_min = atoi(v);


            if (strstr(line, "</stop>")) {
                in_stop = 0;
                if (cur.stop_count < MAX_STOPS && cur_stop.station[0]) {
                    cur.stops[cur.stop_count++] = cur_stop;
                }
                memset(&cur_stop, 0, sizeof(cur_stop));
            }
        }

        if (strstr(line, "</train>")) {
            in_train = 0;
            if (cur.id > 0 && train_count < MAX_TRAINS) {
                trains[train_count++] = cur;
            }
            memset(&cur, 0, sizeof(cur));
        }
    }

    fclose(f);
}

//API public
void trains_init(const char *filename) {
    load_trains_from_xml(filename);
}

int train_get_count(void) {
    return train_count;
}

// functie helper pentru a tine logica unde e trenul
static void append_train_line(char *buf, size_t bufsize, const Train *t) {
    const char *dep = "";
    const char *arr = "";
    if (t->stop_count > 0) {
        dep = t->stops[0].dep_time;
        arr = t->stops[t->stop_count - 1].arr_time;
    }

    char line[512];
    snprintf(line, sizeof(line),
             "ID=%d %s %s->%s | dep %s | arr %s | delay=%d | conductor=%s | cargo=%s\n",
             t->id, t->code, t->from, t->to,
             dep, arr, t->delay_min, t->conductor, t->cargo);

    strncat(buf, line, bufsize - strlen(buf) - 1);
}

void train_build_today_list(char *response, size_t bufsize) {
    snprintf(response, bufsize, "OK GET_TODAY\n%d trenuri:\n", train_count);
    for (int i = 0; i < train_count; i++) append_train_line(response, bufsize, &trains[i]);
}

//GET_CONDUCTOR
void train_cmd_get_conductor(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    int id;
    if (sscanf(req, "GET_CONDUCTOR %d", &id) != 1) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: GET_CONDUCTOR <train_id>\n");
        return;
    }

    Train *t = find_train_by_id(id);
    if (!t) {
        snprintf(resp, sz, "ERR NOT_FOUND train_id=%d\n", id);
        return;
    }

    snprintf(resp, sz, "OK GET_CONDUCTOR id=%d conductor=%s\n", id, t->conductor);
}

void train_cmd_get_cargo(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    int id;
    if (sscanf(req, "GET_CARGO %d", &id) != 1) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: GET_CARGO <train_id>\n");
        return;
    }

    Train *t = find_train_by_id(id);
    if (!t) {
        snprintf(resp, sz, "ERR NOT_FOUND train_id=%d\n", id);
        return;
    }

    snprintf(resp, sz, "OK GET_CARGO id=%d cargo=%s\n", id, t->cargo);
}

// SWITCH_CONDUCTOR pt admin
void train_cmd_switch_conductor(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;
    if (!is_admin(fd)) {
        snprintf(resp, sz, "ERR ADMIN_ONLY\n");
        return;
    }

    int id;
    if (sscanf(req, "SWITCH_CONDUCTOR %d", &id) != 1) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: SWITCH_CONDUCTOR <train_id> <new_name>\n");
        return;
    }

    const char *p = strstr(req, "SWITCH_CONDUCTOR");
    if (!p) { snprintf(resp, sz, "ERR BAD_PARAMS\n"); return; }

    p = strchr(p, ' '); if (!p) { snprintf(resp, sz, "ERR BAD_PARAMS\n"); return; }
    p++; 
    p = strchr(p, ' '); if (!p) { snprintf(resp, sz, "ERR BAD_PARAMS missing name\n"); return; }
    p++; 

    if (!p[0]) { snprintf(resp, sz, "ERR BAD_PARAMS missing name\n"); return; }

    Train *t = find_train_by_id(id);
    if (!t) {
        snprintf(resp, sz, "ERR NOT_FOUND train_id=%d\n", id);
        return;
    }

    strncpy(t->conductor, p, sizeof(t->conductor) - 1);
    snprintf(resp, sz, "OK SWITCH_CONDUCTOR id=%d conductor=%s\n", id, t->conductor);
}

void train_cmd_switch_cargo(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;
    if (!is_admin(fd)) {
        snprintf(resp, sz, "ERR ADMIN_ONLY\n");
        return;
    }

    int id;
    if (sscanf(req, "SWITCH_CARGO %d", &id) != 1) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: SWITCH_CARGO <train_id> <new_cargo>\n");
        return;
    }

    const char *p = strstr(req, "SWITCH_CARGO");
    if (!p) { snprintf(resp, sz, "ERR BAD_PARAMS\n"); return; }

    p = strchr(p, ' '); if (!p) { snprintf(resp, sz, "ERR BAD_PARAMS\n"); return; }
    p++; 
    p = strchr(p, ' '); if (!p) { snprintf(resp, sz, "ERR BAD_PARAMS missing cargo\n"); return; }
    p++; 

    if (!p[0]) { snprintf(resp, sz, "ERR BAD_PARAMS missing cargo\n"); return; }

    Train *t = find_train_by_id(id);
    if (!t) {
        snprintf(resp, sz, "ERR NOT_FOUND train_id=%d\n", id);
        return;
    }

    strncpy(t->cargo, p, sizeof(t->cargo) - 1);
    snprintf(resp, sz, "OK SWITCH_CARGO id=%d cargo=%s\n", id, t->cargo);
}

//GET_STATION
void train_cmd_get_station(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    int id;
    char st[32];
    if (sscanf(req, "GET_STATION %d %31s", &id, st) != 2) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: GET_STATION <train_id> <station>\n");
        return;
    }

    Train *t = find_train_by_id(id);
    if (!t) { snprintf(resp, sz, "ERR NOT_FOUND train_id=%d\n", id); return; }

    Stop *s = find_stop(t, st);
    if (!s) { snprintf(resp, sz, "ERR NOT_FOUND station=%s\n", st); return; }

    int arr = hhmm_to_minutes(s->arr_time);
    int dep = hhmm_to_minutes(s->dep_time);

    char arr_out[16] = "-";
    char dep_out[16] = "-";

    if (arr != -1) {
        arr += t->delay_min;
        snprintf(arr_out, sizeof(arr_out), "%02d:%02d", (arr/60)%24, arr%60);
    }
    if (dep != -1) {
        dep += t->delay_min;
        snprintf(dep_out, sizeof(dep_out), "%02d:%02d", (dep/60)%24, dep%60);
    }

    snprintf(resp, sz, "OK GET_STATION id=%d station=%s arr=%s dep=%s delay=%d\n",
             id, st, arr_out, dep_out, t->delay_min);
}
// salvarea in XML pt a tine persistenta
static void save_trains_to_xml(const char *filename) {
    FILE *f = fopen(filename, "w");
    if (!f) {
        perror("[server] Eroare la scrierea in trains.xml");
        return;
    }

    fprintf(f, "<trains>\n\n");

    for (int i = 0; i < train_count; i++) {
        Train *t = &trains[i];
        fprintf(f, "  <train>\n");
        fprintf(f, "    <id>%d</id>\n", t->id);
        fprintf(f, "    <code>%s</code>\n", t->code);
        fprintf(f, "    <from>%s</from>\n", t->from);
        fprintf(f, "    <to>%s</to>\n", t->to);
        fprintf(f, "    <conductor>%s</conductor>\n", t->conductor);
        fprintf(f, "    <cargo>%s</cargo>\n", t->cargo);
        
        for (int j = 0; j < t->stop_count; j++) {
            Stop *s = &t->stops[j];
            fprintf(f, "    <stop>\n");
            fprintf(f, "      <station>%s</station>\n", s->station);
            fprintf(f, "      <arr>%s</arr>\n", s->arr_time);
            fprintf(f, "      <dep>%s</dep>\n", s->dep_time);
            fprintf(f, "      <delay>%d</delay>\n", t->delay_min);
            fprintf(f, "    </stop>\n");
        }
        fprintf(f, "  </train>\n\n");
    }

    fprintf(f, "</trains>\n");
    fclose(f);
    printf("[server] trains.xml a fost actualizat cu noile intarzieri.\n");
}


// UPDATE_DELAY
void train_cmd_update_delay(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    int id, mins;
    if (sscanf(req, "UPDATE_DELAY %d %d", &id, &mins) != 2) {
        if (sscanf(req, "REPORT_DELAY %d %d", &id, &mins) != 2) {
            snprintf(resp, sz, "ERR BAD_PARAMS usage: UPDATE_DELAY <id> <minutes>\n");
            return;
        }
    }

    Train *t = find_train_by_id(id);
    if (!t) {
        snprintf(resp, sz, "ERR NOT_FOUND train_id=%d\n", id);
        return;
    }

    if (!is_admin(fd)) {
        if (clients[fd].station[0] == '\0' || strcmp(clients[fd].station, "*") == 0) {
            snprintf(resp, sz, "ERR NO_STATION_ASSIGNED\n");
            return;
        }

        //verif daca trenul e in statia userului
        if (!train_is_in_station_now(t, clients[fd].station)) {
            snprintf(resp, sz, "ERR TRAIN_NOT_IN_YOUR_STATION station=%s\n", clients[fd].station);
            return;
        }
    }
    // actualizez memoria fiind imd valabil pt toti userii
    t->delay_min = mins;
    // salvez modificarile in xml
    save_trains_to_xml("trains.xml");
    trains_init("trains.xml");
    snprintf(resp, sz, "OK UPDATE_DELAY id=%d delay=%d (XML updated & reloaded)\n", id, mins);
}
//GET_INFO
void train_cmd_get_info(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    int id;
    if (sscanf(req, "GET_INFO %d", &id) != 1) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: GET_INFO <train_id>\n");
        return;
    }

    Train *t = find_train_by_id(id);
    if (!t) {
        snprintf(resp, sz, "ERR NOT_FOUND train_id=%d\n", id);
        return;
    }

    int now = get_current_minutes();

    for (int i = 0; i < t->stop_count; i++) {
        Stop *s = &t->stops[i];

        int arr = hhmm_to_minutes(s->arr_time);
        int dep = hhmm_to_minutes(s->dep_time);

        if (arr != -1) arr += t->delay_min;
        if (dep != -1) dep += t->delay_min;

        if (arr == -1 && dep != -1) arr = dep;
        if (dep == -1 && arr != -1) dep = arr;

        if (arr == -1 && dep == -1) continue;

        if (now >= arr && now <= dep) {
            char arr_s[8], dep_s[8];
            snprintf(arr_s, sizeof(arr_s), "%02d:%02d", (arr / 60) % 24, arr % 60);
            snprintf(dep_s, sizeof(dep_s), "%02d:%02d", (dep / 60) % 24, dep % 60);

            snprintf(resp, sz,
                "OK GET_INFO\n"
                "Tren=%d\n"
                "Statie=%s\n"
                "Ajunge=%s\n"
                "Pleaca=%s\n"
                "Delay=%d\n"
                "Conductor=%s\n"
                "Cargo=%s\n",
                t->id,
                s->station,
                arr_s,
                dep_s,
                t->delay_min,
                t->conductor,
                t->cargo
            );
            return;
        }
    }

    snprintf(resp, sz, "ERR TRAIN_NOT_IN_STATION train_id=%d\n", id);
}

//STATUS
static void build_status_from_delay(int delay, char *out, size_t outsz) {
    if (delay == 0) snprintf(out, outsz, "ON_TIME");
    else if (delay > 0) snprintf(out, outsz, "DELAYED(+%d)", delay);
    else snprintf(out, outsz, "EARLY(%d)", delay); /* delay e negativ */
}

//GET_DEPARTURES_NEXT_HOUR 

void train_cmd_get_departures_next_hour(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    char station[32] = {0};

    if (is_admin(fd)) {
        if (sscanf(req, "GET_DEPARTURES_NEXT_HOUR %31s", station) != 1) {
            strncpy(station, clients[fd].station, sizeof(station) - 1);
        }
    } else {
        if (clients[fd].station[0] == '\0' || strcmp(clients[fd].station, "*") == 0) {
            snprintf(resp, sz, "ERR NO_STATION_ASSIGNED\n");
            return;
        }
        strncpy(station, clients[fd].station, sizeof(station) - 1);
    }

    int now = get_current_minutes();
    int end = now + 60;

    int count = 0;
    char body[1600];
    body[0] = '\0';

    for (int i = 0; i < train_count; i++) {
        Train *t = &trains[i];
        Stop *s = find_stop(t, station);
        if (!s) continue;
        if (!s->dep_time[0]) continue;

        int dep_plan = hhmm_to_minutes(s->dep_time);
        if (dep_plan < 0) continue;

        int dep_actual = dep_plan + t->delay_min;

        if (!in_window_mod_day(dep_actual, now, end)) continue;

        char plan_s[6], act_s[6], status[32];
        minutes_to_hhmm(dep_plan, plan_s);
        minutes_to_hhmm(dep_actual, act_s);
        build_status_from_delay(t->delay_min, status, sizeof(status));

        char line[256];
        snprintf(line, sizeof(line),
                 "ID=%d %s to=%s plan=%s actual=%s status=%s\n",
                 t->id, t->code, t->to, plan_s, act_s, status);
        strncat(body, line, sizeof(body) - strlen(body) - 1);
        count++;
    }

    snprintf(resp, sz,
             "OK GET_DEPARTURES_NEXT_HOUR station=%s now_window=%dmin\n%d trenuri:\n%s",
             station, 60, count, body);
}

//GET_ARRIVALS_NEXT_HOUR 

void train_cmd_get_arrivals_next_hour(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    char station[32] = {0};

    if (is_admin(fd)) {
        if (sscanf(req, "GET_ARRIVALS_NEXT_HOUR %31s", station) != 1) {
            strncpy(station, clients[fd].station, sizeof(station) - 1);
        }
    } else {
        if (clients[fd].station[0] == '\0' || strcmp(clients[fd].station, "*") == 0) {
            snprintf(resp, sz, "ERR NO_STATION_ASSIGNED\n");
            return;
        }
        strncpy(station, clients[fd].station, sizeof(station) - 1);
    }

    int now = get_current_minutes();
    int end = now + 60;

    int count = 0;
    char body[1600];
    body[0] = '\0';

    for (int i = 0; i < train_count; i++) {
        Train *t = &trains[i];
        Stop *s = find_stop(t, station);
        if (!s) continue;
        if (!s->arr_time[0]) continue;

        int arr_plan = hhmm_to_minutes(s->arr_time);
        if (arr_plan < 0) continue;

        int arr_actual = arr_plan + t->delay_min;

        if (!in_window_mod_day(arr_actual, now, end)) continue;

        char plan_s[6], act_s[6], status[32];
        minutes_to_hhmm(arr_plan, plan_s);
        minutes_to_hhmm(arr_actual, act_s);
        build_status_from_delay(t->delay_min, status, sizeof(status));

        char line[256];
        snprintf(line, sizeof(line),
                 "ID=%d %s from=%s plan=%s actual=%s status=%s\n",
                 t->id, t->code, t->from, plan_s, act_s, status);
        strncat(body, line, sizeof(body) - strlen(body) - 1);
        count++;
    }

    snprintf(resp, sz,
             "OK GET_ARRIVALS_NEXT_HOUR station=%s now_window=%dmin\n%d trenuri:\n%s",
             station, 60, count, body);
}

//GET_ETA
void train_cmd_get_eta(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    int id;
    char st[32] = {0};

    int tokens = sscanf(req, "GET_ETA %d %31s", &id, st);
    if (tokens < 1) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: GET_ETA <train_id> [station]\n");
        return;
    }

    Train *t = find_train_by_id(id);
    if (!t) {
        snprintf(resp, sz, "ERR NOT_FOUND train_id=%d\n", id);
        return;
    }

    Stop *s = NULL;

    if (tokens == 2) {
        s = find_stop(t, st);
        if (!s) {
            snprintf(resp, sz, "ERR NOT_FOUND station=%s\n", st);
            return;
        }
    } else {
        s = find_last_stop_with_arr(t);
        if (!s) {
            snprintf(resp, sz, "ERR NO_ARRIVAL_DATA train_id=%d\n", id);
            return;
        }
        strncpy(st, s->station, sizeof(st) - 1);
    }

    if (!s->arr_time[0]) {
        snprintf(resp, sz, "ERR NO_ARRIVAL_TIME station=%s\n", st);
        return;
    }

    int arr_plan = hhmm_to_minutes(s->arr_time);
    if (arr_plan < 0) {
        snprintf(resp, sz, "ERR BAD_TIME_FORMAT station=%s\n", st);
        return;
    }

    int eta_min = arr_plan + t->delay_min;

    char plan_s[6], eta_s[6], status[32];
    minutes_to_hhmm(arr_plan, plan_s);
    minutes_to_hhmm(eta_min, eta_s);
    build_status_from_delay(t->delay_min, status, sizeof(status));

    snprintf(resp, sz,
             "OK GET_ETA id=%d station=%s plan=%s eta=%s delay=%d status=%s\n",
             id, st, plan_s, eta_s, t->delay_min, status);
}

void train_cmd_help(int fd, char *resp, size_t sz);
void train_cmd_get_route(int fd, const char *req, char *resp, size_t sz);
void train_cmd_get_status(int fd, const char *req, char *resp, size_t sz);

//GET_BOARD
typedef struct {
    int train_idx;
    int time_min;   
} BoardEntry;

int compare_board_entries(const void *a, const void *b) {
    BoardEntry *entryA = (BoardEntry *)a;
    BoardEntry *entryB = (BoardEntry *)b;
    return entryA->time_min - entryB->time_min;
}

void train_cmd_get_board(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    char station[32];
    strncpy(station, clients[fd].station, sizeof(station) - 1);

    if (strcmp(station, "*") == 0) {
        snprintf(resp, sz, "ERR NO_STATION_SELECTED\n");
        return;
    }

    BoardEntry entries[MAX_TRAINS];
    int count = 0;
    for (int i = 0; i < train_count; i++) {
        Train *t = &trains[i];
        Stop *s = find_stop(t, station);
        
        if (s) {
            int time_ref = -1;
            if (s->dep_time[0]) {
                time_ref = hhmm_to_minutes(s->dep_time);
            } else if (s->arr_time[0]) {
                time_ref = hhmm_to_minutes(s->arr_time);
            }

            if (time_ref != -1) {
                entries[count].train_idx = i;
                entries[count].time_min = time_ref;
                count++;
            }
        }
    }

    qsort(entries, count, sizeof(BoardEntry), compare_board_entries);
    snprintf(resp, sz, "OK GET_BOARD %s (%d trenuri):\n", station, count);

    for (int i = 0; i < count; i++) {
        Train *t = &trains[entries[i].train_idx];
        Stop *s = find_stop(t, station);

        char time_str[10] = "--:--";
        minutes_to_hhmm(entries[i].time_min, time_str);

        char delay_str[32];
        if (t->delay_min == 0) strcpy(delay_str, "fara intarziere");
        else if (t->delay_min > 0) snprintf(delay_str, sizeof(delay_str), "+%d min", t->delay_min);
        else snprintf(delay_str, sizeof(delay_str), "%d min (avans)", t->delay_min);

        char dest[32];
        strcpy(dest, t->to);
        char line[256];
        snprintf(line, sizeof(line), 
            "[%s] %s spre %s | Delay: %s | Conductor: %s\n",
            time_str, t->code, dest, delay_str, t->conductor);

        strncat(resp, line, sz - strlen(resp) - 1);
    }
}

static int norm_day_min_local(int m) {
    int r = m % 1440;
    if (r < 0) r += 1440;
    return r;
}

static void minutes_to_hhmm_local(int m, char out[6]) {
    m = norm_day_min_local(m);
    snprintf(out, 6, "%02d:%02d", (m / 60) % 24, m % 60);
}
static int make_monotonic_abs(int plan_min, int prev_abs) {
    if (plan_min < 0) return -1;
    int cand = plan_min;
    while (cand < prev_abs) cand += 1440;
    return cand;
}

static int choose_now_abs(int now_min, int first_dep_abs) {
    int now_abs = now_min;
    if (now_abs + 180 < first_dep_abs) now_abs += 1440; 
    return now_abs;
}

void train_cmd_help(int fd, char *resp, size_t sz) {
    (void)fd;
    snprintf(resp, sz,
        "OK HELP\n"
        "General:\n"
        "  HELP\n"
        "  LOGIN <user> <pass>\n"
        "  LOGOUT\n"
        "  QUIT\n"
        "\n"
        "Trains:\n"
        "  GET_TODAY\n"
        "  GET_CONDUCTOR <train_id>\n"
        "  GET_CARGO <train_id>\n"
        "  GET_STATION <train_id> <station>\n"
        "  GET_INFO <train_id>\n"
        "  GET_ETA <train_id> [station]\n"
        "  GET_DEPARTURES_NEXT_HOUR [station]   (admin can pass station)\n"
        "  GET_ARRIVALS_NEXT_HOUR [station]     (admin can pass station)\n"
        "  GET_ROUTE <train_id>\n"
        "  GET_STATUS <train_id>\n"
        "  GET_BOARD\n"
        "\n"
        "Updates:\n"
        "  UPDATE_DELAY <train_id> <minutes>\n"
        "Admin only:\n"
        "  SWITCH_STATION <station>\n"
        "  SWITCH_CONDUCTOR <train_id> <new_name>\n"
        "  SWITCH_CARGO <train_id> <new_cargo>\n"
    );
}

void train_cmd_get_route(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    int id;
    if (sscanf(req, "GET_ROUTE %d", &id) != 1) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: GET_ROUTE <train_id>\n");
        return;
    }

    Train *t = find_train_by_id(id);
    if (!t) {
        snprintf(resp, sz, "ERR NOT_FOUND train_id=%d\n", id);
        return;
    }

    char out[65536];
    out[0] = '\0';

    char header[256];
    snprintf(header, sizeof(header),
             "OK GET_ROUTE id=%d code=%s from=%s to=%s delay=%d\n",
             t->id, t->code, t->from, t->to, t->delay_min);
    strncat(out, header, sizeof(out) - strlen(out) - 1);

    for (int i = 0; i < t->stop_count; i++) {
        Stop *s = &t->stops[i];

        int arr_plan = hhmm_to_minutes(s->arr_time);
        int dep_plan = hhmm_to_minutes(s->dep_time);

        int arr_act = (arr_plan >= 0) ? (arr_plan + t->delay_min) : -1;
        int dep_act = (dep_plan >= 0) ? (dep_plan + t->delay_min) : -1;

        char arrp[6] = "--:--", depp[6] = "--:--";
        char arra[6] = "--:--", depa[6] = "--:--";

        if (arr_plan >= 0) minutes_to_hhmm_local(arr_plan, arrp);
        if (dep_plan >= 0) minutes_to_hhmm_local(dep_plan, depp);
        if (arr_act  >= 0) minutes_to_hhmm_local(arr_act,  arra);
        if (dep_act  >= 0) minutes_to_hhmm_local(dep_act,  depa);

        char line[512];
        snprintf(line, sizeof(line),
                 "%2d) Statia=%s Ajunge (plan)=%s Ajunge (actual)=%s Pleaca (plan)=%s Pleaca (actual)=%s\n",
                 i + 1, s->station, arrp, arra, depp, depa);

        strncat(out, line, sizeof(out) - strlen(out) - 1);
        if (strlen(out) > sizeof(out) - 1024) {
            strncat(out, "...(truncated)\n", sizeof(out) - strlen(out) - 1);
            break;
        }
    }

    snprintf(resp, sz, "%s", out);
}


void train_cmd_get_status(int fd, const char *req, char *resp, size_t sz) {
    if (!require_login(fd, resp, sz)) return;

    int id;
    if (sscanf(req, "GET_STATUS %d", &id) != 1) {
        snprintf(resp, sz, "ERR BAD_PARAMS usage: GET_STATUS <train_id>\n");
        return;
    }

    Train *t = find_train_by_id(id);
    if (!t) {
        snprintf(resp, sz, "ERR NOT_FOUND train_id=%d\n", id);
        return;
    }

    int now_min = get_current_minutes(); 
    int dep0_plan = (t->stop_count > 0) ? hhmm_to_minutes(t->stops[0].dep_time) : -1;
    if (dep0_plan < 0) {
        snprintf(resp, sz, "ERR NO_DEPARTURE_DATA train_id=%d\n", id);
        return;
    }

    int dep0_abs = dep0_plan + t->delay_min;
    dep0_abs = norm_day_min_local(dep0_abs); 
    int now_abs = choose_now_abs(now_min, dep0_abs);

    int arr_abs[MAX_STOPS];
    int dep_abs[MAX_STOPS];
    for (int i = 0; i < MAX_STOPS; i++) { arr_abs[i] = -1; dep_abs[i] = -1; }

    int prev = 0;
    prev = dep0_abs;

    for (int i = 0; i < t->stop_count; i++) {
        int arrp = hhmm_to_minutes(t->stops[i].arr_time);
        int depp = hhmm_to_minutes(t->stops[i].dep_time);

        int arra = (arrp >= 0) ? (arrp + t->delay_min) : -1;
        int depa = (depp >= 0) ? (depp + t->delay_min) : -1;
        if (arra >= 0) {
            int a = norm_day_min_local(arra);
            arr_abs[i] = make_monotonic_abs(a, prev);
            if (arr_abs[i] >= 0) prev = arr_abs[i];
        }
        if (depa >= 0) {
            int d = norm_day_min_local(depa);
            dep_abs[i] = make_monotonic_abs(d, prev);
            if (dep_abs[i] >= 0) prev = dep_abs[i];
        }

        if (arr_abs[i] < 0 && dep_abs[i] >= 0) arr_abs[i] = dep_abs[i];
        if (dep_abs[i] < 0 && arr_abs[i] >= 0) dep_abs[i] = arr_abs[i];
    }

    int last_arr = -1;
    int last_idx = -1;
    for (int i = t->stop_count - 1; i >= 0; i--) {
        if (arr_abs[i] >= 0) { last_arr = arr_abs[i]; last_idx = i; break; }
    }
    if (last_arr < 0) {
        snprintf(resp, sz, "ERR NO_ARRIVAL_DATA train_id=%d\n", id);
        return;
    }

    char eta_final[6];
    minutes_to_hhmm_local(last_arr, eta_final);
    if (now_abs < dep0_abs) {
        char eta_next[6] = "--:--";
        char next_station[32] = "";
        strncpy(next_station, t->stops[0].station, sizeof(next_station) - 1);
        minutes_to_hhmm_local(dep0_abs, eta_next);

        snprintf(resp, sz,
            "OK GET_STATUS id=%d code=%s delay=%d\n"
            "Status=URMEAZA SA PLECE\n"
            "Urmatoarea statie=%s\n"
            "Ajunge in urmatoarea statie la (eta) =%s\n"
            "Ora statia finala=%s\n",
            t->id, t->code, t->delay_min,
            next_station, eta_next, eta_final
        );
        return;
    }
    if (now_abs > last_arr) {
        snprintf(resp, sz,
            "OK GET_STATUS id=%d code=%s delay=%d\n"
            "Status=A AJUNS LA CAPAT DE LINIE\n"
            "Capat de linie=%s\n"
            "Ora statia finala=%s\n",
            t->id, t->code, t->delay_min,
            t->stops[last_idx].station,
            eta_final
        );
        return;
    }
//verific daca e in statie
    for (int i = 0; i < t->stop_count; i++) {
        if (arr_abs[i] < 0 || dep_abs[i] < 0) continue;
        if (now_abs >= arr_abs[i] && now_abs <= dep_abs[i]) {
            char arrh[6], deph[6];
            minutes_to_hhmm_local(arr_abs[i], arrh);
            minutes_to_hhmm_local(dep_abs[i], deph);

            snprintf(resp, sz,
                "OK GET_STATUS id=%d code=%s delay=%d\n"
                "status= Trenul se afla in statie\n"
                "Statia curenta=%s\n"
                "Ajunge=%s\n"
                "Pleaca=%s\n"
                "Capat de linie (eta) =%s\n",
                t->id, t->code, t->delay_min,
                t->stops[i].station,
                arrh, deph,
                eta_final
            );
            return;
        }
    }

// verific pe unde e trenul in mers, intre care statii
    for (int i = 0; i < t->stop_count - 1; i++) {
        if (dep_abs[i] < 0 || arr_abs[i + 1] < 0) continue;
        if (now_abs > dep_abs[i] && now_abs < arr_abs[i + 1]) {
            char eta_next[6];
            minutes_to_hhmm_local(arr_abs[i + 1], eta_next);

            snprintf(resp, sz,
                "OK GET_STATUS id=%d code=%s delay=%d\n"
                "status=Trenul se afla in mers pe ruta intre %s - %s\n"
                "Urmatoarea Statie(eta) =%s\n"
                "Capat de linie (eta) =%s\n",
                t->id, t->code, t->delay_min,
                t->stops[i].station,
                t->stops[i + 1].station,
                eta_next,
                eta_final
            );
            return;
        }
    }
    snprintf(resp, sz,
        "OK GET_STATUS id=%d code=%s delay=%d\n"
        "state=UNKNOWN\n"
        "eta_final=%s\n",
        t->id, t->code, t->delay_min, eta_final
    );
}
