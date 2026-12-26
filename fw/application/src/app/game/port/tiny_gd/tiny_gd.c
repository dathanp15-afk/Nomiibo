#include "../common/driver.h"
#include "spritebank.h"

#define GROUND_Y      56
#define DINO_X        18
#define DINO_SIZE     8
#define GRAVITY       3
#define JUMP_VEL     -22
#define MAX_FALL      24
#define MAX_OBS       4

// 8x8 Pixel T-Rex sprites (column-major, LSB = top pixel)
static const uint8_t DINO_RUN1[8] = {0x38, 0x30, 0x78, 0xFC, 0x7E, 0x1B, 0x9B, 0x0A};
static const uint8_t DINO_RUN2[8] = {0x38, 0xB0, 0x78, 0x7C, 0xFE, 0x1B, 0x1B, 0x0A};
static const uint8_t DINO_JUMP[8] = {0x38, 0x30, 0x78, 0xFC, 0xFC, 0x1B, 0x1B, 0x0A};
static const uint8_t DINO_DEAD[8] = {0x38, 0x30, 0x78, 0xFC, 0xFC, 0x1F, 0x1D, 0x0F};

// Cactus & Pterodactyl sprites
static const uint8_t CACTUS_SM[8] = {0x00, 0x38, 0x20, 0xFE, 0xFF, 0x10, 0x1C, 0x00};
static const uint8_t CACTUS_LG[8] = {0x3C, 0x20, 0xFF, 0xFF, 0x20, 0x3E, 0x00, 0x00};
static const uint8_t BIRD_1[8]    = {0x10, 0x18, 0x1C, 0x3E, 0x1C, 0x18, 0x10, 0x00};
static const uint8_t BIRD_2[8]    = {0x10, 0x18, 0x14, 0x3A, 0x14, 0x18, 0x10, 0x00};

// Compact 3x5 digits (0-9) for top HUD
static const uint8_t DIGITS[10][3] = {
  {0x1F, 0x11, 0x1F}, // 0
  {0x00, 0x1F, 0x00}, // 1
  {0x1D, 0x15, 0x17}, // 2
  {0x15, 0x15, 0x1F}, // 3
  {0x07, 0x04, 0x1F}, // 4
  {0x17, 0x15, 0x1D}, // 5
  {0x1F, 0x15, 0x1D}, // 6
  {0x01, 0x01, 0x1F}, // 7
  {0x1F, 0x15, 0x1F}, // 8
  {0x17, 0x15, 0x1F}  // 9
};

typedef struct {
  uint8_t active;
  int x;
  uint8_t y;
  uint8_t type; // 0 = small cactus, 1 = tall cactus, 2 = flying bird
} obstacle_t;

static obstacle_t obs[MAX_OBS];
static uint32_t rng_state = 0x5EED1234;
static uint16_t hi_score = 0;

static uint8_t next_rand(void) {
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return (uint8_t)(rng_state & 0xFF);
}

static void draw_hud_number(uint8_t *row_buf, uint8_t x_start, uint16_t val) {
  uint8_t d[4];
  d[0] = (val / 1000) % 10;
  d[1] = (val / 100) % 10;
  d[2] = (val / 10) % 10;
  d[3] = val % 10;
  for (uint8_t i = 0; i < 4; i++) {
    uint8_t base = x_start + i * 4;
    for (uint8_t c = 0; c < 3; c++) {
      if (base + c < 128) row_buf[base + c] |= (DIGITS[d[i]][c] << 1);
    }
  }
}

static void draw_frame(int dino_y, uint8_t on_ground, uint16_t score, uint8_t dead, uint16_t tick) {
  uint8_t hud_row[128];
  for (uint8_t i = 0; i < 128; i++) hud_row[i] = 0x00;

  // "HI" label + high score on left, current score on right
  hud_row[4] = 0x3E; hud_row[5] = 0x08; hud_row[6] = 0x3E; // H
  hud_row[8] = 0x3E;                                      // I
  draw_hud_number(hud_row, 13, hi_score);
  draw_hud_number(hud_row, 108, score);

  const uint8_t *dino_spr = DINO_JUMP;
  if (dead) dino_spr = DINO_DEAD;
  else if (on_ground) dino_spr = ((tick >> 2) & 1) ? DINO_RUN1 : DINO_RUN2;

  for (uint8_t page = 0; page < 8; page++) {
    JOY_OLED_data_start(page);
    int page_top = page * 8;
    int page_bot = page_top + 7;

    for (uint8_t x = 0; x < 128; x++) {
      uint8_t byte_out = 0x00;

      // Page 0: Score HUD
      if (page == 0) {
        byte_out |= hud_row[x];
      }

      // Page 7: Ground line + scrolling pebbles
      if (page == 7) {
        byte_out |= 0x01;
        uint8_t ground_pat = (x + tick * 3) & 15;
        if (ground_pat == 2 || ground_pat == 11) byte_out |= 0x04;
        if (ground_pat == 7) byte_out |= 0x08;
      }

      // Draw active obstacles (cacti & birds)
      for (uint8_t i = 0; i < MAX_OBS; i++) {
        if (!obs[i].active) continue;
        if (x >= obs[i].x && x < obs[i].x + 8) {
          int o_top = obs[i].y;
          int o_bot = o_top + 7;
          if (o_bot >= page_top && o_top <= page_bot) {
            uint8_t col = (uint8_t)(x - obs[i].x);
            uint8_t spr = 0x00;
            if (obs[i].type == 0) spr = CACTUS_SM[col];
            else if (obs[i].type == 1) spr = CACTUS_LG[col];
            else spr = ((tick >> 2) & 1) ? BIRD_1[col] : BIRD_2[col];

            int shift = o_top - page_top;
            if (shift == 0) byte_out |= spr;
            else if (shift > 0) byte_out |= (spr << shift);
            else byte_out |= (spr >> (-shift));
          }
        }
      }

      // Draw Dino
      if (x >= DINO_X && x < DINO_X + DINO_SIZE) {
        int p_top = dino_y;
        int p_bot = dino_y + 7;
        if (p_bot >= page_top && p_top <= page_bot) {
          uint8_t spr = dino_spr[x - DINO_X];
          int shift = p_top - page_top;
          if (shift == 0) byte_out |= spr;
          else if (shift > 0) byte_out |= (spr << shift);
          else byte_out |= (spr >> (-shift));
        }
      }

      // Flash top bar on crash
      if (dead && page == 0) {
        byte_out ^= 0xFF;
      }

      JOY_OLED_send(byte_out);
    }
    JOY_OLED_end();
  }
}

