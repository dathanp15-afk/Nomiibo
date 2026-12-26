#include "tiny_gd.h"
#include "../common/driver.h"
#include "vfs.h"

#define GROUND_Y      56
#define DINO_X        18
#define DINO_SIZE     8
#define GRAVITY       3
#define JUMP_VEL     -22
#define MAX_FALL      24
#define MAX_OBS       4
#define HI_SAVE_PATH  "/dino_hi.bin"

// Standing & Jumping 8x8 T-Rex sprites
static const uint8_t DINO_RUN1[8]  = {0x38, 0x30, 0x78, 0xFC, 0x7E, 0x1B, 0x9B, 0x0A};
static const uint8_t DINO_RUN2[8]  = {0x38, 0xB0, 0x78, 0x7C, 0xFE, 0x1B, 0x1B, 0x0A};
static const uint8_t DINO_JUMP[8]  = {0x38, 0x30, 0x78, 0xFC, 0xFC, 0x1B, 0x1B, 0x0A};
static const uint8_t DINO_DEAD[8]  = {0x38, 0x30, 0x78, 0xFC, 0xFC, 0x1F, 0x1D, 0x0F};

// Low-profile Crouching 8x4 T-Rex sprites
static const uint8_t DINO_DUCK1[8] = {0x60, 0xE0, 0x70, 0xF0, 0x70, 0xD0, 0xB0, 0x20};
static const uint8_t DINO_DUCK2[8] = {0x60, 0xE0, 0xF0, 0x70, 0xF0, 0x50, 0xB0, 0x20};

// Cacti & Pterodactyl sprites
static const uint8_t CACTUS_SM[8]  = {0x00, 0x38, 0x20, 0xFE, 0xFF, 0x10, 0x1C, 0x00};
static const uint8_t CACTUS_LG[8]  = {0x3C, 0x20, 0xFF, 0xFF, 0x20, 0x3E, 0x00, 0x00};
static const uint8_t BIRD_1[8]     = {0x10, 0x18, 0x1C, 0x3E, 0x1C, 0x18, 0x10, 0x00};
static const uint8_t BIRD_2[8]     = {0x10, 0x18, 0x14, 0x3A, 0x14, 0x18, 0x10, 0x00};

static const uint8_t DINO_DIGITS[10][3] = {
  {0x1F, 0x11, 0x1F},
  {0x00, 0x1F, 0x00},
  {0x1D, 0x15, 0x17},
  {0x15, 0x15, 0x1F},
  {0x07, 0x04, 0x1F},
  {0x17, 0x15, 0x1D},
  {0x1F, 0x15, 0x1D},
  {0x01, 0x01, 0x1F},
  {0x1F, 0x15, 0x1F},
  {0x17, 0x15, 0x1F}
};

typedef struct {
  uint8_t active;
  int16_t x;
  int16_t y;
  uint8_t type;
} obstacle_t;

static obstacle_t obs[MAX_OBS];
static uint32_t rng_state = 0x5EED1234U;
static uint16_t hi_score = 0U;

static void load_hi_score(void) {
  vfs_driver_t *p_vfs = vfs_get_default();
  if (p_vfs == NULL) {
    return;
  }
  uint8_t buf[2] = {0U, 0U};
  int32_t read_len = p_vfs->read_file_data(HI_SAVE_PATH, buf, sizeof(buf));
  if (read_len == 2) {
    uint16_t loaded = (uint16_t)(((uint16_t)buf[0] << 8U) | (uint16_t)buf[1]);
    if (loaded <= 9999U) {
      hi_score = loaded;
    }
  }
}

static void save_hi_score(uint16_t val) {
  vfs_driver_t *p_vfs = vfs_get_default();
  if (p_vfs == NULL) {
    return;
  }
  uint8_t buf[2];
  buf[0] = (uint8_t)((val >> 8U) & 0xFFU);
  buf[1] = (uint8_t)(val & 0xFFU);
  (void)p_vfs->write_file_data(HI_SAVE_PATH, buf, sizeof(buf));
}

static uint8_t next_rand(void) {
  rng_state ^= rng_state << 13U;
  rng_state ^= rng_state >> 17U;
  rng_state ^= rng_state << 5U;
  return (uint8_t)(rng_state & 0xFFU);
}

static void draw_hud_number(uint8_t *row_buf, uint8_t x_start, uint16_t val) {
  uint8_t d[4];
  d[0] = (uint8_t)((val / 1000U) % 10U);
  d[1] = (uint8_t)((val / 100U) % 10U);
  d[2] = (uint8_t)((val / 10U) % 10U);
  d[3] = (uint8_t)(val % 10U);

  for (uint8_t i = 0U; i < 4U; i++) {
    uint8_t base = (uint8_t)(x_start + (uint8_t)(i * 4U));
    for (uint8_t c = 0U; c < 3U; c++) {
      uint8_t idx = (uint8_t)(base + c);
      if (idx < 128U) {
        row_buf[idx] = (uint8_t)(row_buf[idx] | (uint8_t)(DINO_DIGITS[d[i]][c] << 1U));
      }
    }
  }
}

