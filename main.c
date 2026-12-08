/*
 * Grand Theft Cart - a tiny GTA-style open world game in C99.
 * Top-down city, drivable cars, pedestrians, police and a wanted level.
 * Pure terminal: ANSI escape codes, no external libraries.
 *
 * Build:  make
 * Run:    ./gtac
 */

#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* Constants                                                           */
/* ------------------------------------------------------------------ */

#define WORLD_W 160
#define WORLD_H 120

#define VIEW_W 96
#define VIEW_H 30

#define MAX_CARS  64
#define MAX_PEDS  96
#define MAX_POLICE 8
#define MAX_MONEY 48

#define TICK_MS 55

/* Tiles */
#define T_ROAD     '.'
#define T_SIDEWALK ':'
#define T_BUILDING '#'
#define T_GRASS    ','
#define T_WATER    '~'

/* ANSI 256-colors */
#define C_ROAD     236
#define C_SIDEWALK 244
#define C_BUILDING 239
#define C_GRASS    22
#define C_WATER    21
#define C_PED      208
#define C_CAR      39
#define C_SPORTS   196
#define C_POLICE   15
#define C_PLAYER   46
#define C_MONEY    220

/* ------------------------------------------------------------------ */
/* Types                                                               */
/* ------------------------------------------------------------------ */

typedef struct {
    int x, y;
    int dx, dy;
    int active;
    int kind;    /* cars: 0 sedan, 1 sports, 2 police */
    int speed;   /* ticks between steps */
    int phase;   /* internal step counter */
    int timer;
} Ent;

/* ------------------------------------------------------------------ */
/* Globals                                                             */
/* ------------------------------------------------------------------ */

static char map[WORLD_H][WORLD_W];

static Ent cars[MAX_CARS];
static Ent peds[MAX_PEDS];
static Ent police[MAX_POLICE];
static Ent cash[MAX_MONEY];

static int px, py;          /* player position (on foot) */
static int pdx = 1, pdy = 0;/* player facing */
static int in_car = -1;     /* index in cars[] while driving, else -1 */

static int money = 500;
static int health = 100;
static int wanted = 0;
static int crime_timer = 0;
static int tick = 0;
static int quit = 0;

static struct termios orig_term;
static int raw_enabled = 0;

/* ------------------------------------------------------------------ */
/* Terminal                                                            */
/* ------------------------------------------------------------------ */

static void restore_term(void)
{
    if (raw_enabled) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_term);
        raw_enabled = 0;
    }
    printf("\x1b[0m\x1b[?25h\n");
    fflush(stdout);
}

static void setup_term(void)
{
    struct termios raw;

    if (tcgetattr(STDIN_FILENO, &orig_term) == 0) {
        raw = orig_term;
        raw.c_lflag &= ~(ECHO | ICANON);
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
        raw_enabled = 1;
    }
    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);

    atexit(restore_term);
    printf("\x1b[2J\x1b[?25l");
    fflush(stdout);
}

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static int read_key(void)
{
    unsigned char c;
    ssize_t n = read(STDIN_FILENO, &c, 1);
    if (n == 1)
        return (int)c;
    return -1;
}

/* ------------------------------------------------------------------ */
/* World generation                                                    */
/* ------------------------------------------------------------------ */

static int in_world(int x, int y)
{
    return x >= 0 && x < WORLD_W && y >= 0 && y < WORLD_H;
}

static int walkable(int x, int y)
{
    if (!in_world(x, y))
        return 0;
    return map[y][x] == T_ROAD || map[y][x] == T_SIDEWALK || map[y][x] == T_GRASS;
}

static int drivable(int x, int y)
{
    if (!in_world(x, y))
        return 0;
    return map[y][x] != T_BUILDING && map[y][x] != T_WATER;
}