int tiny_gd_run(void) {
  JOY_init();

  while (1) {
    int dino_y_fp = (GROUND_Y - DINO_SIZE) * 4;
    int vel_y_fp = 0;
    uint8_t on_ground = 1;
    uint16_t score = 0;
    uint16_t tick = 0;
    uint8_t spawn_timer = 20;

    for (uint8_t i = 0; i < MAX_OBS; i++) obs[i].active = 0;

    // Wait for button press to start
    while (1) {
      rng_state += 13;
      draw_frame(dino_y_fp / 4, 1, 0, 0, 0);
      if (JOY_act_pressed()) {
        JOY_sound(130, 35);
        JOY_DLY_ms(140);
        break;
      }
      JOY_idle();
      if (JOY_exit()) return 0;
    }

    // Main Dino Run loop
    while (1) {
      rng_state++;
      tick++;

      // Speed scales gradually from 3 px/frame up to 6 px/frame
      int speed = 3 + (score / 150);
      if (speed > 6) speed = 6;

      // Jump on button press
      if (JOY_act_pressed() && on_ground) {
        vel_y_fp = JUMP_VEL;
        on_ground = 0;
        JOY_sound(160, 20);
      }

      // Apply gravity
      vel_y_fp += GRAVITY;
      if (vel_y_fp > MAX_FALL) vel_y_fp = MAX_FALL;
      dino_y_fp += vel_y_fp;

      int dino_y = dino_y_fp / 4;
      if (dino_y >= GROUND_Y - DINO_SIZE) {
        dino_y = GROUND_Y - DINO_SIZE;
        dino_y_fp = dino_y * 4;
        vel_y_fp = 0;
        on_ground = 1;
      } else {
        on_ground = 0;
      }

      // Spawn obstacles
      if (spawn_timer > 0) {
        spawn_timer--;
      } else {
        for (uint8_t i = 0; i < MAX_OBS; i++) {
          if (!obs[i].active) {
            obs[i].active = 1;
            obs[i].x = 128;
            uint8_t r = next_rand();
            if (score >= 100 && (r & 3) == 0) {
              // Flying bird (low enough to jump over cleanly)
              obs[i].type = 2;
              obs[i].y = GROUND_Y - 12;
            } else {
              obs[i].type = (r & 1); // 0 = small cactus, 1 = tall cactus
              obs[i].y = GROUND_Y - 8;
            }
            // Random gap between 22 and 44 ticks
            spawn_timer = 22 + (next_rand() % 22);
            break;
          }
        }
      }

      // Move obstacles & check collisions
      uint8_t crashed = 0;
      for (uint8_t i = 0; i < MAX_OBS; i++) {
        if (!obs[i].active) continue;
        obs[i].x -= speed;

        if (obs[i].x < -8) {
          obs[i].active = 0;
          continue;
        }

        // Forgiving hitbox check
        if (DINO_X + 6 > obs[i].x + 2 &&
            DINO_X + 2 < obs[i].x + 6 &&
            dino_y + 7 > obs[i].y + 2 &&
            dino_y + 1 < obs[i].y + 7) {
          crashed = 1;
        }
      }

      // Increment score every 2 frames
      if ((tick & 1) == 0 && score < 9999) {
        score++;
        if (score % 100 == 0) {
          JOY_sound(180, 30);
        }
      }

      if (crashed) {
        if (score > hi_score) hi_score = score;
        JOY_sound(60, 140);
        draw_frame(dino_y, on_ground, score, 1, tick);
        JOY_DLY_ms(550);
        break;
      }

      draw_frame(dino_y, on_ground, score, 0, tick);
      JOY_DLY_ms(22);
      JOY_idle();
      if (JOY_exit()) return 0;
    }
  }
}