static void draw_frame(int16_t dino_y, uint8_t on_ground, uint8_t ducking, uint16_t score, uint8_t dead, uint16_t tick) {
  uint8_t hud_row[128];
  for (uint8_t i = 0U; i < 128U; i++) {
    hud_row[i] = 0x00U;
  }

  hud_row[4] = 0x3EU;
  hud_row[5] = 0x08U;
  hud_row[6] = 0x3EU;
  hud_row[8] = 0x3EU;
  draw_hud_number(hud_row, 13U, hi_score);
  draw_hud_number(hud_row, 108U, score);

  const uint8_t *dino_spr = DINO_JUMP;
  if (dead != 0U) {
    dino_spr = DINO_DEAD;
  } else if (on_ground != 0U && ducking != 0U) {
    dino_spr = (((tick >> 2U) & 1U) != 0U) ? DINO_DUCK1 : DINO_DUCK2;
  } else if (on_ground != 0U) {
    dino_spr = (((tick >> 2U) & 1U) != 0U) ? DINO_RUN1 : DINO_RUN2;
  }

  for (uint8_t page = 0U; page < 8U; page++) {
    JOY_OLED_data_start(page);
    int16_t page_top = (int16_t)((int16_t)page * 8);
    int16_t page_bot = (int16_t)(page_top + 7);

    for (uint8_t x = 0U; x < 128U; x++) {
      uint8_t byte_out = 0x00U;
      int16_t sx = (int16_t)x;

      if (page == 0U) {
        byte_out = (uint8_t)(byte_out | hud_row[x]);
      }

      if (page == 7U) {
        byte_out = (uint8_t)(byte_out | 0x01U);
        uint8_t ground_pat = (uint8_t)((x + (uint8_t)(tick * 3U)) & 15U);
        if (ground_pat == 2U || ground_pat == 11U) {
          byte_out = (uint8_t)(byte_out | 0x04U);
        }
        if (ground_pat == 7U) {
          byte_out = (uint8_t)(byte_out | 0x08U);
        }
      }

      for (uint8_t i = 0U; i < MAX_OBS; i++) {
        if (obs[i].active == 0U) {
          continue;
        }
        if (sx >= obs[i].x && sx < (int16_t)(obs[i].x + 8)) {
          int16_t o_top = obs[i].y;
          int16_t o_bot = (int16_t)(o_top + 7);
          if (o_bot >= page_top && o_top <= page_bot) {
            uint8_t col = (uint8_t)(sx - obs[i].x);
            uint8_t spr = 0x00U;
            if (obs[i].type == 0U) {
              spr = CACTUS_SM[col];
            } else if (obs[i].type == 1U) {
              spr = CACTUS_LG[col];
            } else {
              spr = (((tick >> 2U) & 1U) != 0U) ? BIRD_1[col] : BIRD_2[col];
            }

            int16_t shift = (int16_t)(o_top - page_top);
            if (shift == 0) {
              byte_out = (uint8_t)(byte_out | spr);
            } else if (shift > 0) {
              byte_out = (uint8_t)(byte_out | (uint8_t)(spr << (uint8_t)shift));
            } else {
              byte_out = (uint8_t)(byte_out | (uint8_t)(spr >> (uint8_t)(-shift)));
            }
          }
        }
      }

      if (sx >= DINO_X && sx < (DINO_X + DINO_SIZE)) {
        int16_t p_top = dino_y;
        int16_t p_bot = (int16_t)(dino_y + 7);
        if (p_bot >= page_top && p_top <= page_bot) {
          uint8_t col = (uint8_t)(sx - DINO_X);
          uint8_t spr = dino_spr[col];
          int16_t shift = (int16_t)(p_top - page_top);
          if (shift == 0) {
            byte_out = (uint8_t)(byte_out | spr);
          } else if (shift > 0) {
            byte_out = (uint8_t)(byte_out | (uint8_t)(spr << (uint8_t)shift));
          } else {
            byte_out = (uint8_t)(byte_out | (uint8_t)(spr >> (uint8_t)(-shift)));
          }
        }
      }

      if (dead != 0U && page == 0U) {
        byte_out = (uint8_t)(byte_out ^ 0xFFU);
      }

      JOY_OLED_send(byte_out);
    }
    JOY_OLED_end();
  }
}

