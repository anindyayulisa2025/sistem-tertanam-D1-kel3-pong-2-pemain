#include "hal.h"

/* Konstanta arena (layar 160 x 120) */
#define ARENA_TOP    14
#define ARENA_BOT    SCREEN_H
#define PADDLE_W     3
#define PADDLE_H     20
#define PADDLE_L_X   6
#define PADDLE_R_X   (SCREEN_W - 6 - PADDLE_W)
#define PADDLE_SPEED 2
#define BALL_SIZE    3
#define WIN_SCORE    7

/* Skala fixed-point x16 untuk gerakan bola yang halus tanpa float */
#define FP_SHIFT     4
#define FP_ONE       (1 << FP_SHIFT)

typedef enum {
    STATE_MENU,
    STATE_PLAY,
    STATE_GAMEOVER
} GameState;

static GameState state;
static int ai_mode;           /* 0 = 2 Pemain, 1 = 1 Pemain vs AI */
static int score_l, score_r;
static int pad_l_y, pad_r_y;

/* Posisi & kecepatan bola dalam satuan fixed-point (x16) */
static int ball_x, ball_y;
static int ball_vx, ball_vy;
static int base_speed;
static int serve_timer;
static int flash_timer;
static int winner;            /* 1 = Kiri menang, 2 = Kanan/AI menang */

static int clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void reset_ball(int dir_to_right) {
    ball_x = ((SCREEN_W - BALL_SIZE) / 2) << FP_SHIFT;
    ball_y = (((ARENA_TOP + ARENA_BOT - BALL_SIZE) / 2)) << FP_SHIFT;
    base_speed = 24; /* 1.5 piksel/frame */
    ball_vx = dir_to_right ? base_speed : -base_speed;
    /* Variasi arah vertikal awal dari rand16() */
    int r = (int)(rand16() & 3);
    ball_vy = (r == 0) ? -12 : (r == 1) ? 12 : (r == 2) ? -8 : 8;
    serve_timer = 35; /* Jeda singkat sebelum bola meluncur */
}

static void start_match(int use_ai) {
    ai_mode = use_ai;
    score_l = 0;
    score_r = 0;
    pad_l_y = (ARENA_TOP + ARENA_BOT - PADDLE_H) / 2;
    pad_r_y = (ARENA_TOP + ARENA_BOT - PADDLE_H) / 2;
    flash_timer = 0;
    winner = 0;
    score_show(score_l, score_r);
    led_set(0);
    reset_ball((rand16() & 1) ? 1 : 0);
    state = STATE_PLAY;
}

static void update_menu(void) {
    score_show(0, 0);
    if (key_pressed(KEY_1)) {
        start_match(1);
    } else if (key_pressed(KEY_2) || key_pressed(KEY_SPACE) || key_pressed(KEY_ENTER)) {
        start_match(0);
    }
}

