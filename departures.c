#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ── Limits ────────────────────────────────────────────────────────────── */
#define MAX_ROUTES      50
#define MAX_TIMES       100
#define MAX_NAME_LEN    64
#define MAX_NUM_LEN     16
#define LINE_BUF        4096

/* ── ANSI colour / style macros ─────────────────────────────────────────
   All colour sequences are kept separate from content strings so that
   printf column-width formatting (%-Ns) counts only printable chars.   */
#define RST         "\033[0m"
#define BOLD        "\033[1m"
#define BLINK       "\033[5m"
#define BG_BLACK    "\033[40m"
#define BG_DKBLUE   "\033[48;5;17m"
#define FG_CYAN     "\033[96m"
#define FG_YELLOW   "\033[93m"
#define FG_WHITE    "\033[97m"
#define FG_GREEN    "\033[92m"
#define FG_DIM      "\033[2;37m"
#define FG_RED      "\033[91m"

/* ── Board layout constants (content widths, not counting border chars) ─ */
#define W_ROUTE   8
#define W_DEST   22
#define W_DEP    11
#define W_STAT   15
/* Full row width: outer ║ + content cols + 3 inner ║ + outer ║ = 63     */

/* ── Data structures ────────────────────────────────────────────────────  */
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

/* ── Time helpers ───────────────────────────────────────────────────────  */

/* Returns current wall-clock time as minutes since midnight */
static int current_minutes_since_midnight(void)
{
    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);
    return t->tm_hour * 60 + t->tm_min;
}

/*
 * Scans every scheduled departure for a route and returns the number of
 * minutes until the nearest upcoming one.  Wraps around midnight so there
 * is always a valid result as long as at least one time is defined.
 * Returns -1 if the route has no times.
 */
static int minutes_until_next_departure(const Route *route)
{
    if (route->num_times == 0)
        return -1;

    int now      = current_minutes_since_midnight();
    int min_wait = -1;

    for (int i = 0; i < route->num_times; i++) {
        int dep  = route->times[i].hour * 60 + route->times[i].minute;
        int wait = dep - now;

        /* Departure already passed today → treat as tomorrow */
        if (wait < 0)
            wait += 24 * 60;

        if (min_wait == -1 || wait < min_wait)
            min_wait = wait;
    }

    return min_wait;
}

/* ── File loader ────────────────────────────────────────────────────────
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
        fprintf(stderr, "Error: cannot open routes file '%s'\n", filename);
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

/* ── Board rendering ────────────────────────────────────────────────────  */

/* Prints a horizontal rule using double-line box-drawing characters.
 * left/mid/right are the junction glyphs; fill is the horizontal bar. */
static void print_rule(const char *left, const char *mid,
                        const char *right, const char *fill)
{
    int i;
    printf("%s", left);
    for (i = 0; i < W_ROUTE; i++) printf("%s", fill);
    printf("%s", mid);
    for (i = 0; i < W_DEST;  i++) printf("%s", fill);
    printf("%s", mid);
    for (i = 0; i < W_DEP;   i++) printf("%s", fill);
    printf("%s", mid);
    for (i = 0; i < W_STAT;  i++) printf("%s", fill);
    printf("%s\n", right);
}

/* Prints one blank row the full width of the board (used for padding) */
static void print_blank_row(void)
{
    printf("║");
    printf("%-*s", W_ROUTE, "");
    printf("║");
    printf("%-*s", W_DEST,  "");
    printf("║");
    printf("%-*s", W_DEP,   "");
    printf("║");
    printf("%-*s", W_STAT,  "");
    printf("║\n");
}

