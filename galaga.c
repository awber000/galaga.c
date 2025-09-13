/*
  galaga_full.c
  Galaga-like terminal game (portable Windows/Linux)
  Features:
   - retro sprites (multiline), starfield, explosions
   - 3 player ships with different stats
   - enemy formations, bullets (player + enemy), collisions
   - HUD with score, lives, level, FPS, colors (ANSI)
   - single big output buffer per frame for smoothness
   - non-blocking input responsive to WASD + arrows + SPACE
   - saves highscore to galaga_highscore.txt
  Compile (Linux / MSYS2):
    gcc -O2 -o galaga galaga.c -lm
  Run:
    ./galaga
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

#ifdef _WIN32
  #include <conio.h>
  #include <windows.h>
  #define SLEEP_MS(x) Sleep(x)
  #define CLEAR_CMD "cls"
  static void enable_ansi_windows() {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD mode = 0;
    if (!GetConsoleMode(h, &mode)) return;
    SetConsoleMode(h, mode | 0x0004);
  }
#else
  #include <unistd.h>
  #include <termios.h>
  #include <sys/time.h>
  #include <fcntl.h>
  #define SLEEP_MS(x) usleep((x) * 1000)
  #define CLEAR_CMD "clear"
#endif

/* basic timing */
static unsigned long now_ms(void) {
#ifdef _WIN32
  return GetTickCount();
#else
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return (unsigned long)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
#endif
}

/* terminal non-blocking input helpers (POSIX) */
#ifndef _WIN32
static struct termios orig_term;
static void term_init(void) {
  tcgetattr(STDIN_FILENO, &orig_term);
  struct termios t = orig_term;
  t.c_lflag &= ~(ICANON | ECHO);
  t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
  tcsetattr(STDIN_FILENO, TCSANOW, &t);
  /* non-blocking read */
  int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
  fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
}
static void term_restore(void) {
  tcsetattr(STDIN_FILENO, TCSANOW, &orig_term);
}
#endif

/* Colors */
#define COL_RESET  "\x1b[0m"
#define COL_BOLD   "\x1b[1m"
#define COL_RED    "\x1b[31m"
#define COL_GREEN  "\x1b[32m"
#define COL_YELLOW "\x1b[33m"
#define COL_BLUE   "\x1b[34m"
#define COL_MAG    "\x1b[35m"
#define COL_CYAN   "\x1b[36m"
#define COL_WHITE  "\x1b[37m"

/* Screen */
/* change: use aspect 16:9 * scale so you can pick a comfortable terminal size */
/* SCALE: ajuste para 4..8 conforme sua janela (6 -> 96x54) */
#define ASPECT_W 16
#define ASPECT_H 9
#define SCALE 6
#define SCREEN_W  (ASPECT_W * SCALE)
#define SCREEN_H  (ASPECT_H * SCALE)
#define HUD_LINES 3
#define PLAY_H (SCREEN_H - HUD_LINES - 1)

/* Gameplay limits */
#define MAX_ENEMIES 40
#define MAX_BULLETS 120
#define MAX_EXPLOS 32
#define MAX_STARS 100

/* Entities */
typedef struct {
  const char *spr[3];
  int sw[3];
  const char *col;
  int w,h;
  float x,y;
  int hp,maxhp;
  int fire_ms; unsigned long last_shot;
} Player;

typedef struct {
  float x,y;
  float fx,fy;
  int type;
  int hp;
  int alive;
} Enemy;

typedef struct {
  int alive;
  float x,y;
  float dy;
  const char *col;
} Bullet;

typedef struct {
  int alive;
  float x,y;
  unsigned long born;
  unsigned long life;
  const char *col;
  char ch;
  int parts;
  int ox[6], oy[6];
} Expl;

typedef struct { float x,y; float spd; char ch; const char *col; } Star;

/* Globals */
static Player player;
static Enemy enemies[MAX_ENEMIES];
static Bullet bullets[MAX_BULLETS];
static Expl expls[MAX_EXPLOS];
static Star stars[MAX_STARS];
static int enemy_count = 0;
static int score = 0, levelv = 1, lives = 3;
static int paused = 0, game_over = 0;
static unsigned long last_frame = 0;
static float last_fps = 60.0f;

/* Sprites (retro) */
static const char *shipA[3] = { "  /^\\  ", " /---\\ ", "<-===->" }; /* balanced */
static const char *shipB[3] = { "   ^   ", "  /|\\  ", "<-|||->" }; /* fast */
static const char *shipC[3] = { "  /o\\  ", " /ooo\\ ", "<-+++->" }; /* tank */

