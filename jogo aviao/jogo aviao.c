/*
Terminal Air Combat Game (C, ncurses)
... (resto do comentário inicial mantido)
Agora com cores no HUD, player, inimigos e tiros.
*/

#include <ncurses.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <string.h>
#include <sys/time.h>

/* ---------- MOVI E ADICIONEI DEFINIÇÕES QUE DEVEM VIR ANTES DO USO ---------- */

/* tamanho de arrays e constantes do mundo */
#ifndef MAX_ENEMIES
#define MAX_ENEMIES 16
#endif
#ifndef MAX_BULLETS
#define MAX_BULLETS 128
#endif
#ifndef WORLD_W
#define WORLD_W 1000.0
#endif
#ifndef WORLD_H
#define WORLD_H 1000.0
#endif
#ifndef DT
#define DT (1.0/60.0)
#endif

/* color pair IDs usados em render_frame (deve existir antes de uso) */
enum {
    COLOR_PLAYER = 1,
    COLOR_ENEMY,
    COLOR_BULLET,
    COLOR_HUD,
    COLOR_BOUND
};

/* arte mínima para navas (3 linhas cada) - deve existir antes de render_frame */
static const char *SU57_ART[3] = { " /-\\ ", "<(*)>", " \\_/ " };
static const char *YF23_ART[3] = { " /^\\ ", "<o_o>", " \\_/ " };

/* ---------- ADIÇÕES/REMOÇÕES E CORREÇÕES GERAIS ---------- */
/* Inserir abaixo das includes: declarações e utilitários necessários
   que estavam faltando ou podem causar warnings/erros em compilação. */

/* globals (garanta que apenas uma definição exista no arquivo) */
static pthread_mutex_t state_lock = PTHREAD_MUTEX_INITIALIZER;
static int rows = 24, cols = 80;
static volatile int running = 1;

/* modos e views */
enum { MODE_MENU = 0, MODE_FREE = 1, MODE_DOGFIGHT = 2 };
enum { VIEW_THIRD = 0, VIEW_FIRST = 1 };
static int game_mode = MODE_MENU;
static int view_mode = VIEW_THIRD;

/* tempo de mundo (segundos) */
static double world_time = 0.0;

/* clamp utilitário (evita dependência externa) */
static double clampd(double v, double lo, double hi){
    if(v < lo) return lo;
    if(v > hi) return hi;
    return v;
}

/* estruturas mínimas para compilar/renderizar (preencher conforme restante do código) */
typedef struct {
    double x,y;
    double vx, vy;
    double angle;
    double max_speed;
    int model_id;
    int health;
    double hud_time;
    char hud_name[64];
} PlayerState;

typedef struct {
    int active;
    struct { double x,y; } plane;
} EnemySlot;

typedef struct {
    int active;
    double x,y;
} BulletSlot;

/* mover declarações de arrays para AFTER dos defines (corrige erro de 'MAX_ENEMIES' indefinido) */
static PlayerState player;
static EnemySlot enemies[MAX_ENEMIES];
static BulletSlot bullets[MAX_BULLETS];

/* Prototypes de funções usadas em render/loop que podem estar abaixo no arquivo */
void init_player_model(int id);
void spawn_enemy(int idx);
void clear_bullets(void);
void input_step(double dt);
void spawn_enemies_for_level(int lvl);
void world_to_screen(double wx, double wy, int *sx, int *sy);

/* simples conversão do sistema de mundo -> tela (ajuste conforme seu sistema) */
void world_to_screen(double wx, double wy, int *sx, int *sy){
    int left = 1, top = 2, right = cols - 2, bottom = rows - 2;
    double nx = clampd(wx / WORLD_W, 0.0, 1.0);
    double ny = clampd(wy / WORLD_H, 0.0, 1.0);
    *sx = left + (int)round(nx * (right - left));
    *sy = top  + (int)round(ny * (bottom - top));
}

/* header para thread de física (defina a função em algum lugar do arquivo) */
void *physics_thread_func(void *arg);

/* Correções em render_frame:
   - usar clampd em vez de clamp (se não existir),
   - proteger getmaxyx/uso de rows/cols (já feito),
   - garantir que mvprintw não extrapole (usar buffers ou formatos seguros). */