/* Clears the screen and redraws the full departures board */
static void display_board(void)
{
    /* Clear screen, move cursor to top-left, hide cursor */
    printf("\033[2J\033[H\033[?25l");

    time_t    now  = time(NULL);
    struct tm *t   = localtime(&now);
    static const char *days[] = {
        "Sunday","Monday","Tuesday","Wednesday",
        "Thursday","Friday","Saturday"
    };

    /* ── Title banner ───────────────────────────────────────────────── */
    printf(BOLD FG_CYAN);
    print_rule("╔", "╦", "╗", "═");

    /* Centred title: inner width = W_ROUTE+W_DEST+W_DEP+W_STAT + 3 = 59 */
    {
        const char *title = "METRO TRANSIT  -  DEPARTURES BOARD";
        int tlen  = (int)strlen(title);
        int inner = W_ROUTE + W_DEST + W_DEP + W_STAT + 3;
        int pad_l = (inner - tlen) / 2;
        int pad_r = inner - tlen - pad_l;
        printf("║" BOLD FG_YELLOW "%*s%s%*s" RST BOLD FG_CYAN "║\n",
               pad_l, "", title, pad_r, "");
    }

    /* Date / time row */
    {
        char dt[48];
        snprintf(dt, sizeof(dt), "%s   %02d:%02d:%02d",
                 days[t->tm_wday], t->tm_hour, t->tm_min, t->tm_sec);
        int dlen  = (int)strlen(dt);
        int inner = W_ROUTE + W_DEST + W_DEP + W_STAT + 3;
        int pad_l = (inner - dlen) / 2;
        int pad_r = inner - dlen - pad_l;
        printf("║" FG_WHITE "%*s%s%*s" RST BOLD FG_CYAN "║\n",
               pad_l, "", dt, pad_r, "");
    }

    /* ── Column headers ─────────────────────────────────────────────── */
    print_rule("╠", "╦", "╣", "═");

    printf("║" BOLD FG_YELLOW " %-*s" RST BOLD FG_CYAN
           "║" BOLD FG_YELLOW " %-*s" RST BOLD FG_CYAN
           "║" BOLD FG_YELLOW " %-*s" RST BOLD FG_CYAN
           "║" BOLD FG_YELLOW " %-*s" RST BOLD FG_CYAN "║\n",
           W_ROUTE - 1, "ROUTE",
           W_DEST  - 1, "DESTINATION",
           W_DEP   - 1, "DEPARTS",
           W_STAT  - 1, "STATUS");

    print_rule("╠", "╬", "╣", "═");
    printf(RST);

    /* ── Data rows ──────────────────────────────────────────────────── */
    if (num_routes == 0) {
        print_blank_row();
        printf("║" FG_RED "  No routes loaded." RST
               "%*s║\n", W_ROUTE + W_DEST + W_DEP + W_STAT - 17, "");
        print_blank_row();
    }

    for (int i = 0; i < num_routes; i++) {
        int wait = minutes_until_next_departure(&routes[i]);

        /* Choose colour and status text based on wait time */
        const char *row_col, *status;
        char dep_str[32];

        if (wait < 0) {
            row_col  = FG_DIM;
            snprintf(dep_str, sizeof(dep_str), "  --");
            status   = "  NO SERVICE   ";
        } else if (wait == 0) {
            row_col  = BOLD BLINK FG_GREEN;
            snprintf(dep_str, sizeof(dep_str), "  NOW");
            status   = "  BOARDING     ";
        } else if (wait == 1) {
            row_col  = BOLD FG_GREEN;
            snprintf(dep_str, sizeof(dep_str), "  1 min");
            status   = "  ARRIVING     ";
        } else if (wait <= 5) {
            row_col  = BOLD FG_YELLOW;
            snprintf(dep_str, sizeof(dep_str), "  %d mins", wait);
            status   = "  ON TIME      ";
        } else {
            row_col  = FG_WHITE;
            snprintf(dep_str, sizeof(dep_str), "  %d mins", wait);
            status   = "  ON TIME      ";
        }

        /* Route number cell */
        printf("║%s %-*s" RST, row_col, W_ROUTE - 1, routes[i].number);
        /* Destination cell */
        printf("║%s %-*s" RST, row_col, W_DEST  - 1, routes[i].name);
        /* Departs cell */
        printf("║%s%-*s"  RST, row_col, W_DEP,        dep_str);
        /* Status cell */
        printf("║%s%-*s"  RST, row_col, W_STAT,        status);
        printf("║\n");

        /* Light divider between rows (not after the last one) */
        if (i < num_routes - 1) {
            printf(FG_DIM);
            print_rule("╟", "╫", "╢", "─");
            printf(RST);
        }
    }

    /* ── Footer ─────────────────────────────────────────────────────── */
    printf(BOLD FG_CYAN);
    print_rule("╚", "╩", "╝", "═");
    printf(RST);

    {
        const char *footer = "Press Ctrl+C to exit";
        int flen  = (int)strlen(footer);
        int inner = W_ROUTE + W_DEST + W_DEP + W_STAT + 3 + 2;
        int pad   = (inner - flen) / 2;
        printf(FG_DIM "%*s%s\n" RST, pad, "", footer);
    }

    fflush(stdout);
}

/* ── Entry point ────────────────────────────────────────────────────────  */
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

    /* Refresh every second – the live clock ticks and the minute countdown
       steps naturally when the wall-clock minute turns over.             */
    while (1) {
        display_board();
        sleep(1);
    }

    return EXIT_SUCCESS;
}