static const char *enem0[2] = { " <^> ", "/- -" };
static const char *enem1[2] = { " <#> ", "/:::\\" };
static const char *enem2[2] = { " <@> ", "/-[]-\\" };

/* Utility: clamp */
static inline int clampi(int v, int a, int b) { if(v<a) return a; if(v>b) return b; return v; }

/* Highscore file */
static void save_highscore(const char *file) {
  FILE *f = fopen(file, "r");
  int best = 0;
  if(f) { fscanf(f, "%d", &best); fclose(f); }
  if(score > best) {
    f = fopen(file, "w");
    if(f) { fprintf(f, "%d\n", score); fclose(f); }
  }
}

/* init starfield */
static void init_stars(void) {
  for(int i=0;i<MAX_STARS;i++){
    stars[i].x = rand() % SCREEN_W;
    stars[i].y = rand() % PLAY_H;
    stars[i].spd = 0.02f + ((rand()%100)/1000.0f);
    stars[i].ch = (rand()%12==0)? '*' : '.';
    stars[i].col = (rand()%3==0)?COL_WHITE:COL_CYAN;
  }
}

/* spawn explosion precomputes offsets for cheaper render */
static void spawn_explosion(float x, float y) {
  for(int i=0;i<MAX_EXPLOS;i++) if(!expls[i].alive){
    expls[i].alive = 1; expls[i].x = x; expls[i].y = y;
    expls[i].born = now_ms(); expls[i].life = 300 + (rand()%500);
    expls[i].col = (rand()%2)?COL_YELLOW:COL_MAG;
    expls[i].ch = (rand()%2)?'*':'+';
    int p = 3 + (rand()%4); expls[i].parts = p;
    for(int j=0;j< p && j<6; j++){ expls[i].ox[j] = (rand()%7)-3; expls[i].oy[j] = (rand()%7)-3; }
    return;
  }
}

/* spawn enemies in formation */
static void spawn_enemies(int lvl) {
  enemy_count = 0;
  int rows = 2 + (lvl/2); if(rows>4) rows=4;
  int cols = 6;
  int sx = 6; int spacing = 10;
  for(int r=0;r<rows;r++){
    for(int c=0;c<cols && enemy_count<MAX_ENEMIES;c++){
      Enemy *e = &enemies[enemy_count++];
      e->x = sx + c*spacing; e->y = 2 + r*3;
      e->fx = e->x; e->fy = e->y;
      e->type = (r+c)%3;
      e->hp = 1 + (e->type==2);
      e->alive = 1;
    }
  }
}

/* spawn bullet */
static void spawn_bullet(float x, float y, float dy, const char *col) {
  for(int i=0;i<MAX_BULLETS;i++) if(!bullets[i].alive){
    bullets[i].alive = 1; bullets[i].x = x; bullets[i].y = y; bullets[i].dy = dy; bullets[i].col = col; return;
  }
}

/* collision: hit enemy at integer coord */
static int hit_enemy_at(int xi, int yi, int *out) {
  for(int i=0;i<enemy_count;i++){
    if(!enemies[i].alive) continue;
    int ex = (int)roundf(enemies[i].fx);
    int ey = (int)roundf(enemies[i].fy);
    if(xi >= ex && xi <= ex+6 && yi >= ey && yi <= ey+1){
      if(out) *out = i;
      return 1;
    }
  }
  return 0;
}

/* update bullets (player + enemy) */
static void update_bullets(float dt) {
  for(int i=0;i<MAX_BULLETS;i++){
    if(!bullets[i].alive) continue;
    bullets[i].y += bullets[i].dy * dt * 0.06f;
    int bx = (int)roundf(bullets[i].x);
    int by = (int)roundf(bullets[i].y);
    if(by < 0 || by >= PLAY_H){ bullets[i].alive = 0; continue; }
    if(bullets[i].dy < 0){
      int idx;
      if(hit_enemy_at(bx, by, &idx)){
        bullets[i].alive = 0;
        enemies[idx].hp -= 1;
        if(enemies[idx].hp <= 0){
          enemies[idx].alive = 0;
          spawn_explosion(enemies[idx].fx + 3.0f, enemies[idx].fy + 1.0f);
          score += 150;
        } else score += 30;
      }
    } else {
      /* enemy bullet hits player */
      if(bx >= (int)roundf(player.x) && bx <= (int)roundf(player.x + player.w - 1) &&
         by >= (int)roundf(player.y) && by <= (int)roundf(player.y + player.h - 1)) {
        bullets[i].alive = 0;
        player.hp -= 1;
        spawn_explosion(player.x + player.w/2.0f, player.y + 1.0f);
        if(player.hp <= 0){
          lives--;
          if(lives <= 0) game_over = 1;
          else { player.hp = player.maxhp; player.x = (SCREEN_W - player.w)/2; }
        }
      }
    }
  }
}

