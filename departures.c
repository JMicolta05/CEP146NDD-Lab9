#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ── Limits ──────────────────────────────────────────────────────────── */
#define MAX_ROUTES      50
#define MAX_TIMES       100
#define MAX_NAME_LEN    64
#define MAX_NUM_LEN     16
#define MAX_STATUS_LEN  20
#define LINE_BUF        4096

/* ── ANSI colour / style macros ──────────────────────────────────────── */
#define RST     "\033[0m"
#define BOLD    "\033[1m"
#define BLINK   "\033[5m"
#define BG_BLK  "\033[40m"
#define BG_RED  "\033[41m"
#define FG_WHT  "\033[97m"
#define FG_AMB  "\033[93m"   /* amber  – clock / delayed status      */
#define FG_GRN  "\033[92m"   /* green  – on time / arriving          */
#define FG_RED  "\033[91m"   /* TTC red – branding / out of service  */
#define FG_DIM  "\033[2;37m" /* dim grey – column headers            */

/* ── Operational status codes (stored in Route.status) ──────────────── */
#define ST_ON_TIME       "ON_TIME"
#define ST_DELAYED       "DELAYED"
#define ST_OUT_OF_SVC    "OUT_OF_SERVICE"

/* ── Board column widths (content chars, 2-space gaps between columns) ─
 *
 *  Row: [2sp] W_SCHED [2sp] W_DEST [2sp] W_COUNT [2sp] W_STAT
 *  Total = 2+10+2+26+2+20+2+16 = 80
 */
#define W_SCHED  10
#define W_DEST   26
#define W_COUNT  20
#define W_STAT   16
#define ROW_W    (2 + W_SCHED + 2 + W_DEST + 2 + W_COUNT + 2 + W_STAT)

/* ── Data structures ─────────────────────────────────────────────────── */
typedef struct {
    int hour;
    int minute;
} DepartureTime;

typedef struct {
    char          number[MAX_NUM_LEN];
    char          name[MAX_NAME_LEN];
    char          status[MAX_STATUS_LEN];  /* ST_ON_TIME / DELAYED / OUT_OF_SVC */
    DepartureTime times[MAX_TIMES];
    int           num_times;
} Route;

static Route routes[MAX_ROUTES];
static int   num_routes = 0;

/* ── Time helpers ────────────────────────────────────────────────────── */

static int current_minutes(void)
{
    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);
    return t->tm_hour * 60 + t->tm_min;
}

/*
 * Returns minutes until the next scheduled departure for a route and
 * writes the actual scheduled time into *out_h / *out_m.
 * Returns -1 if no times are defined.
 */
static int next_departure(const Route *route, int *out_h, int *out_m)
{
    *out_h = -1;  *out_m = -1;
    if (route->num_times == 0)
        return -1;

    int now      = current_minutes();
    int min_wait = -1;

    for (int i = 0; i < route->num_times; i++) {
        int dep  = route->times[i].hour * 60 + route->times[i].minute;
        int wait = dep - now;
        if (wait < 0) wait += 24 * 60;

        if (min_wait == -1 || wait < min_wait) {
            min_wait = wait;
            *out_h   = route->times[i].hour;
            *out_m   = route->times[i].minute;
        }
    }
    return min_wait;
}

/* ── File loader ─────────────────────────────────────────────────────────
 *
 * File format – one route per line:
 *   <number> <name> [STATUS] <HH:MM> [<HH:MM> ...]
 *
 * STATUS is optional and must appear before the first time.
 * Recognised values: DELAYED  OUT_OF_SERVICE
 * If omitted the route defaults to ON_TIME.
 * Lines beginning with '#' and blank lines are ignored.
 *
 * Examples:
 *   501 Queen             08:00 08:15 08:30
 *   502 Spadina  DELAYED  08:05 08:25 08:45
 *   503 Kingston OUT_OF_SERVICE
 */