static void gen_map(unsigned seed)
{
    int x, y, i;

    srand(seed);

    for (y = 0; y < WORLD_H; y++)
        for (x = 0; x < WORLD_W; x++)
            map[y][x] = T_BUILDING;

    /* Road grid: verticals and horizontals, 2 tiles wide. */
    for (x = 6; x < WORLD_W; x += 22)
        for (y = 0; y < WORLD_H; y++) {
            map[y][x] = T_ROAD;
            if (x + 1 < WORLD_W)
                map[y][x + 1] = T_ROAD;
        }
    for (y = 5; y < WORLD_H; y += 18)
        for (x = 0; x < WORLD_W; x++) {
            map[y][x] = T_ROAD;
            if (y + 1 < WORLD_H)
                map[y + 1][x] = T_ROAD;
        }

    /* Sidewalks: building tiles touching a road. */
    for (y = 0; y < WORLD_H; y++)
        for (x = 0; x < WORLD_W; x++) {
            if (map[y][x] != T_BUILDING)
                continue;
            if ((in_world(x - 1, y) && map[y][x - 1] == T_ROAD) ||
                (in_world(x + 1, y) && map[y][x + 1] == T_ROAD) ||
                (in_world(x, y - 1) && map[y - 1][x] == T_ROAD) ||
                (in_world(x, y + 1) && map[y + 1][x] == T_ROAD))
                map[y][x] = T_SIDEWALK;
        }

    /* Parks. */
    for (i = 0; i < 14; i++) {
        int bx = 2 + rand() % (WORLD_W - 10);
        int by = 2 + rand() % (WORLD_H - 8);
        int w = 3 + rand() % 5;
        int h = 2 + rand() % 4;
        int dx, dy;
        for (dy = 0; dy < h; dy++)
            for (dx = 0; dx < w; dx++)
                if (in_world(bx + dx, by + dy) && map[by + dy][bx + dx] == T_BUILDING)
                    map[by + dy][bx + dx] = T_GRASS;
    }

    /* A lake. */
    {
        int cx = 30 + rand() % (WORLD_W - 60);
        int cy = 20 + rand() % (WORLD_H - 40);
        int rx = 6 + rand() % 5;
        int ry = 4 + rand() % 3;
        for (y = cy - ry; y <= cy + ry; y++)
            for (x = cx - rx; x <= cx + rx; x++)
                if (in_world(x, y)) {
                    int ddx = (x - cx) * (x - cx);
                    int ddy = (y - cy) * (y - cy);
                    if (ddx * ry * ry + ddy * rx * rx <= rx * rx * ry * ry)
                        map[y][x] = T_WATER;
                }
    }
}

/* ------------------------------------------------------------------ */
/* Entities                                                            */
/* ------------------------------------------------------------------ */

static int find_road_near(int cx, int cy, int min_r, int max_r, int *ox, int *oy)
{
    int tries;
    for (tries = 0; tries < 400; tries++) {
        int x = cx + (rand() % (2 * max_r + 1)) - max_r;
        int y = cy + (rand() % (2 * max_r + 1)) - max_r;
        int d = abs(x - cx) + abs(y - cy);
        if (d >= min_r && d <= max_r && in_world(x, y) && map[y][x] == T_ROAD) {
            *ox = x;
            *oy = y;
            return 1;
        }
    }
    return 0;
}

static int find_walk_near(int cx, int cy, int min_r, int max_r, int *ox, int *oy)
{
    int tries;
    for (tries = 0; tries < 400; tries++) {
        int x = cx + (rand() % (2 * max_r + 1)) - max_r;
        int y = cy + (rand() % (2 * max_r + 1)) - max_r;
        int d = abs(x - cx) + abs(y - cy);
        if (d >= min_r && d <= max_r && walkable(x, y)) {
            *ox = x;
            *oy = y;
            return 1;
        }
    }
    return 0;
}

static void spawn_car(int x, int y, int kind)
{
    int i;
    for (i = 0; i < MAX_CARS; i++) {
        if (!cars[i].active) {
            cars[i].x = x;
            cars[i].y = y;
            cars[i].dx = (rand() % 2) ? 1 : -1;
            cars[i].dy = 0;
            if (rand() % 2) {
                cars[i].dx = 0;
                cars[i].dy = (rand() % 2) ? 1 : -1;
            }
            cars[i].kind = kind;
            cars[i].speed = (kind == 1) ? 1 : 2;
            cars[i].phase = 0;
            cars[i].active = 1;
            return;
        }
    }
}

static void spawn_ped(int x, int y)
{
    int i;
    for (i = 0; i < MAX_PEDS; i++) {
        if (!peds[i].active) {
            peds[i].x = x;
            peds[i].y = y;
            peds[i].dx = (rand() % 3) - 1;
            peds[i].dy = peds[i].dx ? 0 : (rand() % 2 ? 1 : -1);
            peds[i].speed = 3;
            peds[i].phase = 0;
            peds[i].timer = 0;
            peds[i].active = 1;
            return;
        }
    }
}

