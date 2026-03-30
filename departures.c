#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ── Limits ────────────────────────────────────────────────────────────── */
#define MAX_ROUTES   50
#define MAX_TIMES    100
#define MAX_NAME_LEN 64
#define MAX_NUM_LEN  16
#define LINE_BUF     4096

/* ── ANSI colour / style macros ─────────────────────────────────────────
   Kept separate from content so printf column-widths count only printable
   characters.                                                             */
#define RST      "\033[0m"
#define BOLD     "\033[1m"
#define DIM      "\033[2m"
#define BLINK    "\033[5m"
#define BG_BLK   "\033[40m"
#define FG_WHT   "\033[97m"
#define FG_YLW   "\033[93m"
#define FG_GRN   "\033[92m"
#define FG_CYN   "\033[96m"
#define FG_RED   "\033[91m"
#define FG_DIM   "\033[2;37m"

/* ── Board column widths (content chars, not counting border glyphs) ────
 *
 *  Full row:  ║ W_TIME ║ W_DEST ║ W_STAT ║  = 1+12+1+36+1+15+1 = 67 chars
 */
#define W_TIME  12
#define W_DEST  36
#define W_STAT  22
#define W_INNER (W_TIME + W_DEST + W_STAT + 2)   /* 65 – separators only */
#define W_FULL  (W_INNER + 2)                     /* 67 – outer borders  */

/* ── Data structures ──────────────────────────────────────────────────── */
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

/* ── Time helpers ─────────────────────────────────────────────────────── */

/* Wall-clock minutes since midnight */
static int current_minutes(void)
{
    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);
    return t->tm_hour * 60 + t->tm_min;
}

/*
 * Finds the next scheduled departure for a route.
 *
 * Writes the actual departure hour and minute into *out_h / *out_m.
 * Returns the number of minutes until that departure (wraps midnight),
 * or -1 if the route has no times defined.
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

        /* Already passed today → treat as tomorrow */
        if (wait < 0)
            wait += 24 * 60;

        if (min_wait == -1 || wait < min_wait) {
            min_wait = wait;
            *out_h   = route->times[i].hour;
            *out_m   = route->times[i].minute;
        }
    }

    return min_wait;
}

/* ── File loader ──────────────────────────────────────────────────────────
 *
 * Format – one route per line:
 *   <route_number> <route_name> <HH:MM> [<HH:MM> ...]
 *
 * '#' lines and blank lines are ignored.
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

/* ── Board rendering ──────────────────────────────────────────────────── */

/* Solid horizontal rule (double-line box-drawing) */
static void print_rule(const char *l, const char *m, const char *r,
                        const char *fill)
{
    int i;
    printf("%s", l);
    for (i = 0; i < W_TIME; i++) printf("%s", fill);
    printf("%s", m);
    for (i = 0; i < W_DEST; i++) printf("%s", fill);
    printf("%s", m);
    for (i = 0; i < W_STAT; i++) printf("%s", fill);
    printf("%s\n", r);
}

/* Dotted separator row – matches the style in real departure boards */
static void print_dots(void)
{
    int i;
    printf(FG_DIM "║");
    for (i = 0; i < W_INNER + 2; i++) printf(".");
    printf("║\n" RST);
}

/* Full-width centred text inside the outer border */
static void print_centred(const char *colour, const char *text)
{
    int len   = (int)strlen(text);
    int pad_l = (W_INNER - len) / 2;
    int pad_r =  W_INNER - len - pad_l;
    printf("║%s%*s%s%*s" RST "║\n", colour, pad_l, "", text, pad_r, "");
}