static int load_routes(const char *filename)
{
    FILE *fp = fopen(filename, "r");
    if (!fp) {
        fprintf(stderr, "Error: cannot open '%s'\n", filename);
        return 0;
    }

    char line[LINE_BUF];
    num_routes = 0;

    while (fgets(line, sizeof(line), fp) && num_routes < MAX_ROUTES) {

        if (line[0] == '\n' || line[0] == '\r' ||
            line[0] == '#'  || line[0] == '\0')
            continue;

        Route *r = &routes[num_routes];
        r->num_times = 0;
        strncpy(r->status, ST_ON_TIME, MAX_STATUS_LEN - 1);
        r->status[MAX_STATUS_LEN - 1] = '\0';

        /* Token 1: route number */
        char *token = strtok(line, " \t");
        if (!token) continue;
        strncpy(r->number, token, MAX_NUM_LEN - 1);
        r->number[MAX_NUM_LEN - 1] = '\0';

        /* Token 2: route name */
        token = strtok(NULL, " \t");
        if (!token) continue;
        strncpy(r->name, token, MAX_NAME_LEN - 1);
        r->name[MAX_NAME_LEN - 1] = '\0';

        /* Remaining tokens: optional STATUS keyword, then HH:MM times */
        while ((token = strtok(NULL, " \t\r\n")) != NULL) {
            int h, m;

            /* Check for status keyword first */
            if (strcmp(token, "DELAYED") == 0) {
                strncpy(r->status, ST_DELAYED, MAX_STATUS_LEN - 1);
                continue;
            }
            if (strcmp(token, "OUT_OF_SERVICE") == 0) {
                strncpy(r->status, ST_OUT_OF_SVC, MAX_STATUS_LEN - 1);
                continue;
            }

            /* Otherwise try to parse as HH:MM departure time */
            if (r->num_times < MAX_TIMES &&
                sscanf(token, "%d:%d", &h, &m) == 2 &&
                h >= 0 && h <= 23 && m >= 0 && m <= 59) {
                r->times[r->num_times].hour   = h;
                r->times[r->num_times].minute = m;
                r->num_times++;
            }
        }

        /* Accept routes with times OR routes marked OUT_OF_SERVICE (no times) */
        if (r->num_times > 0 || strcmp(r->status, ST_OUT_OF_SVC) == 0)
            num_routes++;
    }

    fclose(fp);
    return num_routes;
}

/* ── Board rendering ─────────────────────────────────────────────────── */