static void spawn_police(int x, int y)
{
    int i;
    for (i = 0; i < MAX_POLICE; i++) {
        if (!police[i].active) {
            police[i].x = x;
            police[i].y = y;
            police[i].dx = 0;
            police[i].dy = 0;
            police[i].speed = 1;
            police[i].phase = 0;
            police[i].active = 1;
            return;
        }
    }
}

static void spawn_cash(int x, int y)
{
    int i;
    for (i = 0; i < MAX_MONEY; i++) {
        if (!cash[i].active) {
            cash[i].x = x;
            cash[i].y = y;
            cash[i].active = 1;
            return;
        }
    }
}

static void populate(void)
{
    int i, x, y;

    for (i = 0; i < 36; i++)
        if (find_road_near(WORLD_W / 2, WORLD_H / 2, 0, WORLD_W, &x, &y))
            spawn_car(x, y, rand() % 3 == 1);

    for (i = 0; i < 70; i++)
        if (find_walk_near(WORLD_W / 2, WORLD_H / 2, 0, WORLD_W, &x, &y))
            spawn_ped(x, y);

    for (i = 0; i < 40; i++)
        if (find_walk_near(WORLD_W / 2, WORLD_H / 2, 0, WORLD_W, &x, &y))
            spawn_cash(x, y);
}

static void try_respawn_around_player(void)
{
    int x, y;

    if (tick % 6 == 0) {
        int live = 0, i;
        for (i = 0; i < MAX_PEDS; i++)
            if (peds[i].active)
                live++;
        if (live < 55 && find_walk_near(px, py, 18, 30, &x, &y))
            spawn_ped(x, y);
    }
    if (tick % 11 == 0) {
        int live = 0, i;
        for (i = 0; i < MAX_CARS; i++)
            if (cars[i].active)
                live++;
        if (live < 28 && find_road_near(px, py, 18, 30, &x, &y))
            spawn_car(x, y, rand() % 3 == 1);
    }
}

/* ------------------------------------------------------------------ */
/* Player                                                              */
/* ------------------------------------------------------------------ */

static void collect_cash_at(int x, int y)
{
    int i;
    for (i = 0; i < MAX_MONEY; i++)
        if (cash[i].active && cash[i].x == x && cash[i].y == y) {
            cash[i].active = 0;
            money += 100 + rand() % 200;
        }
}

static void crime(int stars)
{
    wanted += stars;
    if (wanted > 5)
        wanted = 5;
    crime_timer = 0;
}

static void respawn(void)
{
    int x, y;

    in_car = -1;
    health = 100;
    wanted = 0;
    if (find_walk_near(WORLD_W / 2, WORLD_H / 2, 0, 40, &x, &y)) {
        px = x;
        py = y;
    }
}

static void player_step(int key)
{
    int nx, ny;

    /* Direction */
    if (key == 'w' || key == 'W') { pdx = 0; pdy = -1; }
    if (key == 's' || key == 'S') { pdx = 0; pdy = 1; }
    if (key == 'a' || key == 'A') { pdx = -1; pdy = 0; }
    if (key == 'd' || key == 'D') { pdx = 1; pdy = 0; }

    if (in_car >= 0) {
        Ent *c = &cars[in_car];

        if (key == 'w' || key == 'W') { c->dx = 0; c->dy = -1; }
        if (key == 's' || key == 'S') { c->dx = 0; c->dy = 1; }
        if (key == 'a' || key == 'A') { c->dx = -1; c->dy = 0; }
        if (key == 'd' || key == 'D') { c->dx = 1; c->dy = 0; }

        nx = c->x + c->dx;
        ny = c->y + c->dy;
        if (drivable(nx, ny)) {
            c->x = nx;
            c->y = ny;
            px = nx;
            py = ny;

            /* Run over pedestrians */
            int i;
            for (i = 0; i < MAX_PEDS; i++)
                if (peds[i].active && peds[i].x == nx && peds[i].y == ny) {
                    peds[i].active = 0;
                    crime(1);
                    money += 10;
                    spawn_cash(nx + c->dx, ny + c->dy);
                }
            collect_cash_at(nx, ny);
        }
        return;
    }

    /* On foot: one step every 2 ticks */
    if (tick % 2)
        return;

    nx = px + pdx;
    ny = py + pdy;
    if (walkable(nx, ny)) {
        px = nx;
        py = ny;
        collect_cash_at(nx, ny);
    }
}