void render_frame(){
    pthread_mutex_lock(&state_lock);
    /* atualizar tamanho da tela sempre que desenhar */
    getmaxyx(stdscr, rows, cols);

    erase();

    // HUD top - proteger strings com tamanhos razoáveis
    attron(COLOR_PAIR(COLOR_HUD));
    mvprintw(0,0,"%s | Mode: %s | View: %s | Health: %d | Time: %.1fs",
             player.hud_name,
             game_mode==MODE_FREE?"FREE":(game_mode==MODE_DOGFIGHT?"DOGFIGHT":"MENU"),
             view_mode==VIEW_THIRD?"Third":"First",
             player.health, world_time);
    attroff(COLOR_PAIR(COLOR_HUD));

    // draw world bounds box
    int left = 1, top = 2, right = cols-2, bottom = rows-2;
    attron(COLOR_PAIR(COLOR_BOUND));
    for(int x=left;x<=right;x++){ mvaddch(top, x, '-'); mvaddch(bottom, x, '-'); }
    for(int y=top;y<=bottom;y++){ mvaddch(y, left, '|'); mvaddch(y, right, '|'); }
    attroff(COLOR_PAIR(COLOR_BOUND));

    // enemies
    for(int e=0;e<MAX_ENEMIES;e++){
        if(enemies[e].active){
            int sx, sy; world_to_screen(enemies[e].plane.x,enemies[e].plane.y,&sx,&sy);
            if(sx>=left && sx<=right && sy>=top && sy<=bottom){
                attron(COLOR_PAIR(COLOR_ENEMY));
                mvaddch(sy, sx, 'E');
                attroff(COLOR_PAIR(COLOR_ENEMY));
            }
        }
    }
    // bullets
    for(int i=0;i<MAX_BULLETS;i++){
        if(bullets[i].active){
            int sx, sy; world_to_screen(bullets[i].x, bullets[i].y, &sx, &sy);
            if(sx>=left && sx<=right && sy>=top && sy<=bottom){
                attron(COLOR_PAIR(COLOR_BULLET));
                mvaddch(sy, sx, '.');
                attroff(COLOR_PAIR(COLOR_BULLET));
            }
        }
    }
    // player
    if(view_mode == VIEW_THIRD){
        int sx, sy; world_to_screen(player.x, player.y, &sx, &sy);
        if(sx>=left && sx<=right && sy>=top && sy<=bottom){
            const char **ART = (player.model_id==0)?SU57_ART:YF23_ART;
            attron(COLOR_PAIR(COLOR_PLAYER));
            for(int r=0;r<3;r++){
                int ly = sy + r-1;
                mvprintw(ly, sx-2, "%s", ART[r]);
            }
            attroff(COLOR_PAIR(COLOR_PLAYER));
        }
    } else {
        int centerx = (cols/2);
        int centery = (rows/2)+2;
        double pitch = asin(clamp(player.vy / (player.max_speed+1e-6), -1.0,1.0));
        int horizon_y = centery + (int)round(pitch * 6);
        attron(COLOR_PAIR(COLOR_BOUND));
        for(int x=left+1;x<right;x++) mvaddch(horizon_y, x, '~');
        attroff(COLOR_PAIR(COLOR_BOUND));
        mvprintw(rows-3, 2, "Altitude: %.1f  Speed: %.1f  Angle: %.1fdeg", player.y, hypot(player.vx,player.vy), player.angle*180.0/M_PI);
        attron(COLOR_PAIR(COLOR_PLAYER));
        mvaddch(centery, centerx, '+');
        mvaddch(centery, centerx-1, '-'); mvaddch(centery, centerx+1, '-');
        mvaddch(centery-1, centerx, '|'); mvaddch(centery+1, centerx, '|');
        attroff(COLOR_PAIR(COLOR_PLAYER));
    }

    // minimap
    int map_w = 20, map_h = 6;
    int mx0 = left+2, my0 = bottom-map_h-1;
    mvprintw(my0-1, mx0, "MINIMAP");
    for(int yy=0;yy<map_h;yy++){
        for(int xx=0;xx<map_w;xx++) mvaddch(my0+yy, mx0+xx, ' ');
    }
    int px = mx0 + (int)round((player.x / WORLD_W)*(map_w-1));
    int py = my0 + (int)round((player.y / WORLD_H)*(map_h-1));
    attron(COLOR_PAIR(COLOR_PLAYER));
    mvaddch(py, px, 'P');
    attroff(COLOR_PAIR(COLOR_PLAYER));
    for(int e=0;e<MAX_ENEMIES;e++) if(enemies[e].active){
        int ex = mx0 + (int)round((enemies[e].plane.x / WORLD_W)*(map_w-1));
        int ey = my0 + (int)round((enemies[e].plane.y / WORLD_H)*(map_h-1));
        attron(COLOR_PAIR(COLOR_ENEMY));
        mvaddch(ey, ex, 'E');
        attroff(COLOR_PAIR(COLOR_ENEMY));
    }

    // menu mode
    if(game_mode == MODE_MENU){
        int cx = cols/2; int cy = rows/2 - 6;
        attron(COLOR_PAIR(COLOR_HUD));
        mvprintw(cy, cx-10, "TERMINAL AIRCRAFT SIM");
        mvprintw(cy+2, cx-12, "1 - Play as Su-57    2 - Play as YF-23");
        mvprintw(cy+3, cx-12, "M - Toggle Mode (Free/Dogfight) | V - Toggle View");
        mvprintw(cy+4, cx-12, "P - Quit | SPACE - Fire (in game)");
        mvprintw(cy+6, cx-12, "Press 1 or 2 to start in the selected plane. In dogfight mode enemies will spawn.");
        attroff(COLOR_PAIR(COLOR_HUD));
    }

    // status
    mvprintw(rows-1, 1, "Controls: WASD pitch/roll | Q/E lateral | Arrows up/down | SPACE fire | V toggle view | P quit");
    refresh();
    pthread_mutex_unlock(&state_lock);
}

