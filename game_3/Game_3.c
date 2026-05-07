#include "Game_3.h"
#include "InputHandler.h"
#include "Menu.h"
#include "LCD.h"
#include "PWM.h"
#include "Buzzer.h"
#include "Joystick.h"
#include "stm32l4xx_hal.h"
#include "main.h"
#include "rng.h"

#include <stdio.h>
#include <stdlib.h>

extern ST7789V2_cfg_t cfg0;
extern PWM_cfg_t pwm_cfg;
extern Buzzer_cfg_t buzzer_cfg;
extern Joystick_cfg_t joystick_cfg;
extern Joystick_t joystick_data;
extern RNG_HandleTypeDef hrng;
extern ADC_HandleTypeDef hadc1;


// Potentiometer on PA6 controls the buzzer volume
static uint8_t Game3_Pot_GetVolume(void)
{
    ADC_ChannelConfTypeDef sConfig = {0};
    uint32_t adc_sum = 0;
    uint32_t adc_value = 0;

    sConfig.Channel = ADC_CHANNEL_11;   // PA6
    sConfig.Rank = ADC_REGULAR_RANK_1;
    sConfig.SamplingTime = ADC_SAMPLETIME_247CYCLES_5;
    sConfig.SingleDiff = ADC_SINGLE_ENDED;
    sConfig.OffsetNumber = ADC_OFFSET_NONE;
    sConfig.Offset = 0;

    HAL_ADC_ConfigChannel(&hadc1, &sConfig);

    // Average a few readings so the volume feels smoother
    for (int i = 0; i < 10; i++) {
        HAL_ADC_Start(&hadc1);

        if (HAL_ADC_PollForConversion(&hadc1, 10) == HAL_OK) {
            adc_sum += HAL_ADC_GetValue(&hadc1);
        }

        HAL_ADC_Stop(&hadc1);
    }

    adc_value = adc_sum / 10;

    uint8_t volume = (adc_value * 100) / 4095;

    // Very low values become fully mute
    if (volume < 8) {
        volume = 0;
    }

    return volume;
}


// Plays a buzzer tone using the potentiometer value
static void Game3_BuzzerTone(uint16_t freq)
{
    if (freq == 0) {
        __HAL_TIM_SET_COMPARE(buzzer_cfg.htim, buzzer_cfg.channel, 0);
        return;
    }

    uint8_t volume = Game3_Pot_GetVolume();

    if (volume == 0) {
        __HAL_TIM_SET_COMPARE(buzzer_cfg.htim, buzzer_cfg.channel, 0);
        return;
    }

    uint32_t period = buzzer_cfg.tick_freq_hz / freq;

    if (period < 2) {
        period = 2;
    }

    __HAL_TIM_SET_AUTORELOAD(buzzer_cfg.htim, period - 1);

    uint32_t compare = ((period / 2) * volume) / 100;
    __HAL_TIM_SET_COMPARE(buzzer_cfg.htim, buzzer_cfg.channel, compare);

    HAL_TIM_PWM_Start(buzzer_cfg.htim, buzzer_cfg.channel);
}


// Turns the buzzer off
static void Game3_BuzzerOff(void)
{
    __HAL_TIM_SET_COMPARE(buzzer_cfg.htim, buzzer_cfg.channel, 0);
}


#define GAME3_FRAME_TIME_MS 35
#define SCREEN_H 240

#define NOTE_C5 523
#define NOTE_D5 587
#define NOTE_E5 659
#define NOTE_F5 698
#define NOTE_G5 784
#define NOTE_A5 880
#define NOTE_B5 988
#define NOTE_C6 1047

#define LANE0_X 40
#define LANE1_X 120
#define LANE2_X 200

#define PLAYER_BASE_Y 195
#define PLAYER_W 18
#define PLAYER_H 30

#define BUS_W 28
#define BUS_H 38
#define COIN_R 5
#define LOW_OBS_W 22
#define LOW_OBS_H 10

#define ROAD_DASH_HEIGHT 16
#define ROAD_DASH_GAP 14

#define JUMP_START_VEL -16
#define JUMP_GRAVITY 2
#define JUMP_CLEARANCE -20

#define MAX_BUSES 3
#define MAX_COINS 5
#define MAX_LOW_OBS 3

#define GREEN_LED_PORT GPIOA
#define GREEN_LED_PIN  GPIO_PIN_5


// Different screens used in the runner game
typedef enum {
    RUNNER_MENU = 0,
    RUNNER_COUNTDOWN,
    RUNNER_PLAYING,
    RUNNER_GAME_OVER
} RunnerState_t;