static void update_play(void) {
    if (flash_timer > 0) {
        flash_timer--;
        if (flash_timer == 0) led_set(0);
    }

    /* Gerak raket kiri (W / S) */
    if (key_down(KEY_W)) pad_l_y -= PADDLE_SPEED;
    if (key_down(KEY_S)) pad_l_y += PADDLE_SPEED;
    pad_l_y = clamp(pad_l_y, ARENA_TOP + 1, ARENA_BOT - PADDLE_H - 1);

    /* Gerak raket kanan (Panah Atas/Bawah atau AI sederhana) */
    if (ai_mode) {
        int ball_cy = (ball_y >> FP_SHIFT) + (BALL_SIZE / 2);
        int pad_cy  = pad_r_y + (PADDLE_H / 2);
        /* AI hanya aktif mengejar saat bola bergerak ke arahnya */
        if (ball_vx > 0) {
            if (ball_cy < pad_cy - 2) pad_r_y -= 1;
            else if (ball_cy > pad_cy + 2) pad_r_y += 1;
        }
    } else {
        if (key_down(KEY_UP) || key_down(KEY_KP8))   pad_r_y -= PADDLE_SPEED;
        if (key_down(KEY_DOWN) || key_down(KEY_KP2)) pad_r_y += PADDLE_SPEED;
    }
    pad_r_y = clamp(pad_r_y, ARENA_TOP + 1, ARENA_BOT - PADDLE_H - 1);

    /* Jeda sebelum servis dimulai */
    if (serve_timer > 0) {
        serve_timer--;
        return;
    }

    /* Update posisi bola */
    ball_x += ball_vx;
    ball_y += ball_vy;

    int bx = ball_x >> FP_SHIFT;
    int by = ball_y >> FP_SHIFT;

    /* Pantulan dinding atas dan bawah */
    if (by <= ARENA_TOP + 1) {
        by = ARENA_TOP + 1;
        ball_y = by << FP_SHIFT;
        if (ball_vy < 0) ball_vy = -ball_vy;
    } else if (by + BALL_SIZE >= ARENA_BOT - 1) {
        by = ARENA_BOT - 1 - BALL_SIZE;
        ball_y = by << FP_SHIFT;
        if (ball_vy > 0) ball_vy = -ball_vy;
    }

    /* Tumbukan dengan raket kiri */
    if (ball_vx < 0 &&
        bx <= PADDLE_L_X + PADDLE_W &&
        bx + BALL_SIZE >= PADDLE_L_X &&
        by + BALL_SIZE >= pad_l_y &&
        by <= pad_l_y + PADDLE_H) {

        bx = PADDLE_L_X + PADDLE_W;
        ball_x = bx << FP_SHIFT;

        /* Bola makin cepat setiap mengenai raket (maks 4.5 px/frame = 72) */
        if (base_speed < 72) base_speed += 3;
        ball_vx = base_speed;

        /* Sudut pantulan bergantung titik kena pada raket */
        int hit_offset = (by + BALL_SIZE / 2) - (pad_l_y + PADDLE_H / 2);
        ball_vy = hit_offset * 3;
        ball_vy = clamp(ball_vy, -40, 40);
    }

    /* Tumbukan dengan raket kanan */
    if (ball_vx > 0 &&
        bx + BALL_SIZE >= PADDLE_R_X &&
        bx <= PADDLE_R_X + PADDLE_W &&
        by + BALL_SIZE >= pad_r_y &&
        by <= pad_r_y + PADDLE_H) {

        bx = PADDLE_R_X - BALL_SIZE;
        ball_x = bx << FP_SHIFT;

        if (base_speed < 72) base_speed += 3;
        ball_vx = -base_speed;

        int hit_offset = (by + BALL_SIZE / 2) - (pad_r_y + PADDLE_H / 2);
        ball_vy = hit_offset * 3;
        ball_vy = clamp(ball_vy, -40, 40);
    }

    /* Cek skor (bola keluar batas kiri atau kanan) */
    if (bx < 0) {
        score_r++;
        score_show(score_l, score_r);
        flash_timer = 8;
        led_set(0x00FF);
        if (score_r >= WIN_SCORE) {
            winner = 2;
            state = STATE_GAMEOVER;
        } else {
            reset_ball(0);
        }
    } else if (bx + BALL_SIZE > SCREEN_W) {
        score_l++;
        score_show(score_l, score_r);
        flash_timer = 8;
        led_set(0x7F00);
        if (score_l >= WIN_SCORE) {
            winner = 1;
            state = STATE_GAMEOVER;
        } else {
            reset_ball(1);
        }
    }
}

static void update_gameover(void) {
    /* Tekan Spasi atau Enter untuk main lagi tanpa reset board */
    if (key_pressed(KEY_SPACE) || key_pressed(KEY_ENTER)) {
        start_match(ai_mode);
    } else if (key_pressed(KEY_ESC) || key_pressed(KEY_M)) {
        state = STATE_MENU;
    }
}