/* --- ADICIONAR ESTE BLOCO APÓS AS INCLUDES (define stubs/constantes necessárias para compilar) */

/* globals (garanta que apenas uma definição exista no arquivo) */
static pthread_mutex_t state_lock = PTHREAD_MUTEX_INITIALIZER;
static int rows = 24, cols = 80;
static volatile int running = 1;

/* modos e views */
enum { MODE_MENU = 0, MODE_FREE = 1, MODE_DOGFIGHT = 2 };
enum { VIEW_THIRD = 0, VIEW_FIRST = 1 };
static int game_mode = MODE_MENU;
static int view_mode = VIEW_THIRD;

/* tempo de mundo (segundos) */
static double world_time = 0.0;

/* clamp utilitário (evita dependência externa) */
static double clampd(double v, double lo, double hi){
    if(v < lo) return lo;
    if(v > hi) return hi;
    return v;
}

/* estruturas mínimas para compilar/renderizar (preencher conforme restante do código) */
typedef struct {
    double x,y;
    double vx, vy;
    double angle;
    double max_speed;
    int model_id;
    int health;
    double hud_time;
    char hud_name[64];
} PlayerState;

typedef struct {
    int active;
    struct { double x,y; } plane;
} EnemySlot;

typedef struct {
    int active;
    double x,y;
} BulletSlot;

/* mover declarações de arrays para AFTER dos defines (corrige erro de 'MAX_ENEMIES' indefinido) */
static PlayerState player;
static EnemySlot enemies[MAX_ENEMIES];
static BulletSlot bullets[MAX_BULLETS];

/* Prototypes de funções usadas em render/loop que podem estar abaixo no arquivo */
void init_player_model(int id);
void spawn_enemy(int idx);
void clear_bullets(void);
void input_step(double dt);
void spawn_enemies_for_level(int lvl);
void world_to_screen(double wx, double wy, int *sx, int *sy);

/* simples conversão do sistema de mundo -> tela (ajuste conforme seu sistema) */
void world_to_screen(double wx, double wy, int *sx, int *sy){
    int left = 1, top = 2, right = cols - 2, bottom = rows - 2;
    double nx = clampd(wx / WORLD_W, 0.0, 1.0);
    double ny = clampd(wy / WORLD_H, 0.0, 1.0);
    *sx = left + (int)round(nx * (right - left));
    *sy = top  + (int)round(ny * (bottom - top));
}