// Difficulty options for the game
typedef enum {
    DIFF_EASY = 0,
    DIFF_MEDIUM,
    DIFF_HARD
} Difficulty_t;


// Player details
typedef struct {
    int lane;
    int x;
    int y;
    int jump_y_offset;
    int is_jumping;
    int jump_velocity;
} Player_t;


// Bus obstacle details
typedef struct {
    int lane;
    int x;
    int y;
    uint8_t active;
} Bus_t;


// Coin details
typedef struct {
    int lane;
    int x;
    int y;
    uint8_t active;
} Coin_t;


// Low obstacle details
typedef struct {
    int lane;
    int x;
    int y;
    uint8_t active;
} LowObstacle_t;


// Main game data stored in one structure
typedef struct {
    RunnerState_t state;
    Difficulty_t difficulty;

    Player_t player;
    Bus_t buses[MAX_BUSES];
    Coin_t coins[MAX_COINS];
    LowObstacle_t low_obs[MAX_LOW_OBS];

    uint32_t score;
    uint32_t high_score;
    uint32_t start_time;
    uint32_t time_played;

    int speed;
    int base_speed;
    int max_speed;

    int spawn_timer;
    int coin_timer;
    int low_obs_timer;
    int road_offset;

    uint8_t move_lock;
    uint8_t jump_lock;
    uint8_t menu_lock;

    int countdown_value;
    uint32_t countdown_tick;
} RunnerGame_t;


static RunnerGame_t game;
static uint32_t saved_high_score = 0;

static uint8_t music_index = 0;
static uint32_t music_tick = 0;

static uint8_t green_blink_state = 0;
static uint32_t green_blink_tick = 0;

static uint8_t red_blink_state = 0;
static uint32_t red_blink_tick = 0;

static uint8_t coin_flash_active = 0;
static uint32_t coin_flash_tick = 0;


// Music used on the start menu
static const uint16_t menu_music[] = {
    NOTE_C5, NOTE_E5, NOTE_G5, NOTE_E5,
    NOTE_D5, NOTE_F5, NOTE_A5, NOTE_F5
};


// Music used while playing
static const uint16_t play_music[] = {
    NOTE_E5, NOTE_G5, NOTE_A5, NOTE_G5,
    NOTE_E5, NOTE_G5, NOTE_B5, NOTE_A5,
    NOTE_D5, NOTE_F5, NOTE_A5, NOTE_F5,
    NOTE_E5, NOTE_G5, NOTE_C6, NOTE_B5
};


// Music used on the game over screen
static const uint16_t over_music[] = {
    NOTE_A5, NOTE_F5, NOTE_E5, NOTE_C5
};


// Converts the lane number into the x position on the LCD
static int lane_to_x(int lane)
{
    if (lane == 0) return LANE0_X;
    if (lane == 1) return LANE1_X;

    return LANE2_X;
}


// Gets a random number from the STM32 RNG
static uint32_t get_random_u32(void)
{
    uint32_t rnd = 0;

    HAL_RNG_GenerateRandomNumber(&hrng, &rnd);

    return rnd;
}


// Shows the selected difficulty as text
static const char* diff_name(Difficulty_t d)
{
    if (d == DIFF_EASY) return "EASY";
    if (d == DIFF_MEDIUM) return "MED";

    return "HARD";
}


// Small beep used for jumps, coins and countdown
static void beep(uint16_t freq, uint16_t delay_ms)
{
    Game3_BuzzerTone(freq);
    HAL_Delay(delay_ms);
    Game3_BuzzerOff();
}


// LED setting for the menu screen
static void led_menu(void)
{
    PWM_SetDuty(&pwm_cfg, 0);
    HAL_GPIO_WritePin(GREEN_LED_PORT, GREEN_LED_PIN, GPIO_PIN_SET);
}


// LED setting while the countdown is running
static void led_countdown(void)
{
    PWM_SetDuty(&pwm_cfg, 0);
    HAL_GPIO_WritePin(GREEN_LED_PORT, GREEN_LED_PIN, GPIO_PIN_SET);
}


// Green LED blinks faster when the game speed increases
static void led_playing(RunnerGame_t *g)
{
    uint32_t now = HAL_GetTick();
    uint32_t interval = 400 - (g->speed * 20);

    if (interval < 80) interval = 80;

    PWM_SetDuty(&pwm_cfg, 0);

    // Flash the green LED when a coin is collected
    if (coin_flash_active) {
        HAL_GPIO_WritePin(GREEN_LED_PORT, GREEN_LED_PIN, GPIO_PIN_SET);

        if (now - coin_flash_tick > 80) {
            coin_flash_active = 0;
        }

        return;
    }

    if (now - green_blink_tick > interval) {
        green_blink_tick = now;
        green_blink_state = !green_blink_state;

        HAL_GPIO_WritePin(GREEN_LED_PORT,
                          GREEN_LED_PIN,
                          green_blink_state ? GPIO_PIN_SET : GPIO_PIN_RESET);
    }
}