/* enemy movement & firing */
static void update_enemies(float dt) {
  static float dir = 1.0f;
  /* original base speed kept, apply slow_factor = 0.3 to reduce advance by 70% */
  const float base_speed = 0.02f;     /* original tuning */
  const float slow_factor = 0.30f;    /* 30% of original -> 70% slower */
  float px = dir * (base_speed * slow_factor * dt);

  for(int i=0;i<enemy_count;i++) if(enemies[i].alive) enemies[i].fx += px;

  int need_flip = 0;
  for(int i=0;i<enemy_count;i++){
    if(!enemies[i].alive) continue;
    /* use SCREEN_W derived from aspect/sacle */
    if(enemies[i].fx < 1.0f || enemies[i].fx > SCREEN_W - 10) { need_flip = 1; break; }
  }
  if(need_flip){
    for(int i=0;i<enemy_count;i++) if(enemies[i].alive){ enemies[i].fx -= px; enemies[i].fy += 1.0f; }
    dir = -dir;
  }
  /* enemy firing randomly (kept) */
  for(int i=0;i<enemy_count;i++){
    if(!enemies[i].alive) continue;
    if((rand() % (800 - levelv*20)) < 6) {
      spawn_bullet(enemies[i].fx + 3.0f, enemies[i].fy + 2.0f, +0.35f, COL_RED);
    }
  }
}

/* update explosions lifetime */
static void update_explosions(void) {
  unsigned long now = now_ms();
  for(int i=0;i<MAX_EXPLOS;i++) if(expls[i].alive) {
    if(now - expls[i].born > expls[i].life) expls[i].alive = 0;
  }
}

/* update stars */
static void update_stars(float dt) {
  for(int i=0;i<MAX_STARS;i++){
    stars[i].y += stars[i].spd * dt * 0.06f;
    if(stars[i].y >= PLAY_H) { stars[i].y = 0; stars[i].x = rand()%SCREEN_W; }
  }
}

/* handle input (single char) - maps arrow sequences on POSIX + Windows */
static int read_input(void) {
#ifdef _WIN32
  if(!_kbhit()) return -1;
  int c = _getch();
  if(c == 0 || c == 224) { int c2 = _getch(); if(c2==75) return 'L'; if(c2==77) return 'R'; return -1; }
  return c;
#else
  int c = getchar();
  if(c == EOF) return -1;
  if(c == 27){ /* maybe arrow */
    int c1 = getchar();
    if(c1 == '['){
      int c2 = getchar();
      if(c2 == 'C') return 'R';
      if(c2 == 'D') return 'L';
    }
    return -1;
  }
  return c;
#endif
}