/* header para thread de física (defina a função em algum lugar do arquivo) */
void *physics_thread_func(void *arg);

/* Correções em render_frame:
   - usar clampd em vez de clamp (se não existir),
   - proteger getmaxyx/uso de rows/cols (já feito),
   - garantir que mvprintw não extrapole (usar buffers ou formatos seguros). */
void render_frame(){
    pthread_mutex_lock(&state_lock);
    /* atualizar tamanho da tela sempre que desenhar */
    getmaxyx(stdscr, rows, cols);

    erase();

    // HUD top - proteger strings com tamanhos razoáveis
    attron(COLOR_PAIR(COLOR_HUD));
    mvprintw(0,0,"%s | Mode: %s | View: %s | Health: %d | Time: %.1fs",
             player.hud_name,
             game_mode==MODE_FREE?"FREE":(game_mode==MODE_DOGFIGHT?"DOGFIGHT":"MENU"),
             view_mode==VIEW_THIRD?"Third":"First",
             player.health, world_time);
    attroff(COLOR_PAIR(COLOR_HUD));

    // draw world bounds box
    int left = 1, top = 2, right = cols-2, bottom = rows-2;
    attron(COLOR_PAIR(COLOR_BOUND));
    for(int x=left;x<=right;x++){ mvaddch(top, x, '-'); mvaddch(bottom, x, '-'); }
    for(int y=top;y<=bottom;y++){ mvaddch(y, left, '|'); mvaddch(y, right, '|'); }
    attroff(COLOR_PAIR(COLOR_BOUND));

    // enemies
    for(int e=0;e<MAX_ENEMIES;e++){
        if(enemies[e].active){
            int sx, sy; world_to_screen(enemies[e].plane.x,enemies[e].plane.y,&sx,&sy);
            if(sx>=left && sx<=right && sy>=top && sy<=bottom){
                attron(COLOR_PAIR(COLOR_ENEMY));
                mvaddch(sy, sx, 'E');
                attroff(COLOR_PAIR(COLOR_ENEMY));
            }
        }
    }
    // bullets
    for(int i=0;i<MAX_BULLETS;i++){
        if(bullets[i].active){
            int sx, sy; world_to_screen(bullets[i].x, bullets[i].y, &sx, &sy);
            if(sx>=left && sx<=right && sy>=top && sy<=bottom){
                attron(COLOR_PAIR(COLOR_BULLET));
                mvaddch(sy, sx, '.');
                attroff(COLOR_PAIR(COLOR_BULLET));
            }
        }
    }
    // player
    if(view_mode == VIEW_THIRD){
        int sx, sy; world_to_screen(player.x, player.y, &sx, &sy);
        if(sx>=left && sx<=right && sy>=top && sy<=bottom){
            const char **ART = (player.model_id==0)?SU57_ART:YF23_ART;
            attron(COLOR_PAIR(COLOR_PLAYER));
            for(int r=0;r<3;r++){
                int ly = sy + r-1;
                mvprintw(ly, sx-2, "%s", ART[r]);
            }
            attroff(COLOR_PAIR(COLOR_PLAYER));
        }
    } else {
        int centerx = (cols/2);
        int centery = (rows/2)+2;
        double pitch = asin(clamp(player.vy / (player.max_speed+1e-6), -1.0,1.0));
        int horizon_y = centery + (int)round(pitch * 6);
        attron(COLOR_PAIR(COLOR_BOUND));
        for(int x=left+1;x<right;x++) mvaddch(horizon_y, x, '~');
        attroff(COLOR_PAIR(COLOR_BOUND));
        mvprintw(rows-3, 2, "Altitude: %.1f  Speed: %.1f  Angle: %.1fdeg", player.y, hypot(player.vx,player.vy), player.angle*180.0/M_PI);
        attron(COLOR_PAIR(COLOR_PLAYER));
        mvaddch(centery, centerx, '+');
        mvaddch(centery, centerx-1, '-'); mvaddch(centery, centerx+1, '-');
        mvaddch(centery-1, centerx, '|'); mvaddch(centery+1, centerx, '|');
        attroff(COLOR_PAIR(COLOR_PLAYER));
    }

    // minimap
    int map_w = 20, map_h = 6;
    int mx0 = left+2, my0 = bottom-map_h-1;
    mvprintw(my0-1, mx0, "MINIMAP");
    for(int yy=0;yy<map_h;yy++){
        for(int xx=0;xx<map_w;xx++) mvaddch(my0+yy, mx0+xx, ' ');
    }
    int px = mx0 + (int)round((player.x / WORLD_W)*(map_w-1));
    int py = my0 + (int)round((player.y / WORLD_H)*(map_h-1));
    attron(COLOR_PAIR(COLOR_PLAYER));
    mvaddch(py, px, 'P');
    attroff(COLOR_PAIR(COLOR_PLAYER));
    for(int e=0;e<MAX_ENEMIES;e++) if(enemies[e].active){
        int ex = mx0 + (int)round((enemies[e].plane.x / WORLD_W)*(map_w-1));
        int ey = my0 + (int)round((enemies[e].plane.y / WORLD_H)*(map_h-1));
        attron(COLOR_PAIR(COLOR_ENEMY));
        mvaddch(ey, ex, 'E');
        attroff(COLOR_PAIR(COLOR_ENEMY));
    }

    // menu mode
    if(game_mode == MODE_MENU){
        int cx = cols/2; int cy = rows/2 - 6;
        attron(COLOR_PAIR(COLOR_HUD));
        mvprintw(cy, cx-10, "TERMINAL AIRCRAFT SIM");
        mvprintw(cy+2, cx-12, "1 - Play as Su-57    2 - Play as YF-23");
        mvprintw(cy+3, cx-12, "M - Toggle Mode (Free/Dogfight) | V - Toggle View");
        mvprintw(cy+4, cx-12, "P - Quit | SPACE - Fire (in game)");
        mvprintw(cy+6, cx-12, "Press 1 or 2 to start in the selected plane. In dogfight mode enemies will spawn.");
        attroff(COLOR_PAIR(COLOR_HUD));
    }

    // status
    mvprintw(rows-1, 1, "Controls: WASD pitch/roll | Q/E lateral | Arrows up/down | SPACE fire | V toggle view | P quit");
    refresh();
    pthread_mutex_unlock(&state_lock);
}

