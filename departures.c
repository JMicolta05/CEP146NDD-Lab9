#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ── Limits ──────────────────────────────────────────────────────────── */
#define MAX_ROUTES   50
#define MAX_TIMES    100
#define MAX_NAME_LEN 64
#define MAX_NUM_LEN  16
#define LINE_BUF     4096

/* ── ANSI colour / style macros ──────────────────────────────────────────
   Kept separate from content strings so printf column widths only count
   printable characters.
   TTC brand palette:
     - TTC Red  →  bright red  (91)
     - Amber    →  bright yellow (93)   [used for live clock]
     - White    →  bright white (97)    [destination text]
     - Green    →  bright green (92)    [imminent arrivals]
     - Dim grey →  dim white (2;37)     [column headers / separators]  */
#define RST     "\033[0m"
#define BOLD    "\033[1m"
#define DIM     "\033[2m"
#define BLINK   "\033[5m"
#define BG_BLK  "\033[40m"
#define BG_RED  "\033[41m"
#define FG_WHT  "\033[97m"
#define FG_AMB  "\033[93m"   /* amber  – clock / scheduled times */
#define FG_GRN  "\033[92m"   /* green  – boarding / arriving     */
#define FG_RED  "\033[91m"   /* TTC red – branding               */
#define FG_DIM  "\033[2;37m" /* dim grey – headers / dots        */

/* ── Board column content widths (not counting the border ║ chars) ─────
 *
 *  Row visual:  ║ W_SCHED ║ W_DEST ║ W_COUNT ║
 *  Full width = 1 + W_SCHED + 1 + W_DEST + 1 + W_COUNT + 1 = 74
 */
#define W_SCHED  10
#define W_DEST   36
#define W_COUNT  24
#define W_INNER  (W_SCHED + W_DEST + W_COUNT + 2)  /* 72  */
#define W_FULL   (W_INNER + 2)                      /* 74  */

/* ── Data structures ─────────────────────────────────────────────────── */
typedef struct {
    int hour;
    int minute;
} DepartureTime;

typedef struct {
    char          number[MAX_NUM_LEN];
    char          name[MAX_NAME_LEN];
    DepartureTime times[MAX_TIMES];
    int           num_times;
} Route;

static Route routes[MAX_ROUTES];
static int   num_routes = 0;

/* ── Time helpers ────────────────────────────────────────────────────── */

/* Wall-clock minutes since midnight */
static int current_minutes(void)
{
    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);
    return t->tm_hour * 60 + t->tm_min;
}

/*
 * Finds the next scheduled departure for a route.
 * Writes the actual scheduled hour/minute into *out_h / *out_m.
 * Returns minutes until that departure (midnight-wrapping), or -1 if none.
 */
static int next_departure(const Route *route, int *out_h, int *out_m)
{
    if (route->num_times == 0) {
        *out_h = -1;  *out_m = -1;
        return -1;
    }

    int now      = current_minutes();
    int min_wait = -1;
    *out_h = -1;  *out_m = -1;

    for (int i = 0; i < route->num_times; i++) {
        int dep  = route->times[i].hour * 60 + route->times[i].minute;
        int wait = dep - now;
        if (wait < 0) wait += 24 * 60;   /* already passed → tomorrow */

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
 *   <route_number> <route_name> <HH:MM> [<HH:MM> ...]
 *
 * Lines beginning with '#' and blank lines are ignored.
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

        char *token = strtok(line, " \t");
        if (!token) continue;
        strncpy(r->number, token, MAX_NUM_LEN - 1);
        r->number[MAX_NUM_LEN - 1] = '\0';

        token = strtok(NULL, " \t");
        if (!token) continue;
        strncpy(r->name, token, MAX_NAME_LEN - 1);
        r->name[MAX_NAME_LEN - 1] = '\0';

        while ((token = strtok(NULL, " \t\r\n")) != NULL &&
               r->num_times < MAX_TIMES) {
            int h, m;
            if (sscanf(token, "%d:%d", &h, &m) == 2 &&
                h >= 0 && h <= 23 && m >= 0 && m <= 59) {
                r->times[r->num_times].hour   = h;
                r->times[r->num_times].minute = m;
                r->num_times++;
            }
        }

        if (r->num_times > 0)
            num_routes++;
    }

    fclose(fp);
    return num_routes;
}

/* ── Board rendering ─────────────────────────────────────────────────── */

/*
 * Horizontal rule with double-line box-drawing characters.
 * Spans all three columns.
 */
static void print_rule(const char *l, const char *m, const char *r,
                        const char *fill)
{
    int i;
    printf("%s", l);
    for (i = 0; i < W_SCHED; i++) printf("%s", fill);
    printf("%s", m);
    for (i = 0; i < W_DEST;  i++) printf("%s", fill);
    printf("%s", m);
    for (i = 0; i < W_COUNT; i++) printf("%s", fill);
    printf("%s\n", r);
}

/* Dotted row separator – mimics the style of real transit LCD boards */
static void print_dots(void)
{
    int i;
    printf(FG_DIM "║");
    for (i = 0; i < W_INNER; i++) printf(".");
    printf("║\n" RST);
}

