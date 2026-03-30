#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <termios.h>
#include <signal.h>
#include <sys/select.h>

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
#define FG_AMB  "\033[93m"
#define FG_GRN  "\033[92m"
#define FG_RED  "\033[91m"
#define FG_DIM  "\033[2;37m"
#define FG_CYN  "\033[96m"

/* ── Operational status codes ────────────────────────────────────────── */
#define ST_ON_TIME    "ON_TIME"
#define ST_DELAYED    "DELAYED"
#define ST_OUT_OF_SVC "OUT_OF_SERVICE"

/* ── Direction codes ─────────────────────────────────────────────────── */
#define DIR_BOTH  0
#define DIR_EAST  1
#define DIR_WEST  2

/* ── Board column widths ─────────────────────────────────────────────── */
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
    char          status[MAX_STATUS_LEN];
    int           direction;               /* DIR_BOTH / DIR_EAST / DIR_WEST */
    DepartureTime times[MAX_TIMES];
    int           num_times;
} Route;

static Route routes[MAX_ROUTES];
static int   num_routes = 0;

/* ── Terminal raw-mode helpers ───────────────────────────────────────── */
static struct termios orig_termios;

static void restore_terminal(void)
{
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_termios);
    printf("\033[?25h" RST "\n");   /* show cursor, reset colours */
    fflush(stdout);
}

static void handle_sigint(int sig)
{
    (void)sig;
    restore_terminal();
    exit(0);
}

static void enable_raw_mode(void)
{
    struct termios raw;
    tcgetattr(STDIN_FILENO, &orig_termios);
    atexit(restore_terminal);
    signal(SIGINT, handle_sigint);

    raw = orig_termios;
    raw.c_lflag &= ~(unsigned)(ICANON | ECHO);
    raw.c_cc[VMIN]  = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
}

/* ── Time helpers ────────────────────────────────────────────────────── */
static int current_minutes(void)
{
    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);
    return t->tm_hour * 60 + t->tm_min;
}

static int next_departure(const Route *route, int *out_h, int *out_m)
{
    *out_h = -1;  *out_m = -1;
    if (route->num_times == 0) return -1;

    int now = current_minutes(), min_wait = -1;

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
 * Format – one route per line:
 *   <number> <name> [STATUS] [DIRECTION] <HH:MM> [<HH:MM> ...]
 *
 * STATUS keywords   : DELAYED  OUT_OF_SERVICE
 * DIRECTION keywords: EAST  WEST   (omit = shown in both views)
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
        r->num_times  = 0;
        r->direction  = DIR_BOTH;
        strncpy(r->status, ST_ON_TIME, MAX_STATUS_LEN - 1);
        r->status[MAX_STATUS_LEN - 1] = '\0';

        char *token = strtok(line, " \t");
        if (!token) continue;
        strncpy(r->number, token, MAX_NUM_LEN - 1);
        r->number[MAX_NUM_LEN - 1] = '\0';

        token = strtok(NULL, " \t");
        if (!token) continue;
        strncpy(r->name, token, MAX_NAME_LEN - 1);
        r->name[MAX_NAME_LEN - 1] = '\0';

        while ((token = strtok(NULL, " \t\r\n")) != NULL) {
            int h, m;
            if (strcmp(token, "DELAYED") == 0) {
                strncpy(r->status, ST_DELAYED, MAX_STATUS_LEN - 1);
            } else if (strcmp(token, "OUT_OF_SERVICE") == 0) {
                strncpy(r->status, ST_OUT_OF_SVC, MAX_STATUS_LEN - 1);
            } else if (strcmp(token, "EAST") == 0) {
                r->direction = DIR_EAST;
            } else if (strcmp(token, "WEST") == 0) {
                r->direction = DIR_WEST;
            } else if (r->num_times < MAX_TIMES &&
                       sscanf(token, "%d:%d", &h, &m) == 2 &&
                       h >= 0 && h <= 23 && m >= 0 && m <= 59) {
                r->times[r->num_times].hour   = h;
                r->times[r->num_times].minute = m;
                r->num_times++;
            }
        }

        if (r->num_times > 0 || strcmp(r->status, ST_OUT_OF_SVC) == 0)
            num_routes++;
    }

    fclose(fp);
    return num_routes;
}

/* ── Board rendering ─────────────────────────────────────────────────── */