static void draw_menu(void) {
    fb_clear(COLOR_BLACK);
    fb_frame(4, 4, SCREEN_W - 8, SCREEN_H - 8, COLOR_CYAN);

    const char *title = "PONG RV32";
    fb_text_big((SCREEN_W - fb_text_width(title, 2)) / 2, 18, title, COLOR_YELLOW, 2);

    fb_text(18, 46, "1 : 1P VS AI", COLOR_GREEN);
    fb_text(18, 56, "2 : 2P LOKAL", COLOR_WHITE);

    fb_text(18, 74, "P1: W / S", COLOR_CYAN);
    fb_text(18, 84, "P2: PANAH ATAS/BAWAH", COLOR_ORANGE);
    fb_text(18, 98, "SKOR MENANG: 7", COLOR_GRAY);
}

static void draw_play(void) {
    /* Efek kilat latar belakang singkat saat poin tercipta */
    fb_clear((flash_timer > 4) ? COLOR_DARKGRAY : COLOR_BLACK);

    /* Header skor & mode */
    fb_number(52, 4, score_l, COLOR_CYAN);
    fb_text(78, 4, "-", COLOR_GRAY);
    fb_number(102, 4, score_r, COLOR_ORANGE);
    fb_text(6, 4, ai_mode ? "1P-AI" : "2P", COLOR_GRAY);

    /* Garis batas atas dan bawah arena */
    fb_rect(0, ARENA_TOP, SCREEN_W, 1, COLOR_WHITE);
    fb_rect(0, ARENA_BOT - 1, SCREEN_W, 1, COLOR_WHITE);

    /* Garis tengah putus-putus */
    for (int y = ARENA_TOP + 3; y < ARENA_BOT - 3; y += 6) {
        fb_rect(SCREEN_W / 2, y, 1, 3, COLOR_DARKGRAY);
    }

    /* Raket kiri (Cyan) & kanan (Oranye) */
    fb_rect(PADDLE_L_X, pad_l_y, PADDLE_W, PADDLE_H, COLOR_CYAN);
    fb_rect(PADDLE_R_X, pad_r_y, PADDLE_W, PADDLE_H, COLOR_ORANGE);

    /* Bola (berkedip saat jeda servis) */
    if (serve_timer == 0 || ((serve_timer >> 2) & 1)) {
        fb_rect(ball_x >> FP_SHIFT, ball_y >> FP_SHIFT, BALL_SIZE, BALL_SIZE, COLOR_WHITE);
    }
}

static void draw_gameover(void) {
    fb_clear(COLOR_BLACK);
    fb_frame(6, 6, SCREEN_W - 12, SCREEN_H - 12, COLOR_YELLOW);

    const char *go = "GAME OVER";
    fb_text_big((SCREEN_W - fb_text_width(go, 2)) / 2, 18, go, COLOR_RED, 2);

    const char *win_txt = (winner == 1) ? "PEMAIN 1 MENANG!" :
                          (ai_mode ? "KOMPUTER MENANG!" : "PEMAIN 2 MENANG!");
    uint8_t win_col = (winner == 1) ? COLOR_CYAN : COLOR_ORANGE;
    fb_text((SCREEN_W - fb_text_width(win_txt, 1)) / 2, 45, win_txt, win_col);

    /* Tampilkan skor akhir */
    fb_number(62, 62, score_l, COLOR_CYAN);
    fb_text(78, 62, ":", COLOR_WHITE);
    fb_number(92, 62, score_r, COLOR_ORANGE);

    fb_text(16, 84, "SPASI/ENTER: MAIN LAGI", COLOR_GREEN);
    fb_text(16, 96, "M / ESC    : MENU MODE", COLOR_GRAY);
}

int main(void) {
    hal_init();
    state = STATE_MENU;

    while (1) {
        wait_vsync();

        if (state == STATE_MENU) {
            update_menu();
            draw_menu();
        } else if (state == STATE_PLAY) {
            update_play();
            draw_play();
        } else {
            update_gameover();
            draw_gameover();
        }
    }
    return 0;
}