static void display_board(void)
{
    /* Clear screen, cursor home, hide cursor, black background */
    printf("\033[2J\033[H\033[?25l" BG_BLK);

    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);
    static const char *days[] = {
        "Sunday","Monday","Tuesday","Wednesday",
        "Thursday","Friday","Saturday"
    };

    /* Pre-compute next departure info and sort ascending by wait time */
    int wait[MAX_ROUTES], dep_h[MAX_ROUTES], dep_m[MAX_ROUTES];
    int order[MAX_ROUTES];

    for (int i = 0; i < num_routes; i++) {
        order[i] = i;
        if (strcmp(routes[i].status, ST_OUT_OF_SVC) == 0) {
            wait[i] = 99999;
            dep_h[i] = dep_m[i] = -1;
        } else {
            wait[i] = next_departure(&routes[i], &dep_h[i], &dep_m[i]);
            if (wait[i] < 0) wait[i] = 99999;
        }
    }

    /* Insertion sort by wait (out-of-service routes go to the bottom) */
    for (int i = 1; i < num_routes; i++) {
        int tmp = order[i], j = i - 1;
        while (j >= 0 && wait[order[j]] > wait[tmp]) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = tmp;
    }

    /* ── Header ──────────────────────────────────────────────────── */
    {
        const char *label = "  TTC | Departures | Departs";
        char        clk[32];
        snprintf(clk, sizeof(clk), "%s  %02d:%02d:%02d",
                 days[t->tm_wday], t->tm_hour, t->tm_min, t->tm_sec);

        int gap = ROW_W - (int)strlen(label) - (int)strlen(clk);
        if (gap < 1) gap = 1;

        printf(BOLD FG_RED "%s" RST "%*s" BOLD FG_AMB "%s" RST "\n",
               label, gap, "", clk);
    }

    /* ── Column headers ──────────────────────────────────────────── */
    printf(FG_DIM
           "  %-*s  %-*s  %-*s  %-*s\n" RST,
           W_SCHED, "Scheduled",
           W_DEST,  "To",
           W_COUNT, "Arriving In",
           W_STAT,  "Status");

    /* Separator line between column headers and data rows */
    {
        int k;
        printf(FG_DIM);
        for (k = 0; k < ROW_W; k++) printf("─");
        printf("\n" RST);
    }

    /* ── Data rows ───────────────────────────────────────────────── */
    for (int i = 0; i < num_routes; i++) {
        int idx = order[i];
        int w   = wait[idx];
        int dh  = dep_h[idx];
        int dm  = dep_m[idx];

        int out_of_svc = (strcmp(routes[idx].status, ST_OUT_OF_SVC) == 0);
        int delayed    = (strcmp(routes[idx].status, ST_DELAYED)    == 0);

        /* ---- Scheduled time ---- */
        char sched[16];
        if (out_of_svc || w >= 99999)
            snprintf(sched, sizeof(sched), "   --:--  ");
        else
            snprintf(sched, sizeof(sched), "   %02d:%02d  ", dh, dm);

        const char *time_col;
        if      (out_of_svc)        time_col = FG_DIM;
        else if (delayed)           time_col = FG_AMB;
        else if (w <= 2 && w >= 0)  time_col = BOLD FG_GRN;
        else                        time_col = BOLD FG_WHT;

        printf("%s%-*s" RST, time_col, W_SCHED, sched);

        /* ---- Destination with route badge ---- */
        {
            char badge[MAX_NUM_LEN + 4];
            snprintf(badge, sizeof(badge), " %s ", routes[idx].number);
            int blen       = (int)strlen(badge);
            int name_col_w = W_DEST - blen - 1;

            const char *badge_bg = out_of_svc ? "\033[2;41m" : BG_RED;
            const char *name_col = out_of_svc ? FG_DIM : FG_WHT;

            printf("  "
                   "%s" FG_WHT "%s" RST
                   "%s %-*s" RST,
                   badge_bg, badge,
                   name_col,
                   name_col_w > 0 ? name_col_w : 0,
                   routes[idx].name);
        }

        /* ---- Arriving In countdown ---- */
        {
            char buf[32];
            const char *cnt_col;

            if (out_of_svc) {
                snprintf(buf, sizeof(buf), "  --");
                cnt_col = FG_DIM;
            } else if (w == 0) {
                snprintf(buf, sizeof(buf), " Boarding now");
                cnt_col = BOLD BLINK FG_GRN;
            } else if (w == 1) {
                snprintf(buf, sizeof(buf), " Arriving in 1 min");
                cnt_col = BOLD FG_GRN;
            } else if (w < 99999) {
                snprintf(buf, sizeof(buf), " Arriving in %d mins", w);
                cnt_col = (w <= 5) ? BOLD FG_GRN : FG_WHT;
            } else {
                snprintf(buf, sizeof(buf), "  --");
                cnt_col = FG_DIM;
            }

            printf("  %s%-*s" RST, cnt_col, W_COUNT, buf);
        }

        /* ---- Status column ---- */
        {
            const char *status_text;
            const char *status_col;

            if (out_of_svc) {
                status_text = " Out of Service";
                status_col  = FG_RED;
            } else if (delayed) {
                status_text = " Delayed";
                status_col  = BOLD FG_AMB;
            } else if (w == 0) {
                status_text = " Boarding";
                status_col  = BOLD FG_GRN;
            } else if (w <= 2 && w >= 0) {
                status_text = " Arriving";
                status_col  = BOLD FG_GRN;
            } else {
                status_text = " On Time";
                status_col  = FG_GRN;
            }

            printf("  %s%-*s" RST "\n", status_col, W_STAT, status_text);
        }
    }

    /* ── Footer ──────────────────────────────────────────────────── */
    printf("\n");
    {
        const char *hint = "Press Ctrl+C to exit";
        int pad = (ROW_W - (int)strlen(hint)) / 2;
        printf(FG_DIM "%*s%s\n" RST, pad, "", hint);
    }

    fflush(stdout);
}

/* ── Entry point ─────────────────────────────────────────────────────── */
int main(int argc, char *argv[])
{
    const char *filename = "routes.txt";
    if (argc > 1)
        filename = argv[1];

    int loaded = load_routes(filename);
    if (loaded == 0) {
        fprintf(stderr, "No valid routes loaded from '%s'. Exiting.\n",
                filename);
        return EXIT_FAILURE;
    }

    printf("Loaded %d route(s) from '%s'. Starting board...\n",
           loaded, filename);
    sleep(1);

    while (1) {
        display_board();
        sleep(1);
    }

    return EXIT_SUCCESS;
}
