#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_ROUTES      50
#define MAX_TIMES       100
#define MAX_NAME_LEN    64
#define MAX_NUM_LEN     16
#define LINE_BUF        4096

typedef struct {
    int hour;
    int minute;
} DepartureTime;

typedef struct {
    char         number[MAX_NUM_LEN];
    char         name[MAX_NAME_LEN];
    DepartureTime times[MAX_TIMES];
    int          num_times;
} Route;

static Route routes[MAX_ROUTES];
static int   num_routes = 0;

/* Returns current time as minutes elapsed since midnight */
static int current_minutes_since_midnight(void)
{
    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);
    return t->tm_hour * 60 + t->tm_min;
}

/*
 * Scans all scheduled departures for the given route and returns the
 * number of minutes until the next one.  Wraps around midnight so there
 * is always a "next" departure as long as at least one time is listed.
 * Returns -1 when the route has no times at all.
 */
static int minutes_until_next_departure(const Route *route)
{
    if (route->num_times == 0)
        return -1;

    int now     = current_minutes_since_midnight();
    int min_wait = -1;

    for (int i = 0; i < route->num_times; i++) {
        int dep = route->times[i].hour * 60 + route->times[i].minute;
        int wait = dep - now;

        /* If the departure has already passed today, treat it as tomorrow */
        if (wait < 0)
            wait += 24 * 60;

        if (min_wait == -1 || wait < min_wait)
            min_wait = wait;
    }

    return min_wait;
}

/*
 * Reads route data from a plain-text file.
 *
 * File format – one route per line:
 *   <route_number> <route_name> <HH:MM> [<HH:MM> ...]
 *
 * Lines beginning with '#' and blank lines are ignored.
 * Example:
 *   501 Queen   08:00 08:15 08:30 08:45
 *   502 Spadina 08:05 08:25 08:45 09:05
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

        /* Skip blank lines and comment lines */
        if (line[0] == '\n' || line[0] == '\r' ||
            line[0] == '#'  || line[0] == '\0')
            continue;

        Route *r  = &routes[num_routes];
        r->num_times = 0;

        /* First token: route number */
        char *token = strtok(line, " \t");
        if (!token) continue;
        strncpy(r->number, token, MAX_NUM_LEN - 1);
        r->number[MAX_NUM_LEN - 1] = '\0';

        /* Second token: route name */
        token = strtok(NULL, " \t");
        if (!token) continue;
        strncpy(r->name, token, MAX_NAME_LEN - 1);
        r->name[MAX_NAME_LEN - 1] = '\0';

        /* Remaining tokens: departure times in HH:MM format */
        while ((token = strtok(NULL, " \t\r\n")) != NULL &&
               r->num_times < MAX_TIMES) {
            int h, m;
            if (sscanf(token, "%d:%d", &h, &m) == 2 &&
                h >= 0 && h <= 23 &&
                m >= 0 && m <= 59) {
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

/* Clears the terminal and redraws the full departures board */
static void display_board(void)
{
    /* ANSI: clear screen, move cursor home */
    printf("\033[2J\033[H");

    /* ---- Header ---- */
    printf("============================================\n");
    printf("      TRANSIT TERMINAL DEPARTURES BOARD    \n");
    printf("============================================\n");

    time_t    now = time(NULL);
    struct tm *t  = localtime(&now);
    printf("  Current Time : %02d:%02d:%02d\n",
           t->tm_hour, t->tm_min, t->tm_sec);
    printf("--------------------------------------------\n\n");

    /* ---- One row per route ---- */
    for (int i = 0; i < num_routes; i++) {
        int wait = minutes_until_next_departure(&routes[i]);

        printf("  %s %s", routes[i].number, routes[i].name);

        if (wait < 0) {
            printf(" - No service scheduled\n");
        } else if (wait == 0) {
            printf(" - Arriving NOW\n");
        } else if (wait == 1) {
            printf(" - Arriving in 1 min\n");
        } else {
            printf(" - Arriving in %d mins\n", wait);
        }
    }

    printf("\n--------------------------------------------\n");
    printf("  Press Ctrl+C to exit\n");
    fflush(stdout);
}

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

    /* Refresh every second so the clock stays live;
       the countdown itself is in whole minutes so it steps
       naturally when the wall-clock minute changes.          */
    while (1) {
        display_board();
        sleep(1);
    }

    return EXIT_SUCCESS;
}