/* Clears the screen and redraws the full departures board */
static void display_board(void)
{
    /* Clear screen, cursor home, hide cursor, set black background */
    printf("\033[2J\033[H\033[?25l" BG_BLK);

    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);

    /* Pre-compute next departure info for every route and build a
       sorted display order (ascending by wait, no-service last).      */
    int wait[MAX_ROUTES], dep_h[MAX_ROUTES], dep_m[MAX_ROUTES];
    int order[MAX_ROUTES];

    for (int i = 0; i < num_routes; i++) {
        order[i] = i;
        wait[i]  = next_departure(&routes[i], &dep_h[i], &dep_m[i]);
        if (wait[i] < 0)
            wait[i] = 99999;   /* push "no service" entries to the bottom */
    }

    /* Insertion sort order[] ascending by wait[] */
    for (int i = 1; i < num_routes; i++) {
        int tmp = order[i];
        int j   = i - 1;
        while (j >= 0 && wait[order[j]] > wait[tmp]) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = tmp;
    }

    /* ── Header ──────────────────────────────────────────────────── */
    printf(BOLD FG_CYN);
    print_rule("╔", "╦", "╗", "═");
    printf(RST);

    /* "Departures | Departs" on left, HH:MM:SS clock on right */
    {
        const char *label = "  Departures | Departs";
        char clock[16];
        snprintf(clock, sizeof(clock), "%02d:%02d:%02d  ",
                 t->tm_hour, t->tm_min, t->tm_sec);
        int gap = W_INNER - (int)strlen(label) - (int)strlen(clock);
        if (gap < 1) gap = 1;
        printf("║" BOLD FG_WHT "%s" RST
                 "%*s"
               BOLD FG_YLW "%s" RST
               BOLD FG_CYN "║\n" RST,
               label, gap, "", clock);
    }

    /* ── Column headers ──────────────────────────────────────────── */
    printf(FG_DIM);
    print_rule("╠", "╬", "╣", "═");
    printf(RST);

    printf("║" BOLD FG_WHT " %-*s" RST
           "║" BOLD FG_WHT " %-*s" RST
           "║" BOLD FG_WHT " %-*s" RST
           "║\n",
           W_TIME - 1, "Scheduled",
           W_DEST - 1, "To",
           W_STAT - 1, "Status");

    print_dots();

    /* ── Data rows ───────────────────────────────────────────────── */
    if (num_routes == 0) {
        print_centred(FG_RED, "  No routes loaded.  ");
    }

    for (int i = 0; i < num_routes; i++) {
        int idx = order[i];
        int w   = wait[idx];
        int dh  = dep_h[idx];
        int dm  = dep_m[idx];

        /* Build the time string and destination string */
        char time_str[16], dest_str[128];

        if (w >= 99999) {
            snprintf(time_str, sizeof(time_str), "  --:--");
        } else {
            snprintf(time_str, sizeof(time_str), "  %02d:%02d", dh, dm);
        }

        snprintf(dest_str, sizeof(dest_str), " %s  %s",
                 routes[idx].number, routes[idx].name);

        /* Pick row colour and status label by proximity */
        const char *time_col, *dest_col, *stat_col, *status;

        /* status_buf holds the countdown string built per-row */
        char status_buf[32];

        if (w >= 99999) {
            time_col = FG_DIM;
            dest_col = FG_DIM;
            stat_col = FG_DIM;
            snprintf(status_buf, sizeof(status_buf), " No service");
            status = status_buf;
        } else if (w == 0) {
            time_col = BOLD BLINK FG_GRN;
            dest_col = BOLD FG_WHT;
            stat_col = BOLD FG_GRN;
            snprintf(status_buf, sizeof(status_buf), " Boarding now");
            status = status_buf;
        } else if (w == 1) {
            time_col = BOLD FG_GRN;
            dest_col = BOLD FG_WHT;
            stat_col = BOLD FG_GRN;
            snprintf(status_buf, sizeof(status_buf), " Arriving in 1 min");
            status = status_buf;
        } else if (w <= 5) {
            time_col = BOLD FG_YLW;
            dest_col = FG_WHT;
            stat_col = FG_YLW;
            snprintf(status_buf, sizeof(status_buf), " Arriving in %d mins", w);
            status = status_buf;
        } else {
            time_col = BOLD FG_WHT;
            dest_col = FG_WHT;
            stat_col = FG_DIM;
            snprintf(status_buf, sizeof(status_buf), " Arriving in %d mins", w);
            status = status_buf;
        }

        /* Time cell */
        printf("║%s%-*s" RST, time_col, W_TIME, time_str);
        /* Destination cell */
        printf("║%s%-*s" RST, dest_col, W_DEST, dest_str);
        /* Status cell */
        printf("║%s%-*s" RST, stat_col, W_STAT, status);
        printf("║\n");

        /* Dotted divider between rows (not after the last one) */
        if (i < num_routes - 1)
            print_dots();
    }

    /* ── Footer ──────────────────────────────────────────────────── */
    printf(BOLD FG_CYN);
    print_rule("╚", "╩", "╝", "═");
    printf(RST);

    {
        const char *hint = "Press Ctrl+C to exit";
        int pad = (W_FULL - (int)strlen(hint)) / 2;
        printf(FG_DIM "%*s%s\n" RST, pad, "", hint);
    }

    fflush(stdout);
}

/* ── Entry point ──────────────────────────────────────────────────────── */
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

    /* Refresh every second so the clock stays live */
    while (1) {
        display_board();
        sleep(1);
    }

    return EXIT_SUCCESS;
}