/* --- ADICIONAR ESTE BLOCO APÓS AS INCLUDES (define stubs/constantes necessárias para compilar) */

#ifndef MAX_ENEMIES
#define MAX_ENEMIES 16
#endif
#ifndef MAX_BULLETS
#define MAX_BULLETS 128
#endif
#ifndef WORLD_W
#define WORLD_W 1000.0
#endif
#ifndef WORLD_H
#define WORLD_H 1000.0
#endif
#ifndef DT
#define DT (1.0/60.0)
#endif

/* color pair IDs usados em render_frame */
enum {
    COLOR_PLAYER = 1,
    COLOR_ENEMY,
    COLOR_BULLET,
    COLOR_HUD,
    COLOR_BOUND
};

/* arte mínima para navas (3 linhas cada) */
static const char *SU57_ART[3] = { " /-\\ ", "<(*)>", " \\_/ " };
static const char *YF23_ART[3] = { " /^\\ ", "<o_o>", " \\_/ " };

/* --- stubs/implementações mínimas para funções referenciadas --- */

void clear_bullets(void){
    for(int i=0;i<MAX_BULLETS;i++) bullets[i].active = 0;
}

void init_player_model(int id){
    player.model_id = id;
    player.x = WORLD_W * 0.5;
    player.y = WORLD_H * 0.5;
    player.vx = player.vy = 0.0;
    player.max_speed = 12.0;
    player.health = 10;
    player.hud_time = 0.0;
    snprintf(player.hud_name, sizeof(player.hud_name), "Pilot-%d", id+1);
}