/* render with single buffer write for speed */
static void render_frame(float dt, float fps) {
  static char screen[SCREEN_H * (SCREEN_W + 1) + 512];
  int p = 0;
  p += snprintf(screen + p, sizeof(screen) - p, "\x1b[H"); /* cursor home */
  p += snprintf(screen + p, sizeof(screen) - p, COL_BOLD COL_WHITE " SCORE:%06d  LIVES:%d  LVL:%d  HP:%d/%d  FPS:%.0f " COL_RESET "\n",
                score, lives, levelv, player.hp, player.maxhp, fps);
  for(int i=0;i<SCREEN_W;i++) { screen[p++] = '-'; } screen[p++] = '\n';

  /* prepare small grid for play area */
  static char grid[PLAY_H][SCREEN_W];
  static const char *gcol[PLAY_H][SCREEN_W];
  for(int y=0;y<PLAY_H;y++) for(int x=0;x<SCREEN_W;x++){ grid[y][x] = ' '; gcol[y][x] = NULL; }

  /* stars */
  for(int i=0;i<MAX_STARS;i++){
    int sx = (int)roundf(stars[i].x), sy = (int)roundf(stars[i].y);
    if(sx>=0 && sx<SCREEN_W && sy>=0 && sy<PLAY_H){ grid[sy][sx] = stars[i].ch; gcol[sy][sx] = stars[i].col; }
  }

  /* enemies */
  for(int i=0;i<enemy_count;i++){
    if(!enemies[i].alive) continue;
    int ex = (int)roundf(enemies[i].fx), ey = (int)roundf(enemies[i].fy);
    const char *col = (enemies[i].type==0)?COL_MAG:(enemies[i].type==1)?COL_RED:COL_YELLOW;
    const char *l0 = (enemies[i].type==0)?enem0[0]:(enemies[i].type==1)?enem1[0]:enem2[0];
    const char *l1 = (enemies[i].type==0)?enem0[1]:(enemies[i].type==1)?enem1[1]:enem2[1];
    for(int sx=0; sx < (int)strlen(l0); sx++){
      int tx = ex + sx; int ty = ey;
      if(tx>=0 && tx<SCREEN_W && ty>=0 && ty<PLAY_H){ grid[ty][tx] = l0[sx]; gcol[ty][tx] = col; }
    }
    for(int sx=0; sx < (int)strlen(l1); sx++){
      int tx = ex + sx; int ty = ey + 1;
      if(tx>=0 && tx<SCREEN_W && ty>=0 && ty<PLAY_H){ grid[ty][tx] = l1[sx]; gcol[ty][tx] = col; }
    }
  }

  /* bullets */
  for(int i=0;i<MAX_BULLETS;i++){
    if(!bullets[i].alive) continue;
    int bx = (int)roundf(bullets[i].x), by = (int)roundf(bullets[i].y);
    if(bx>=0 && bx<SCREEN_W && by>=0 && by<PLAY_H){
      grid[by][bx] = (bullets[i].dy < 0)?'|':'!';
      gcol[by][bx] = bullets[i].col;
    }
  }

  /* player sprite */
  int px = (int)roundf(player.x), py = (int)roundf(player.y);
  for(int r=0;r<player.h;r++){
    const char *ln = player.spr[r];
    for(int c=0;c<player.sw[r];c++){
      int tx = px + c, ty = py + r;
      if(tx>=0 && tx<SCREEN_W && ty>=0 && ty<PLAY_H){ grid[ty][tx] = ln[c]; gcol[ty][tx] = player.col; }
    }
  }

  /* explosions */
  unsigned long now = now_ms();
  for(int i=0;i<MAX_EXPLOS;i++){
    if(!expls[i].alive) continue;
    int parts = expls[i].parts;
    for(int j=0;j<parts;j++){
      int ex = (int)roundf(expls[i].x + expls[i].ox[j] * ((now - expls[i].born)/(float)expls[i].life));
      int ey = (int)roundf(expls[i].y + expls[i].oy[j] * ((now - expls[i].born)/(float)expls[i].life));
      if(ex>=0 && ex<SCREEN_W && ey>=0 && ey<PLAY_H){ grid[ey][ex] = expls[i].ch; gcol[ey][ex] = expls[i].col; }
    }
  }

  /* write grid lines to out buffer with color grouping */
  for(int y=0;y<PLAY_H;y++){
    int x = 0;
    while(x < SCREEN_W){
      const char *curcol = gcol[y][x];
      int start = x;
      while(x < SCREEN_W && gcol[y][x] == curcol) x++;
      int len = x - start;
      if(curcol) p += snprintf(screen + p, sizeof(screen) - p, "%s", curcol);
      for(int k = start; k < start + len; k++) screen[p++] = grid[y][k];
      if(curcol) p += snprintf(screen + p, sizeof(screen) - p, "%s", COL_RESET);
    }
    screen[p++] = '\n';
  }

  for(int i=0;i<SCREEN_W;i++) screen[p++] = '-'; screen[p++] = '\n';
  p += snprintf(screen + p, sizeof(screen) - p, "Controls: A/D or <- -> move | SPACE fire | P pause | Q quit\n");

  /* write once */
  fwrite(screen, 1, p, stdout);
}

/* choose ship */
static void choose_ship(void) {
  system(CLEAR_CMD);
  printf(COL_BOLD "Choose your ship:\n" COL_RESET);
  printf("1) Balanced (good all-round)\n2) Fast (rapid fire, low HP)\n3) Tank (high HP, slow fire)\nprintf: Enter 1-3: ");
  int ch = getchar();
  while(ch == '\n') ch = getchar();
  int choice = (ch >= '1' && ch <= '3') ? (ch - '0') : 1;
  if(choice == 1){
    player.spr[0] = shipA[0]; player.spr[1] = shipA[1]; player.spr[2] = shipA[2];
    player.sw[0]= (int)strlen(shipA[0]); player.sw[1]= (int)strlen(shipA[1]); player.sw[2]= (int)strlen(shipA[2]);
    player.col = COL_CYAN; player.w = 7; player.h = 3; player.maxhp = player.hp = 6; player.fire_ms = 280;
  } else if(choice == 2){
    player.spr[0] = shipB[0]; player.spr[1] = shipB[1]; player.spr[2] = shipB[2];
    player.sw[0]= (int)strlen(shipB[0]); player.sw[1]= (int)strlen(shipB[1]); player.sw[2]= (int)strlen(shipB[2]);
    player.col = COL_GREEN; player.w = 7; player.h = 3; player.maxhp = player.hp = 4; player.fire_ms = 160;
  } else {
    player.spr[0] = shipC[0]; player.spr[1] = shipC[1]; player.spr[2] = shipC[2];
    player.sw[0]= (int)strlen(shipC[0]); player.sw[1]= (int)strlen(shipC[1]); player.sw[2]= (int)strlen(shipC[2]);
    player.col = COL_YELLOW; player.w = 7; player.h = 3; player.maxhp = player.hp = 10; player.fire_ms = 420;
  }
  player.x = (SCREEN_W - player.w) / 2; player.y = PLAY_H - player.h - 1; player.last_shot = 0;
}