int tiny_gd_run(void) {
  JOY_init();
  load_hi_score();

  while (1) {
    int16_t dino_y_fp = (int16_t)((GROUND_Y - DINO_SIZE) * 4);
    int16_t vel_y_fp = 0;
    uint8_t on_ground = 1U;
    uint8_t ducking = 0U;
    uint16_t score = 0U;
    uint16_t tick = 0U;
    uint8_t spawn_timer = 20U;

    for (uint8_t i = 0U; i < MAX_OBS; i++) {
      obs[i].active = 0U;
    }

    while (1) {
      rng_state += 13U;
      draw_frame((int16_t)(dino_y_fp / 4), 1U, 0U, 0U, 0U, 0U);
      if (JOY_act_pressed() || JOY_left_pressed()) {
        JOY_sound(130, 35);
        JOY_DLY_ms(140);
        break;
      }
      JOY_idle();
      if (JOY_exit()) {
        return 0;
      }
    }

    while (1) {
      rng_state++;
      tick++;

      int16_t speed = (int16_t)(3 + (int16_t)(score / 150U));
      if (speed > 6) {
        speed = 6;
      }

      uint8_t jump_btn = (uint8_t)(JOY_act_pressed() || JOY_left_pressed());
      uint8_t duck_btn = (uint8_t)(JOY_right_pressed() ? 1U : 0U);

      if (jump_btn != 0U && on_ground != 0U) {
        vel_y_fp = JUMP_VEL;
        on_ground = 0U;
        ducking = 0U;
        JOY_sound(160, 20);
      }

      if (duck_btn != 0U) {
        if (on_ground == 0U && vel_y_fp < 14) {
          vel_y_fp = 14;
        }
        ducking = 1U;
      } else {
        ducking = 0U;
      }

      vel_y_fp = (int16_t)(vel_y_fp + GRAVITY);
      if (vel_y_fp > MAX_FALL) {
        vel_y_fp = MAX_FALL;
      }
      dino_y_fp = (int16_t)(dino_y_fp + vel_y_fp);

      int16_t dino_y = (int16_t)(dino_y_fp / 4);
      if (dino_y >= (GROUND_Y - DINO_SIZE)) {
        dino_y = (int16_t)(GROUND_Y - DINO_SIZE);
        dino_y_fp = (int16_t)(dino_y * 4);
        vel_y_fp = 0;
        on_ground = 1U;
      } else {
        on_ground = 0U;
      }

      if (spawn_timer > 0U) {
        spawn_timer--;
      } else {
        for (uint8_t i = 0U; i < MAX_OBS; i++) {
          if (obs[i].active == 0U) {
            obs[i].active = 1U;
            obs[i].x = 128;
            uint8_t r = next_rand();
            if (score >= 80U && (r & 3U) == 0U) {
              obs[i].type = 2U;
              obs[i].y = ((r & 4U) != 0U) ? (int16_t)(GROUND_Y - 13) : (int16_t)(GROUND_Y - 10);
            } else {
              obs[i].type = (uint8_t)(r & 1U);
              obs[i].y = (int16_t)(GROUND_Y - 8);
            }
            spawn_timer = (uint8_t)(22U + (next_rand() % 22U));
            break;
          }
        }
      }

      int16_t hit_top = (int16_t)(dino_y + ((on_ground != 0U && ducking != 0U) ? 4 : 1));
      int16_t hit_bot = (int16_t)(dino_y + 7);

      uint8_t crashed = 0U;
      for (uint8_t i = 0U; i < MAX_OBS; i++) {
        if (obs[i].active == 0U) {
          continue;
        }
        obs[i].x = (int16_t)(obs[i].x - speed);

        if (obs[i].x < -8) {
          obs[i].active = 0U;
          continue;
        }

        if ((DINO_X + 6) > (obs[i].x + 2) &&
            (DINO_X + 2) < (obs[i].x + 6) &&
            hit_bot > (obs[i].y + 2) &&
            hit_top < (obs[i].y + 6)) {
          crashed = 1U;
        }
      }

      if ((tick & 1U) == 0U && score < 9999U) {
        score++;
        if (score > hi_score) {
          hi_score = score;
        }
        if ((score % 100U) == 0U) {
          JOY_sound(180, 30);
        }
      }

      if (crashed != 0U) {
        save_hi_score(hi_score);
        JOY_sound(60, 140);
        draw_frame(dino_y, on_ground, ducking, score, 1U, tick);
        JOY_DLY_ms(550);
        break;
      }

      draw_frame(dino_y, on_ground, ducking, score, 0U, tick);
      JOY_DLY_ms(22);
      JOY_idle();
      if (JOY_exit()) {
        save_hi_score(hi_score);
        return 0;
      }
    }
  }
}