static void enter_exit_car(void)
{
    int i;

    if (in_car >= 0) {
        Ent *c = &cars[in_car];
        /* Step out to a walkable tile beside the car. */
        static const int dxs[4] = { 1, -1, 0, 0 };
        static const int dys[4] = { 0, 0, 1, -1 };
        for (i = 0; i < 4; i++)
            if (walkable(c->x + dxs[i], c->y + dys[i])) {
                px = c->x + dxs[i];
                py = c->y + dys[i];
                break;
            }
        in_car = -1;
        return;
    }

    for (i = 0; i < MAX_CARS; i++) {
        if (!cars[i].active)
            continue;
        if (abs(cars[i].x - px) + abs(cars[i].y - py) <= 1) {
            in_car = i;
            px = cars[i].x;
            py = cars[i].y;
            return;
        }
    }
}

/* ------------------------------------------------------------------ */
/* AI                                                                  */
/* ------------------------------------------------------------------ */

static void cars_step(void)
{
    int i;

    for (i = 0; i < MAX_CARS; i++) {
        Ent *c = &cars[i];
        int nx, ny;

        if (!c->active || i == in_car)
            continue;

        if (c->phase++ % c->speed)
            continue;

        nx = c->x + c->dx;
        ny = c->y + c->dy;

        if (!drivable(nx, ny) || rand() % 12 == 0) {
            /* pick a new direction, prefer continuing on roads */
            int t, ddx = 0, ddy = 0;
            int cand[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            int found = 0;
            for (t = 0; t < 4 && !found; t++) {
                int j = rand() % 4;
                ddx = cand[j][0];
                ddy = cand[j][1];
                if (drivable(c->x + ddx, c->y + ddy))
                    found = 1;
            }
            if (found) {
                c->dx = ddx;
                c->dy = ddy;
                nx = c->x + ddx;
                ny = c->y + ddy;
            } else {
                continue;
            }
        }

        c->x = nx;
        c->y = ny;

        /* Traffic hits a player on foot */
        if (in_car < 0 && c->x == px && c->y == py) {
            health -= 25;
            if (walkable(px + c->dx, py + c->dy)) {
                px += c->dx;
                py += c->dy;
            }
            if (health <= 0) {
                money /= 2;
                respawn();
            }
        }
    }
}

static void peds_step(void)
{
    int i;

    for (i = 0; i < MAX_PEDS; i++) {
        Ent *p = &peds[i];
        int nx, ny;

        if (!p->active)
            continue;

        if (p->phase++ % p->speed)
            continue;

        /* Flee if the player drives close */
        if (in_car >= 0 && abs(p->x - px) + abs(p->y - py) < 6) {
            if (abs(p->x - px) > abs(p->y - py))
                p->dx = (p->x > px) ? 1 : -1, p->dy = 0;
            else
                p->dy = (p->y > py) ? 1 : -1, p->dx = 0;
        } else if (p->timer-- <= 0) {
            p->timer = 4 + rand() % 8;
            if (rand() % 2) {
                p->dx = (rand() % 3) - 1;
                p->dy = p->dx ? 0 : (rand() % 2 ? 1 : -1);
            }
        }

        nx = p->x + p->dx;
        ny = p->y + p->dy;
        if (walkable(nx, ny)) {
            p->x = nx;
            p->y = ny;
        }
    }
}

static void police_step(void)
{
    int i;
    int live = 0;

    for (i = 0; i < MAX_POLICE; i++) {
        Ent *c = &police[i];
        int step_every, tx = c->x, ty = c->y, best = 1 << 30;
        int cand[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        int j;

        if (!c->active)
            continue;
        live++;

        if (wanted == 0) {
            c->active = 0;
            continue;
        }

        step_every = (wanted >= 3) ? 1 : 2;
        if (c->phase++ % step_every)
            continue;

        for (j = 0; j < 4; j++) {
            int nx = c->x + cand[j][0];
            int ny = c->y + cand[j][1];
            int d;
            if (!drivable(nx, ny))
                continue;
            d = abs(nx - px) + abs(ny - py);
            if (d < best) {
                best = d;
                tx = nx;
                ty = ny;
            }
        }
        if (best < (1 << 30)) {
            c->dx = tx - c->x;
            c->dy = ty - c->y;
            c->x = tx;
            c->y = ty;
        }

        /* Busted: police touches the player */
        if (abs(c->x - px) <= 1 && abs(c->y - py) <= 1) {
            money /= 2;
            respawn();
        }
    }

    /* Spawn police while wanted */
    if (wanted > 0 && live < wanted + 1) {
        int x, y;
        if (find_road_near(px, py, 14, 26, &x, &y))
            spawn_police(x, y);
    }
}

static void wanted_step(void)
{
    crime_timer++;
    if (wanted > 0 && crime_timer > 500) {
        wanted--;
        crime_timer = 300;
    }
}

/* ------------------------------------------------------------------ */
/* Rendering                                                           */
/* ------------------------------------------------------------------ */

static void put_cell(char *fb, int *cb, int vx, int vy, char ch, int col)
{
    if (vx < 0 || vx >= VIEW_W || vy < 0 || vy >= VIEW_H)
        return;
    fb[vy * VIEW_W + vx] = ch;
    cb[vy * VIEW_W + vx] = col;
}

static void draw_minimap(char *fb, int *cb)
{
    const int mw = 26, mh = 12;
    const int ox = VIEW_W - mw - 1, oy = 1;
    int mx, my;

    for (my = 0; my < mh; my++)
        for (mx = 0; mx < mw; mx++) {
            int wx = (mx * WORLD_W) / mw;
            int wy = (my * WORLD_H) / mh;
            char ch = map[wy][wx];
            int col = C_BUILDING;
            if (ch == T_ROAD)  col = C_SIDEWALK;
            if (ch == T_WATER) col = C_WATER;
            if (ch == T_GRASS) col = C_GRASS;
            put_cell(fb, cb, ox + mx, oy + my, ch, col);
        }
    {
        int mx = ox + (px * mw) / WORLD_W;
        int my = oy + (py * mh) / WORLD_H;
        put_cell(fb, cb, mx, my, '@', C_PLAYER);
    }
}

static void render(void)
{
    static char fb[VIEW_H][VIEW_W + 1];
    static int cb[VIEW_H][VIEW_W];

    int camx = px - VIEW_W / 2;
    int camy = py - VIEW_H / 2;
    int vx, vy;
    char buf[64];
    int i;

    if (camx > WORLD_W - VIEW_W) camx = WORLD_W - VIEW_W;
    if (camy > WORLD_H - VIEW_H) camy = WORLD_H - VIEW_H;
    if (camx < 0) camx = 0;
    if (camy < 0) camy = 0;

    for (vy = 0; vy < VIEW_H; vy++) {
        for (vx = 0; vx < VIEW_W; vx++) {
            int wx = camx + vx, wy = camy + vy;
            char ch = ' ';
            int col = 0;

            if (in_world(wx, wy)) {
                ch = map[wy][wx];
                switch (ch) {
                case T_ROAD:     col = C_ROAD;     break;
                case T_SIDEWALK: col = C_SIDEWALK; break;
                case T_BUILDING: col = C_BUILDING; break;
                case T_GRASS:    col = C_GRASS;    break;
                case T_WATER:    col = C_WATER;    break;
                }
            }

            fb[vy][vx] = ch;
            cb[vy][vx] = col;
        }
        fb[vy][VIEW_W] = '\0';
    }

    for (i = 0; i < MAX_MONEY; i++)
        if (cash[i].active)
            put_cell(&fb[0][0], &cb[0][0],
                     cash[i].x - camx, cash[i].y - camy, '$', C_MONEY);

    for (i = 0; i < MAX_PEDS; i++)
        if (peds[i].active)
            put_cell(&fb[0][0], &cb[0][0],
                     peds[i].x - camx, peds[i].y - camy, 'p', C_PED);

    for (i = 0; i < MAX_CARS; i++)
        if (cars[i].active)
            put_cell(&fb[0][0], &cb[0][0], cars[i].x - camx, cars[i].y - camy,
                     'o', cars[i].kind == 1 ? C_SPORTS : C_CAR);

    for (i = 0; i < MAX_POLICE; i++)
        if (police[i].active)
            put_cell(&fb[0][0], &cb[0][0],
                     police[i].x - camx, police[i].y - camy, 'C', C_POLICE);

    if (in_car >= 0)
        put_cell(&fb[0][0], &cb[0][0],
                 cars[in_car].x - camx, cars[in_car].y - camy, 'o', C_PLAYER);
    else
        put_cell(&fb[0][0], &cb[0][0], px - camx, py - camy, '@', C_PLAYER);

    draw_minimap(&fb[0][0], &cb[0][0]);

    printf("\x1b[H");
    for (vy = 0; vy < VIEW_H; vy++) {
        int col = -1;
        for (vx = 0; vx < VIEW_W; vx++) {
            if (cb[vy][vx] != col) {
                col = cb[vy][vx];
                printf("\x1b[38;5;%dm", col);
            }
            putchar(fb[vy][vx]);
        }
        printf("\x1b[0m\n");
    }

    /* HUD */
    printf("\x1b[0m");
    if (in_car >= 0)
        snprintf(buf, sizeof buf, " driving a %s",
                 cars[in_car].kind == 1 ? "sports car" : "sedan");
    else
        snprintf(buf, sizeof buf, " on foot");
    printf(" $%d   HP:%d   Wanted:", money, health);
    for (i = 0; i < 5; i++)
        printf(i < wanted ? "*" : "-");
    printf("%s\n", buf);
    printf(" [WASD] move/drive  [E] enter/exit car  [Q] quit\n");
    fflush(stdout);
}

/* ------------------------------------------------------------------ */
/* Screens                                                             */
/* ------------------------------------------------------------------ */

static void title_screen(void)
{
    printf("\x1b[2J\x1b[H\x1b[38;5;196m");
    printf("  ____ ___  __  __ _____ ____      _    _____ _    ___ _   _ \n");
    printf(" / ___/ _ \\|  \\/  | ____|  _ \\    / \\  |_   _| |  |_ _| \\ | |\n");
    printf("| |  | | | | |\\/| |  _| | |_) |  / _ \\   | | | |   | ||  \\| |\n");
    printf("| |__| |_| | |  | | |___|  _ <  / ___ \\  | | | |___ | || |\\  |\n");
    printf(" \\____\\___/|_|  |_|_____|_| \\_\\/_/   \\_\\ |_| |_____|___|_| \\_|\n");
    printf("\x1b[0m\n");
    printf("           a tiny open world in C - steal cars, dodge cops\n\n");
    printf("  CONTROLS\n");
    printf("    W A S D ... walk / drive\n");
    printf("    E ......... enter or exit a car\n");
    printf("    Q ......... quit\n\n");
    printf("  Steal a car with E. Running over pedestrians raises your\n");
    printf("  WANTED level and police will chase you. Busted? You lose\n");
    printf("  half your cash. Grab $ pickups to get rich.\n\n");
    printf("  Press any key to start...\n");
    fflush(stdout);

    fcntl(STDIN_FILENO, F_SETFL,
          fcntl(STDIN_FILENO, F_GETFL) & ~O_NONBLOCK);
    for (;;) {
        int k = read_key();
        if (k >= 0)
            break;
        sleep_ms(20);
    }
    fcntl(STDIN_FILENO, F_SETFL,
          fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
    printf("\x1b[2J");
    fflush(stdout);
}

/* ------------------------------------------------------------------ */
/* Main loop                                                           */
/* ------------------------------------------------------------------ */

int main(void)
{
    int x, y;

    setup_term();
    gen_map((unsigned)time(NULL));

    if (!find_walk_near(WORLD_W / 2, WORLD_H / 2, 0, 20, &x, &y)) {
        px = WORLD_W / 2;
        py = WORLD_H / 2;
    } else {
        px = x;
        py = y;
    }

    populate();
    title_screen();

    while (!quit) {
        int key = -1;
        int k;

        /* drain input, keep last key */
        while ((k = read_key()) >= 0) {
            if (k == 'q' || k == 'Q')
                quit = 1;
            else if (k == 'e' || k == 'E')
                enter_exit_car();
            else
                key = k;
        }

        if (!quit) {
            player_step(key);
            cars_step();
            peds_step();
            police_step();
            wanted_step();
            try_respawn_around_player();
            render();
        }

        tick++;
        sleep_ms(TICK_MS);
    }

    return 0;
}