// Red LED effect for game over
static void led_game_over(void)
{
    uint32_t now = HAL_GetTick();

    HAL_GPIO_WritePin(GREEN_LED_PORT, GREEN_LED_PIN, GPIO_PIN_RESET);

    if (now - red_blink_tick > 150) {
        red_blink_tick = now;
        red_blink_state = !red_blink_state;

        PWM_SetDuty(&pwm_cfg, red_blink_state ? 100 : 0);
    }
}


// Chooses the correct LED effect for the current game screen
static void update_leds(RunnerGame_t *g)
{
    if (g->state == RUNNER_MENU) {
        led_menu();
    }
    else if (g->state == RUNNER_COUNTDOWN) {
        led_countdown();
    }
    else if (g->state == RUNNER_PLAYING) {
        led_playing(g);
    }
    else {
        led_game_over();
    }
}


// Updates the background music depending on the game state
static void update_music(RunnerGame_t *g)
{
    const uint16_t *song;
    uint8_t length;
    uint16_t delay;

    if (g->state == RUNNER_MENU) {
        song = menu_music;
        length = 8;
        delay = 140;
    }
    else if (g->state == RUNNER_PLAYING) {
        song = play_music;
        length = 16;
        delay = 90;
    }
    else if (g->state == RUNNER_GAME_OVER) {
        song = over_music;
        length = 4;
        delay = 190;
    }
    else {
        return;
    }

    if (HAL_GetTick() - music_tick >= delay) {
        Game3_BuzzerTone(song[music_index]);

        music_tick = HAL_GetTick();
        music_index++;

        if (music_index >= length) {
            music_index = 0;
        }
    }
}


// Sets speed limits based on the chosen difficulty
static void set_difficulty(RunnerGame_t *g)
{
    if (g->difficulty == DIFF_EASY) {
        g->base_speed = 3;
        g->max_speed = 7;
    }
    else if (g->difficulty == DIFF_MEDIUM) {
        g->base_speed = 4;
        g->max_speed = 10;
    }
    else {
        g->base_speed = 6;
        g->max_speed = 14;
    }
}


// Resets the game values before a new run starts
static void reset_game(RunnerGame_t *g)
{
    int i;

    set_difficulty(g);

    g->player.lane = 1;
    g->player.x = lane_to_x(1);
    g->player.y = PLAYER_BASE_Y;
    g->player.jump_y_offset = 0;
    g->player.is_jumping = 0;
    g->player.jump_velocity = 0;

    for (i = 0; i < MAX_BUSES; i++) g->buses[i].active = 0;
    for (i = 0; i < MAX_COINS; i++) g->coins[i].active = 0;
    for (i = 0; i < MAX_LOW_OBS; i++) g->low_obs[i].active = 0;

    g->score = 0;
    g->start_time = 0;
    g->time_played = 0;
    g->speed = g->base_speed;

    g->move_lock = 0;
    g->jump_lock = 0;
    g->road_offset = 0;

    g->countdown_value = 3;
    g->countdown_tick = 0;

    if (g->difficulty == DIFF_EASY) {
        g->spawn_timer = 30;
        g->coin_timer = 24;
        g->low_obs_timer = 45;
    }
    else if (g->difficulty == DIFF_MEDIUM) {
        g->spawn_timer = 22;
        g->coin_timer = 22;
        g->low_obs_timer = 34;
    }
    else {
        g->spawn_timer = 16;
        g->coin_timer = 18;
        g->low_obs_timer = 26;
    }
}


// First setup when Game 3 is opened
static void init_game(RunnerGame_t *g)
{
    g->state = RUNNER_MENU;
    g->difficulty = DIFF_MEDIUM;
    g->high_score = saved_high_score;
    g->menu_lock = 0;

    reset_game(g);

    music_index = 0;
    music_tick = 0;

    green_blink_state = 0;
    green_blink_tick = 0;

    red_blink_state = 0;
    red_blink_tick = 0;

    coin_flash_active = 0;
}


