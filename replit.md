# CEP146NDD-Lab9 — Transit Terminal Departures Board

## Project Overview
A real-time transit departure board simulation written in C.  
Reads route schedules from a plain-text file and displays a live countdown
to each route's next arrival, refreshing once per second.

## Files

| File | Purpose |
|------|---------|
| `departures.c` | Main source — data structures, time calculations, display loop |
| `routes.txt` | Route schedule data file (editable) |
| `Makefile` | Build rules for gcc |

## Building

```bash
make          # compiles departures.c → ./departures
make clean    # removes the compiled binary
make run      # builds and runs with routes.txt
```

Requires only `gcc` and standard C99 libraries (`time.h`, `unistd.h`).
Compatible with any Linux system that has gcc installed, including Matrix.

## Running

```bash
./departures              # uses routes.txt by default
./departures myfile.txt   # use a custom routes file
```

## Routes File Format

One route per line:
```
<route_number> <route_name> <HH:MM> [<HH:MM> ...]
```

- Lines beginning with `#` are comments and are ignored.
- Times are in 24-hour `HH:MM` format.
- A route must have at least one time or it is skipped.

Example:
```
501 Queen   08:00 08:15 08:30 08:45
502 Spadina 08:05 08:25 08:45 09:05
```

## Key Design Decisions

- **`LINE_BUF = 4096`** — accommodates routes with many scheduled times.
- **`MAX_ROUTES = 50`, `MAX_TIMES = 100`** — fixed-size arrays, no dynamic allocation.
- **Midnight wrap-around** — if all departures have passed for the day, the wait
  is computed as `departure + 24*60 - now`, so the "next" departure is always shown.
- **1-second refresh** — `sleep(1)` in the main loop keeps the clock live while the
  minute-resolution countdown steps naturally at each wall-clock minute change.