static void display_board(int current_dir)
{
    printf("\033[2J\033[H\033[?25l" BG_BLK);

    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);
    static const char *days[] = {
        "Sunday","Monday","Tuesday","Wednesday",
        "Thursday","Friday","Saturday"
    };

    /* Build a filtered list of routes matching the current direction */
    int visible[MAX_ROUTES], nvis = 0;
    for (int i = 0; i < num_routes; i++) {
        if (routes[i].direction == DIR_BOTH ||
            routes[i].direction == current_dir)
            visible[nvis++] = i;
    }

    /* Pre-compute departure info for visible routes */
    int wait[MAX_ROUTES], dep_h[MAX_ROUTES], dep_m[MAX_ROUTES];
    int order[MAX_ROUTES];

    for (int i = 0; i < nvis; i++) {
        int idx = visible[i];
        order[i] = i;
        if (strcmp(routes[idx].status, ST_OUT_OF_SVC) == 0) {
            wait[i] = 99999;
            dep_h[i] = dep_m[i] = -1;
        } else {
            wait[i] = next_departure(&routes[idx], &dep_h[i], &dep_m[i]);
            if (wait[i] < 0) wait[i] = 99999;
        }
    }

    /* Insertion sort ascending by wait (out-of-service to bottom) */
    for (int i = 1; i < nvis; i++) {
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
        const char *dir_label = (current_dir == DIR_EAST)
                                ? "  Eastbound >"
                                : "<  Westbound";
        char clk[32];
        snprintf(clk, sizeof(clk), "%s  %02d:%02d:%02d",
                 days[t->tm_wday], t->tm_hour, t->tm_min, t->tm_sec);

        int used = (int)strlen(label) + (int)strlen(dir_label) + (int)strlen(clk);
        int gap1 = (ROW_W - used) / 2;
        int gap2 = ROW_W - used - gap1;
        if (gap1 < 1) gap1 = 1;
        if (gap2 < 1) gap2 = 1;

        printf(BOLD FG_RED  "%s" RST
               "%*s"
               BOLD FG_CYN  "%s" RST
               "%*s"
               BOLD FG_AMB  "%s" RST "\n",
               label, gap1, "", dir_label, gap2, "", clk);
    }

    /* ── Column headers ──────────────────────────────────────────── */
    printf(FG_DIM "  %-*s  %-*s  %-*s  %-*s\n" RST,
           W_SCHED, "Scheduled",
           W_DEST,  "To",
           W_COUNT, "Arriving In",
           W_STAT,  "Status");

    /* ── Thick separator (double-line) ───────────────────────────── */
    {
        int k;
        printf(FG_DIM);
        for (k = 0; k < ROW_W; k++) printf("═");
        printf("\n" RST);
    }

    /* ── Data rows ───────────────────────────────────────────────── */
    for (int i = 0; i < nvis; i++) {
        int oi  = order[i];
        int idx = visible[oi];
        int w   = wait[oi];
        int dh  = dep_h[oi];
        int dm  = dep_m[oi];

        int out_of_svc = (strcmp(routes[idx].status, ST_OUT_OF_SVC) == 0);
        int delayed    = (strcmp(routes[idx].status, ST_DELAYED)    == 0);

        /* Scheduled time */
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

        /* Route badge + destination */
        {
            char badge[MAX_NUM_LEN + 4];
            snprintf(badge, sizeof(badge), " %s ", routes[idx].number);
            int blen       = (int)strlen(badge);
            int name_col_w = W_DEST - blen - 1;
            const char *badge_bg = out_of_svc ? "\033[2;41m" : BG_RED;
            const char *name_col = out_of_svc ? FG_DIM : FG_WHT;

            printf("  %s" FG_WHT "%s" RST
                   "%s %-*s" RST,
                   badge_bg, badge,
                   name_col, name_col_w > 0 ? name_col_w : 0,
                   routes[idx].name);
        }

        /* Arriving In countdown */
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

        /* Status */
        {
            const char *status_text, *status_col;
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

    /* ── Footer / key hints ──────────────────────────────────────── */
    printf("\n");
    printf(FG_DIM "  [x] Westbound   [c] Eastbound   [q] Quit\n" RST);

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

    printf("Loaded %d route(s). Starting board...\n", loaded);
    sleep(1);

    enable_raw_mode();

    int current_dir = DIR_EAST;   /* default: Eastbound */

    while (1) {
        display_board(current_dir);

        /* Wait up to 1 second for a keypress, then refresh */
        fd_set fds;
        struct timeval tv;
        tv.tv_sec  = 1;
        tv.tv_usec = 0;
        FD_ZERO(&fds);
        FD_SET(STDIN_FILENO, &fds);

        if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) > 0) {
            char ch = 0;
            if (read(STDIN_FILENO, &ch, 1) == 1) {
                if      (ch == 'x' || ch == 'X') current_dir = DIR_WEST;
                else if (ch == 'c' || ch == 'C') current_dir = DIR_EAST;
                else if (ch == 'q' || ch == 'Q') break;
            }
        }
    }

    return EXIT_SUCCESS;
}