// Checks if a lane already has an object near the top
static int lane_busy(RunnerGame_t *g, int lane)
{
    int i;

    for (i = 0; i < MAX_BUSES; i++) {
        if (g->buses[i].active && g->buses[i].lane == lane && g->buses[i].y < 70) return 1;
    }

    for (i = 0; i < MAX_LOW_OBS; i++) {
        if (g->low_obs[i].active && g->low_obs[i].lane == lane && g->low_obs[i].y < 70) return 1;
    }

    return 0;
}


// Spawns a bus obstacle
static void spawn_bus(RunnerGame_t *g)
{
    int i;
    int lane;

    for (i = 0; i < MAX_BUSES; i++) {
        if (!g->buses[i].active) {
            lane = get_random_u32() % 3;

            if (lane_busy(g, lane)) return;

            g->buses[i].lane = lane;
            g->buses[i].x = lane_to_x(lane);
            g->buses[i].y = -BUS_H;
            g->buses[i].active = 1;

            return;
        }
    }
}


// Spawns a coin
static void spawn_coin(RunnerGame_t *g)
{
    int i;
    int lane;

    for (i = 0; i < MAX_COINS; i++) {
        if (!g->coins[i].active) {
            lane = get_random_u32() % 3;

            g->coins[i].lane = lane;
            g->coins[i].x = lane_to_x(lane);
            g->coins[i].y = -20;
            g->coins[i].active = 1;

            return;
        }
    }
}


// Spawns a low obstacle
static void spawn_low_obstacle(RunnerGame_t *g)
{
    int i;
    int lane;

    for (i = 0; i < MAX_LOW_OBS; i++) {
        if (!g->low_obs[i].active) {
            lane = get_random_u32() % 3;

            if (lane_busy(g, lane)) return;

            g->low_obs[i].lane = lane;
            g->low_obs[i].x = lane_to_x(lane);
            g->low_obs[i].y = -LOW_OBS_H;
            g->low_obs[i].active = 1;

            return;
        }
    }
}


// Simple rectangle collision check
static uint8_t collision_rect(int ax, int ay, int aw, int ah,
                              int bx, int by, int bw, int bh)
{
    int a_left = ax - aw / 2;
    int a_right = ax + aw / 2;
    int a_top = ay - ah / 2;
    int a_bottom = ay + ah / 2;

    int b_left = bx - bw / 2;
    int b_right = bx + bw / 2;
    int b_top = by - bh / 2;
    int b_bottom = by + bh / 2;

    if (a_right < b_left) return 0;
    if (a_left > b_right) return 0;
    if (a_bottom < b_top) return 0;
    if (a_top > b_bottom) return 0;

    return 1;
}


// Checks if the player hits a bus
static uint8_t player_hits_bus(Player_t *p, Bus_t *b)
{
    int py = p->y + p->jump_y_offset;

    return collision_rect(p->x, py, PLAYER_W, PLAYER_H,
                          b->x, b->y, BUS_W, BUS_H);
}


// Checks if the player collects a coin
static uint8_t player_hits_coin(Player_t *p, Coin_t *c)
{
    int py = p->y + p->jump_y_offset;

    return collision_rect(p->x, py, PLAYER_W, PLAYER_H,
                          c->x, c->y, COIN_R * 2, COIN_R * 2);
}


// Checks if the player hits a low obstacle
static uint8_t player_hits_low(Player_t *p, LowObstacle_t *o)
{
    if (p->lane != o->lane) return 0;
    if (o->y < 180 || o->y > 215) return 0;
    if (p->jump_y_offset <= JUMP_CLEARANCE) return 0;

    return 1;
}


// Handles the jump movement
static void update_jump(Player_t *p)
{
    if (!p->is_jumping) return;

    p->jump_y_offset += p->jump_velocity;
    p->jump_velocity += JUMP_GRAVITY;

    if (p->jump_y_offset >= 0) {
        p->jump_y_offset = 0;
        p->jump_velocity = 0;
        p->is_jumping = 0;
    }
}


// Moves the game to the game over screen
static void go_game_over(RunnerGame_t *g)
{
    g->state = RUNNER_GAME_OVER;
    g->time_played = (HAL_GetTick() - g->start_time) / 1000;

    if (g->score > saved_high_score) {
        saved_high_score = g->score;
        g->high_score = saved_high_score;
    }

    music_index = 0;
    music_tick = 0;

    beep(350, 80);
}