/* Clears the screen and redraws the full TTC-style departures board */
static void display_board(void)
{
    /* Clear screen, cursor home, hide cursor, force black background */
    printf("\033[2J\033[H\033[?25l" BG_BLK);

    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);
    static const char *days[] = {
        "Sunday","Monday","Tuesday","Wednesday",
        "Thursday","Friday","Saturday"
    };

    /* ── Pre-compute departures and sort ascending by wait time ──── */
    int wait[MAX_ROUTES], dep_h[MAX_ROUTES], dep_m[MAX_ROUTES];
    int order[MAX_ROUTES];

    for (int i = 0; i < num_routes; i++) {
        order[i] = i;
        wait[i]  = next_departure(&routes[i], &dep_h[i], &dep_m[i]);
        if (wait[i] < 0) wait[i] = 99999;  /* no-service → bottom */
    }

    /* Insertion sort by wait */
    for (int i = 1; i < num_routes; i++) {
        int tmp = order[i], j = i - 1;
        while (j >= 0 && wait[order[j]] > wait[tmp]) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = tmp;
    }

    /* ── Top border ─────────────────────────────────────────────── */
    printf(FG_RED BOLD);
    print_rule("╔", "╦", "╗", "═");
    printf(RST);

    /* ── Header: "TTC | Departures" left  +  live clock right ───── */
    {
        /* The header spans the full inner width (W_INNER+2 content chars
           between the outer ║ borders).                              */
        const char *label  = "  TTC | Departures | Departs";
        char        clock[24];
        snprintf(clock, sizeof(clock), "%s  %02d:%02d:%02d  ",
                 days[t->tm_wday], t->tm_hour, t->tm_min, t->tm_sec);

        int llen = (int)strlen(label);
        int clen = (int)strlen(clock);
        int gap  = W_INNER - llen - clen;
        if (gap < 1) gap = 1;

        printf("║"
               BOLD FG_RED  "%s" RST
               BG_BLK "%*s"
               BOLD FG_AMB  "%s" RST
               "║\n",
               label, gap, "", clock);
    }

    /* ── Column header separator ─────────────────────────────────── */
    printf(FG_DIM);
    print_rule("╠", "╬", "╣", "═");
    printf(RST);

    /* Column headers – dim/muted, matching the reference image */
    printf("║" FG_DIM " %-*s" RST
           "║" FG_DIM " %-*s" RST
           "║" FG_DIM " %-*s" RST "║\n",
           W_SCHED - 1, "Scheduled",
           W_DEST  - 1, "To",
           W_COUNT - 1, "Arriving In");

    print_dots();

    /* ── Data rows ───────────────────────────────────────────────── */
    for (int i = 0; i < num_routes; i++) {
        int idx = order[i];
        int w   = wait[idx];
        int dh  = dep_h[idx];
        int dm  = dep_m[idx];

        /* ---- Scheduled time cell ---- */
        char sched[16];
        if (w >= 99999)
            snprintf(sched, sizeof(sched), "   --:--  ");
        else
            snprintf(sched, sizeof(sched), "   %02d:%02d  ", dh, dm);

        /* Time colour: green if very close, amber otherwise */
        const char *time_col = (w <= 2 && w >= 0) ? BOLD FG_GRN
                                                    : BOLD FG_WHT;

        printf("║%s%-*s" RST, time_col, W_SCHED, sched);

        /* ---- Destination cell: [RED BADGE route#] name ---- */
        {
            /* Badge text: " 501 "  (space + number + space) */
            char badge[MAX_NUM_LEN + 4];
            snprintf(badge, sizeof(badge), " %s ", routes[idx].number);
            int blen = (int)strlen(badge);

            /* Visual content of this cell = 1 + blen + 1 + name_padded
               = 1 + blen + (W_DEST - blen - 1)  = W_DEST  ✓          */
            int name_col_w = W_DEST - blen - 1;

            printf("║"
                   " "                          /* 1 leading space */
                   BG_RED FG_WHT "%s" RST       /* coloured badge  */
                   FG_WHT " %-*s" RST,          /* space + name    */
                   badge,
                   name_col_w > 0 ? name_col_w : 0,
                   routes[idx].name);
        }

        /* ---- Arriving-In countdown cell ---- */
        {
            char buf[32];
            const char *cnt_col;

            if (w >= 99999) {
                snprintf(buf, sizeof(buf), " No service");
                cnt_col = FG_DIM;
            } else if (w == 0) {
                snprintf(buf, sizeof(buf), " Boarding now");
                cnt_col = BOLD BLINK FG_GRN;
            } else if (w == 1) {
                snprintf(buf, sizeof(buf), " Arriving in 1 min");
                cnt_col = BOLD FG_GRN;
            } else {
                snprintf(buf, sizeof(buf), " Arriving in %d mins", w);
                cnt_col = (w <= 5) ? BOLD FG_GRN : FG_WHT;
            }

            printf("║%s%-*s" RST "║\n", cnt_col, W_COUNT, buf);
        }

        /* Dotted divider between rows (not after the last one) */
        if (i < num_routes - 1)
            print_dots();
    }

    /* ── Bottom border ───────────────────────────────────────────── */
    printf(FG_RED BOLD);
    print_rule("╚", "╩", "╝", "═");
    printf(RST);

    /* Footer hint */
    {
        const char *hint = "Press Ctrl+C to exit";
        int pad = (W_FULL - (int)strlen(hint)) / 2;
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

    /* Refresh every second – clock ticks live, countdown steps each minute */
    while (1) {
        display_board();
        sleep(1);
    }

    return EXIT_SUCCESS;
}