/* cria inimigo simples em posição aleatória */
void spawn_enemy(int idx){
    if(idx < 0 || idx >= MAX_ENEMIES) return;
    enemies[idx].active = 1;
    enemies[idx].plane.x = (rand() % 900) + 50;
    enemies[idx].plane.y = (rand() % 800) + 50;
}

/* cria um conjunto inicial de inimigos para o nível */
void spawn_enemies_for_level(int lvl){
    clear_bullets();
    for(int i=0;i<MAX_ENEMIES;i++) enemies[i].active = 0;
    int cnt = 3 + lvl;
    for(int i=0;i<cnt && i<MAX_ENEMIES;i++) spawn_enemy(i);
}

/* input básico (usa getch() do ncurses; dt em segundos) */
void input_step(double dt){
    int ch = getch();
    if(ch == ERR) return;
    if(ch == 'P' || ch == 'p'){ running = 0; return; }
    if(ch == 'V' || ch == 'v'){ view_mode = (view_mode==VIEW_THIRD)?VIEW_FIRST:VIEW_THIRD; return; }
    if(ch == '1'){ init_player_model(0); game_mode = MODE_FREE; return; }
    if(ch == '2'){ init_player_model(1); game_mode = MODE_DOGFIGHT; spawn_enemies_for_level(1); return; }

    /* movimentação básica */
    if(ch == KEY_LEFT || ch == 'a' || ch == 'A') player.vx = -player.max_speed;
    if(ch == KEY_RIGHT || ch == 'd' || ch == 'D') player.vx = player.max_speed;
    if(ch == KEY_UP || ch == 'w' || ch == 'W') player.vy = -player.max_speed;
    if(ch == KEY_DOWN || ch == 's' || ch == 'S') player.vy = player.max_speed;
    if(ch == ' ') {
        /* spawn bullet simples: usa o primeiro slot livre */
        for(int i=0;i<MAX_BULLETS;i++){
            if(!bullets[i].active){
                bullets[i].active = 1;
                bullets[i].x = player.x;
                bullets[i].y = player.y - 10;
                break;
            }
        }
    }
}

/* física simples executada em thread separada */
void *physics_thread_func(void *arg){
    (void)arg;
    struct timespec req = {0, (long)(DT * 1e9)};
    while(running){
        /* atualiza posição do player */
        pthread_mutex_lock(&state_lock);
        player.x += player.vx * DT;
        player.y += player.vy * DT;
        /* limitar dentro do mundo */
        if(player.x < 0) player.x = 0;
        if(player.x > WORLD_W) player.x = WORLD_W;
        if(player.y < 0) player.y = 0;
        if(player.y > WORLD_H) player.y = WORLD_H;
        /* desacelera gradualmente */
        player.vx *= 0.9;
        player.vy *= 0.9;

        /* atualizar inimigos (movimento randômico lento) */
        for(int i=0;i<MAX_ENEMIES;i++) if(enemies[i].active){
            enemies[i].plane.x += (rand()%3 - 1) * 10 * DT;
            enemies[i].plane.y += (rand()%3 - 1) * 10 * DT;
            if(enemies[i].plane.x < 0) enemies[i].plane.x = 0;
            if(enemies[i].plane.x > WORLD_W) enemies[i].plane.x = WORLD_W;
            if(enemies[i].plane.y < 0) enemies[i].plane.y = 0;
            if(enemies[i].plane.y > WORLD_H) enemies[i].plane.y = WORLD_H;
        }

        /* atualizar balas */
        for(int i=0;i<MAX_BULLETS;i++) if(bullets[i].active){
            bullets[i].y -= 250 * DT; /* velocidade da bala */
            if(bullets[i].y < 0) bullets[i].active = 0;
            /* colisão simplificada com inimigos */
            for(int j=0;j<MAX_ENEMIES;j++) if(enemies[j].active){
                double dx = bullets[i].x - enemies[j].plane.x;
                double dy = bullets[i].y - enemies[j].plane.y;
                if(fabs(dx) < 12 && fabs(dy) < 12){
                    enemies[j].active = 0;
                    bullets[i].active = 0;
                    break;
                }
            }
        }

        world_time += DT;
        pthread_mutex_unlock(&state_lock);
        nanosleep(&req, NULL);
    }
    return NULL;
}