// Handles menu movement and starting the game
static void update_menu(RunnerGame_t *g)
{
    if (!g->menu_lock) {
        if (joystick_data.x_processed > joystick_cfg.deadzone) {
            if (g->difficulty < DIFF_HARD) g->difficulty++;

            g->menu_lock = 1;
        }
        else if (joystick_data.x_processed < -(int16_t)joystick_cfg.deadzone) {
            if (g->difficulty > DIFF_EASY) g->difficulty--;

            g->menu_lock = 1;
        }
    }
    else {
        if (abs(joystick_data.x_processed) < (int)(joystick_cfg.deadzone / 2)) {
            g->menu_lock = 0;
        }
    }

    if (current_input.btn2_pressed) {
        current_input.btn2_pressed = 0;

        reset_game(g);

        g->state = RUNNER_COUNTDOWN;
        g->countdown_value = 3;
        g->countdown_tick = HAL_GetTick();

        music_index = 0;
        music_tick = 0;

        beep(NOTE_C5, 70);
    }
}


// Handles the countdown before the game starts
static void update_countdown(RunnerGame_t *g)
{
    if (HAL_GetTick() - g->countdown_tick >= 700) {
        g->countdown_tick = HAL_GetTick();
        g->countdown_value--;

        if (g->countdown_value == 2) {
            beep(NOTE_E5, 70);
        }
        else if (g->countdown_value == 1) {
            beep(NOTE_G5, 70);
        }
        else if (g->countdown_value <= 0) {
            beep(NOTE_C6, 90);

            g->state = RUNNER_PLAYING;
            g->start_time = HAL_GetTick();

            music_index = 0;
            music_tick = 0;
        }
    }
}


// Main gameplay update
static void update_playing(RunnerGame_t *g)
{
    int i;
    uint8_t jump_up;

    g->speed = g->base_speed + (g->score / 40);

    if (g->speed > g->max_speed) g->speed = g->max_speed;

    if (!g->move_lock) {
        if (joystick_data.x_processed > joystick_cfg.deadzone) {
            if (g->player.lane < 2) g->player.lane++;

            g->move_lock = 1;
        }
        else if (joystick_data.x_processed < -(int16_t)joystick_cfg.deadzone) {
            if (g->player.lane > 0) g->player.lane--;

            g->move_lock = 1;
        }
    }
    else {
        if (abs(joystick_data.x_processed) < (int)(joystick_cfg.deadzone / 2)) {
            g->move_lock = 0;
        }
    }

    g->player.x = lane_to_x(g->player.lane);

    jump_up = (joystick_data.direction == N ||
               joystick_data.direction == NE ||
               joystick_data.direction == NW);

    if (!g->jump_lock && jump_up) {
        if (!g->player.is_jumping) {
            g->player.is_jumping = 1;
            g->player.jump_velocity = JUMP_START_VEL;
            g->player.jump_y_offset = 0;

            beep(700, 20);
        }

        g->jump_lock = 1;
    }

    if (!jump_up) {
        g->jump_lock = 0;
    }

    update_jump(&g->player);

    g->road_offset += g->speed;

    if (g->road_offset >= ROAD_DASH_HEIGHT + ROAD_DASH_GAP) {
        g->road_offset = 0;
    }

    g->spawn_timer--;

    if (g->spawn_timer <= 0) {
        spawn_bus(g);

        if (g->difficulty == DIFF_EASY) g->spawn_timer = 24 + (get_random_u32() % 18);
        else if (g->difficulty == DIFF_MEDIUM) g->spawn_timer = 17 + (get_random_u32() % 14);
        else g->spawn_timer = 11 + (get_random_u32() % 10);
    }

    g->coin_timer--;

    if (g->coin_timer <= 0) {
        spawn_coin(g);
        g->coin_timer = 22 + (get_random_u32() % 20);
    }

    g->low_obs_timer--;

    if (g->low_obs_timer <= 0) {
        spawn_low_obstacle(g);

        if (g->difficulty == DIFF_EASY) g->low_obs_timer = 38 + (get_random_u32() % 20);
        else if (g->difficulty == DIFF_MEDIUM) g->low_obs_timer = 28 + (get_random_u32() % 18);
        else g->low_obs_timer = 20 + (get_random_u32() % 16);
    }

    for (i = 0; i < MAX_BUSES; i++) {
        if (!g->buses[i].active) continue;

        g->buses[i].y += g->speed;

        if (player_hits_bus(&g->player, &g->buses[i])) {
            go_game_over(g);
            return;
        }

        if (g->buses[i].y > SCREEN_H + BUS_H) {
            g->buses[i].active = 0;
            g->score++;
        }
    }

    for (i = 0; i < MAX_LOW_OBS; i++) {
        if (!g->low_obs[i].active) continue;

        g->low_obs[i].y += g->speed;

        if (player_hits_low(&g->player, &g->low_obs[i])) {
            go_game_over(g);
            return;
        }

        if (g->low_obs[i].y > SCREEN_H + LOW_OBS_H) {
            g->low_obs[i].active = 0;
            g->score += 2;
        }
    }

    for (i = 0; i < MAX_COINS; i++) {
        if (!g->coins[i].active) continue;

        g->coins[i].y += g->speed;

        if (player_hits_coin(&g->player, &g->coins[i])) {
            g->coins[i].active = 0;
            g->score += 3;

            coin_flash_active = 1;
            coin_flash_tick = HAL_GetTick();

            beep(1100, 18);
        }

        if (g->coins[i].y > SCREEN_H + 10) {
            g->coins[i].active = 0;
        }
    }
}