/* load highscore */
static int read_highscore(const char *file) {
  FILE *f = fopen(file, "r");
  int best = 0;
  if(!f) return 0;
  fscanf(f, "%d", &best);
  fclose(f);
  return best;
}

/* main */
int main(void) {
  srand((unsigned)time(NULL));
#ifdef _WIN32
  enable_ansi_windows();
#else
  term_init();
#endif
  /* hide cursor and clear */
  printf("\x1b[2J\x1b[?25l"); fflush(stdout);

  init_stars();
  choose_ship();

  for(int i=0;i<MAX_BULLETS;i++) bullets[i].alive = 0;
  for(int i=0;i<MAX_EXPLOS;i++) expls[i].alive = 0;

  levelv = 1; score = 0; lives = 3;
  spawn_enemies(levelv);

  last_frame = now_ms();
  unsigned long fps_t0 = now_ms();
  int frames = 0;
  last_fps = 60.0f;

  const char *hs_file = "galaga_highscore.txt";
  int best_score = read_highscore(hs_file);

  while(!game_over) {
    unsigned long t0 = now_ms();
    unsigned long dt = (t0 > last_frame) ? (t0 - last_frame) : 1;
    last_frame = t0;

    /* input: collect all pending chars */
    int ch;
    while( (ch = read_input()) != -1 ) {
      if(ch == 'q' || ch == 'Q') { game_over = 1; break; }
      if(ch == 'p' || ch == 'P') { paused ^= 1; }
      if(ch == 'a' || ch == 'A' || ch == 'L') player.x -= 2;
      if(ch == 'd' || ch == 'D' || ch == 'R') player.x += 2;
      if(ch == ' '){
        unsigned long now = now_ms();
        if((int)(now - player.last_shot) >= player.fire_ms) {
          spawn_bullet(player.x + player.w/2.0f, player.y - 1.0f, -0.75f, COL_WHITE);
          player.last_shot = now;
        }
      }
    }

    /* clamp player */
    if(player.x < 1) player.x = 1;
    if(player.x > SCREEN_W - player.w - 1) player.x = SCREEN_W - player.w - 1;

    if(paused) {
      /* show paused minimal */
      printf("\x1b[H" COL_BOLD COL_YELLOW "PAUSED - press P to resume\n" COL_RESET);
      SLEEP_MS(100);
      continue;
    }

    /* world updates */
    update_stars((float)dt);
    update_enemies((float)dt);
    update_bullets((float)dt);
    update_explosions();

    /* level complete? */
    int any = 0;
    for(int i=0;i<enemy_count;i++) if(enemies[i].alive) { any = 1; break; }
    if(!any){
      levelv++; score += 200 * levelv;
      spawn_enemies(levelv);
      for(int i=0;i<MAX_BULLETS;i++) bullets[i].alive = 0;
    }

    /* render */
    frames++;
    unsigned long now = now_ms();
    if(now - fps_t0 >= 500){ last_fps = frames * 1000.0f / (now - fps_t0); fps_t0 = now; frames = 0; }
    render_frame((float)dt, last_fps);

    /* frame cap ~ 60 fps */
    unsigned long frame_dur = now_ms() - t0;
    if(frame_dur < 16) SLEEP_MS(16 - frame_dur);
  }

  /* cleanup */
  save_highscore("galaga_highscore.txt");
  printf("\x1b[H"); /* cursor home */
  printf(COL_BOLD COL_RED "=== GAME OVER ===\n" COL_RESET);
  printf("Score: %d   Best: %d   Level reached: %d\n", score, read_highscore("galaga_highscore.txt"), levelv);
  printf("Press ENTER to exit...\n");

  /* restore terminal */
#ifdef _WIN32
  printf("\x1b[?25h"); fflush(stdout);
#else
  term_restore();
  printf("\x1b[?25h"); fflush(stdout);
#endif
  getchar();
  return 0;
}