// Restart from the game over screen
static void update_game_over(RunnerGame_t *g)
{
    if (current_input.btn2_pressed) {
        reset_game(g);

        g->state = RUNNER_COUNTDOWN;
        g->countdown_value = 3;
        g->countdown_tick = HAL_GetTick();

        music_index = 0;
        music_tick = 0;

        beep(NOTE_C5, 70);
    }
}


// Updates inputs, music, game state and LEDs
static void update_runner(RunnerGame_t *g)
{
    Joystick_Read(&joystick_cfg, &joystick_data);

    update_music(g);

    if (g->state == RUNNER_MENU) {
        update_menu(g);
    }
    else if (g->state == RUNNER_COUNTDOWN) {
        update_countdown(g);
    }
    else if (g->state == RUNNER_PLAYING) {
        update_playing(g);
    }
    else if (g->state == RUNNER_GAME_OVER) {
        update_game_over(g);
    }

    update_leds(g);
}


// Draws simple buildings in the background
static void draw_city_background(void)
{
    LCD_Draw_Rect(0, 70, 18, 90, 9, 1);
    LCD_Draw_Rect(18, 92, 14, 68, 13, 1);

    LCD_Draw_Rect(208, 78, 14, 82, 9, 1);
    LCD_Draw_Rect(222, 96, 18, 64, 13, 1);

    LCD_Draw_Rect(4, 84, 3, 4, 1, 1);
    LCD_Draw_Rect(10, 84, 3, 4, 1, 1);
    LCD_Draw_Rect(4, 96, 3, 4, 1, 1);
    LCD_Draw_Rect(10, 96, 3, 4, 1, 1);

    LCD_Draw_Rect(212, 90, 3, 4, 1, 1);
    LCD_Draw_Rect(218, 90, 3, 4, 1, 1);
    LCD_Draw_Rect(212, 102, 3, 4, 1, 1);
    LCD_Draw_Rect(218, 102, 3, 4, 1, 1);
}


// Draws the tracks at the bottom of the screen
static void draw_train_tracks(void)
{
    LCD_Draw_Line(15, 220, 105, 220, 13);
    LCD_Draw_Line(135, 220, 225, 220, 13);

    LCD_Draw_Line(18, 224, 102, 224, 1);
    LCD_Draw_Line(138, 224, 222, 224, 1);

    LCD_Draw_Line(15, 228, 105, 228, 13);
    LCD_Draw_Line(135, 228, 225, 228, 13);
}


// Draws the road and lane markings
static void draw_road(RunnerGame_t *g)
{
    int y;

    draw_city_background();

    LCD_Draw_Line(26, 0, 26, SCREEN_H - 1, 13);
    LCD_Draw_Line(214, 0, 214, SCREEN_H - 1, 13);

    LCD_Draw_Line(80, 0, 80, SCREEN_H - 1, 13);
    LCD_Draw_Line(160, 0, 160, SCREEN_H - 1, 13);

    for (y = -ROAD_DASH_HEIGHT; y < SCREEN_H + ROAD_DASH_HEIGHT; y += ROAD_DASH_HEIGHT + ROAD_DASH_GAP) {
        int yy = y + g->road_offset;

        LCD_Draw_Rect(79, yy, 3, ROAD_DASH_HEIGHT, 1, 1);
        LCD_Draw_Rect(159, yy, 3, ROAD_DASH_HEIGHT, 1, 1);
    }

    draw_train_tracks();
}


// Draws the player character
static void draw_player(Player_t *p)
{
    int py = p->y + p->jump_y_offset;

    LCD_Draw_Circle(p->x, py - 13, 4, 6, 1);
    LCD_Draw_Line(p->x - 3, py - 16, p->x + 3, py - 16, 0);
    LCD_Draw_Line(p->x - 4, py - 15, p->x + 2, py - 15, 0);

    LCD_Draw_Rect(p->x - 5, py - 8, 10, 11, 3, 1);
    LCD_Draw_Line(p->x, py - 8, p->x, py + 2, 1);

    LCD_Draw_Line(p->x - 9, py - 3, p->x - 4, py + 1, 6);
    LCD_Draw_Line(p->x + 9, py - 3, p->x + 4, py + 1, 6);

    LCD_Draw_Line(p->x - 1, py + 3, p->x - 5, py + 13, 1);
    LCD_Draw_Line(p->x + 1, py + 3, p->x + 5, py + 13, 1);

    LCD_Draw_Line(p->x - 7, py + 13, p->x - 3, py + 13, 2);
    LCD_Draw_Line(p->x + 3, py + 13, p->x + 7, py + 13, 2);

    if (p->is_jumping) {
        LCD_Draw_Line(p->x - 6, PLAYER_BASE_Y + 14, p->x + 6, PLAYER_BASE_Y + 14, 13);
    }
}


// Draws one bus obstacle
static void draw_bus(Bus_t *b)
{
    if (!b->active) return;

    LCD_Draw_Rect(b->x - 14, b->y - 18, 28, 36, 2, 1);
    LCD_Draw_Line(b->x - 12, b->y - 18, b->x + 12, b->y - 18, 6);
    LCD_Draw_Rect(b->x - 10, b->y - 12, 20, 8, 1, 1);

    LCD_Draw_Circle(b->x - 8, b->y + 12, 2, 6, 1);
    LCD_Draw_Circle(b->x + 8, b->y + 12, 2, 6, 1);

    LCD_Draw_Line(b->x - 11, b->y + 6, b->x + 11, b->y + 6, 0);
    LCD_Draw_Line(b->x - 14, b->y + 1, b->x + 14, b->y + 1, 6);

    LCD_Draw_Circle(b->x - 9, b->y + 18, 3, 0, 1);
    LCD_Draw_Circle(b->x + 9, b->y + 18, 3, 0, 1);
}


// Draws one coin
static void draw_coin(Coin_t *c)
{
    if (!c->active) return;

    LCD_Draw_Circle(c->x, c->y, 5, 10, 1);
    LCD_Draw_Circle(c->x, c->y, 3, 6, 1);
    LCD_Draw_Line(c->x, c->y - 3, c->x, c->y + 3, 1);
}


// Draws one low obstacle
static void draw_low_obstacle(LowObstacle_t *o)
{
    if (!o->active) return;

    LCD_Draw_Rect(o->x - 11, o->y - 5, 22, 10, 5, 1);

    LCD_Draw_Line(o->x - 11, o->y - 5, o->x + 11, o->y - 5, 1);
    LCD_Draw_Line(o->x - 8, o->y + 5, o->x - 4, o->y - 5, 1);
    LCD_Draw_Line(o->x, o->y + 5, o->x + 4, o->y - 5, 1);
    LCD_Draw_Line(o->x + 8, o->y + 5, o->x + 11, o->y - 2, 1);
}


// Small runner drawing used on the menu screen
static void draw_runner_logo_menu(int x, int y)
{
    // Head
    LCD_Draw_Circle(x + 10, y + 6, 5, 10, 1);

    // Body
    LCD_Draw_Line(x + 10, y + 12, x + 10, y + 28, 6);

    // Arms
    LCD_Draw_Line(x + 10, y + 17, x + 2,  y + 24, 3);
    LCD_Draw_Line(x + 10, y + 17, x + 22, y + 10, 3);

    // Legs
    LCD_Draw_Line(x + 10, y + 28, x + 2,  y + 42, 2);
    LCD_Draw_Line(x + 10, y + 28, x + 22, y + 38, 2);
}


// Draws the main menu screen
static void draw_menu(RunnerGame_t *g)
{
    char text[32];

    LCD_Draw_Rect(0, 0, 240, 240, 0, 1);

    LCD_printString("SUBWAY", 62, 14, 10, 3);
    LCD_printString("RUNNER", 62, 44, 6, 3);

    LCD_Draw_Line(28, 78, 212, 78, 13);
    LCD_Draw_Line(45, 84, 195, 84, 5);

    draw_runner_logo_menu(105, 92);

    LCD_Draw_Line(72, 140, 168, 140, 13);
    LCD_Draw_Line(88, 146, 152, 146, 1);

    LCD_printString("LEVEL", 84, 158, 1, 2);

    LCD_Draw_Rect(42, 181, 156, 35, 13, 1);
    LCD_Draw_Rect(46, 185, 148, 27, 0, 1);

    sprintf(text, "< %s >", diff_name(g->difficulty));

    if (g->difficulty == DIFF_EASY) {
        LCD_printString(text, 65, 191, 3, 2);
    }
    else if (g->difficulty == DIFF_MEDIUM) {
        LCD_printString(text, 55, 191, 10, 2);
    }
    else {
        LCD_printString(text, 65, 191, 2, 2);
    }

    LCD_printString("BT2 START", 35, 224, 3, 1);
    LCD_printString("BT3 MENU", 145, 224, 2, 1);
}


// Draws the countdown before the run starts
static void draw_countdown(RunnerGame_t *g)
{
    char text[8];

    draw_road(g);
    draw_player(&g->player);

    if (g->countdown_value > 0) {
        sprintf(text, "%d", g->countdown_value);
        LCD_printString(text, 112, 95, 6, 4);
    }
    else {
        LCD_printString("GO", 95, 95, 3, 4);
    }
}


// Draws the game over screen
static void draw_game_over(RunnerGame_t *g)
{
    char text[32];

    LCD_Draw_Rect(0, 0, 240, 240, 0, 1);

    LCD_printString("GAME", 72, 12, 2, 3);
    LCD_printString("OVER", 72, 42, 2, 3);

    LCD_Draw_Circle(120, 88, 6, 10, 1);
    LCD_Draw_Line(120, 94, 120, 116, 6);
    LCD_Draw_Line(120, 102, 110, 112, 3);
    LCD_Draw_Line(120, 102, 130, 112, 3);
    LCD_Draw_Line(120, 116, 110, 134, 13);
    LCD_Draw_Line(120, 116, 130, 134, 13);

    LCD_Draw_Line(72, 138, 168, 138, 13);

    LCD_Draw_Rect(34, 150, 172, 50, 13, 1);
    LCD_Draw_Rect(38, 154, 164, 42, 0, 1);

    sprintf(text, "SCORE %lu", g->score);
    LCD_printString(text, 56, 160, 1, 2);

    sprintf(text, "TIME  %lus", g->time_played);
    LCD_printString(text, 60, 180, 10, 2);

    LCD_Draw_Line(42, 207, 198, 207, 13);

    LCD_printString("BT2 RESTART", 50, 214, 3, 1);
    LCD_printString("BT3 MENU", 92, 228, 2, 1);
}


// Draws the actual gameplay screen
static void draw_playing(RunnerGame_t *g)
{
    char text[32];
    int i;

    draw_road(g);

    sprintf(text, "S:%lu", g->score);
    LCD_printString(text, 8, 8, 1, 2);

    LCD_printString(diff_name(g->difficulty), 160, 8, 6, 2);

    draw_player(&g->player);

    for (i = 0; i < MAX_BUSES; i++) draw_bus(&g->buses[i]);
    for (i = 0; i < MAX_LOW_OBS; i++) draw_low_obstacle(&g->low_obs[i]);
    for (i = 0; i < MAX_COINS; i++) draw_coin(&g->coins[i]);
}


// Selects which screen should be drawn
static void draw_runner(RunnerGame_t *g)
{
    LCD_Fill_Buffer(0);

    if (g->state == RUNNER_MENU) {
        draw_menu(g);
    }
    else if (g->state == RUNNER_COUNTDOWN) {
        draw_countdown(g);
    }
    else if (g->state == RUNNER_PLAYING) {
        draw_playing(g);
    }
    else {
        draw_game_over(g);
    }

    LCD_Refresh(&cfg0);
}


// Main function that runs Game 3
MenuState Game3_Run(void)
{
    init_game(&game);

    current_input.btn2_pressed = 0;
    current_input.btn3_pressed = 0;

    Game3_BuzzerTone(1200);
    HAL_Delay(40);
    Game3_BuzzerOff();

    uint8_t bt3_release_lock = 1;

    while (1) {
        uint32_t frame_start = HAL_GetTick();

        Input_Read();

        // This stops BT3 from instantly sending the player back to the menu
        if (bt3_release_lock) {
            if (!current_input.btn3_pressed) {
                bt3_release_lock = 0;
            }
        }
        else {
            if (current_input.btn3_pressed) {
                current_input.btn3_pressed = 0;

                Game3_BuzzerOff();

                PWM_SetDuty(&pwm_cfg, 50);
                HAL_GPIO_WritePin(GREEN_LED_PORT, GREEN_LED_PIN, GPIO_PIN_RESET);

                return MENU_STATE_HOME;
            }
        }

        update_runner(&game);
        draw_runner(&game);

        uint32_t frame_time = HAL_GetTick() - frame_start;

        if (frame_time < GAME3_FRAME_TIME_MS) {
            HAL_Delay(GAME3_FRAME_TIME_MS - frame_time);
        }
    }
}