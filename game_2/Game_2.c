#include "Game_2.h"
#include "Joystick.h"
#include "Menu.h"
#include "LCD.h"
#include "PWM.h"
#include "Buzzer.h"
#include "stm32l4xx_hal.h"
#include <stdint.h>
#include <stdio.h>

static void draw_game_over(void);
static void menu_music_update(void);
static int16_t next_enemy_x(void);
static void enemy_reset(uint8_t i);
static void enemies_init(void);
static void game_init(void);
static void game_update(void);
static void shoot_check(void);
static void draw_start(void);
static void draw_mode(void);
static void draw_map_menu(void);
static void draw_game(void);

extern ST7789V2_cfg_t cfg0;
extern PWM_cfg_t pwm_cfg;
extern Buzzer_cfg_t buzzer_cfg;
extern Joystick_cfg_t joystick_cfg;
extern ADC_HandleTypeDef hadc1;

static uint8_t game_volume_duty = 18;

#define GAME2_FRAME_TIME_MS 40
#define SCREEN_WIDTH 240
#define MAX_ENEMIES 3
#define SHOOT_COOLDOWN_MS 250
#define SHOOT_BUTTON_PORT GPIOC
#define SHOOT_BUTTON_PIN GPIO_PIN_2
#define GREEN_LED_PORT GPIOA
#define GREEN_LED_PIN GPIO_PIN_5
typedef enum {
    G2_START_MENU = 0,
    G2_MODE_MENU,
    G2_MAP_MENU,
    G2_PLAYING,
    G2_GAME_OVER
} Game2State;

typedef enum {
    G2_EASY = 0,
    G2_MODERATE,
    G2_HARD
} Game2Mode;

typedef enum {
    MAP_CITY = 0,
    MAP_HUNTED
} GameMap;

typedef struct {
    int16_t x;
    int16_t y;
    int16_t size;
    int16_t z;
    int16_t speed;
} Enemy_t;

static Game2State state;
static Game2Mode mode;
static GameMap current_map;

static Joystick_t joy;
static UserInput input;
static Direction last_direction;
static uint8_t last_shoot_button;
static int16_t title_x;
static int8_t title_dir;
static uint8_t blink;
static uint32_t last_anim_tick;

static int16_t aim_x;
static int16_t aim_y;

static Enemy_t enemies[MAX_ENEMIES];
static uint16_t score;
static uint8_t lives;

static uint32_t last_move_tick;
static uint16_t spawn_seed;

static uint8_t shot_flash;
static uint32_t shot_flash_tick;
static uint32_t last_shot_tick;
static int16_t shot_x;
static int16_t shot_y;

static uint8_t menu_music_on;
static uint32_t menu_music_tick;
static uint8_t menu_music_step;

static int16_t mode_selector_y;
static int16_t map_selector_y;
static uint32_t led_blink_tick = 0;
static uint16_t pot_read(void)
{
    ADC_ChannelConfTypeDef sConfig = {0};

    sConfig.Channel = ADC_CHANNEL_11;
    sConfig.Rank = ADC_REGULAR_RANK_1;
    sConfig.SamplingTime = ADC_SAMPLETIME_47CYCLES_5;
    sConfig.SingleDiff = ADC_SINGLE_ENDED;
    sConfig.OffsetNumber = ADC_OFFSET_NONE;
    sConfig.Offset = 0;

    HAL_ADC_ConfigChannel(&hadc1, &sConfig);

    HAL_ADC_Start(&hadc1);
    HAL_ADC_PollForConversion(&hadc1, 10);
    uint16_t value = HAL_ADC_GetValue(&hadc1);
    HAL_ADC_Stop(&hadc1);

    return value;
}

static void volume_update(void)
{
    uint16_t pot = pot_read();

    if (pot < 800)
    {
        game_volume_duty = 0;
        buzzer_off(&buzzer_cfg);
        PWM_SetDuty(&pwm_cfg, 0);
    }
    else
    {
        game_volume_duty = 3 + ((pot * 22) / 4095);
    }
}

static void sound_off(void)
{
    buzzer_off(&buzzer_cfg);
    PWM_SetDuty(&pwm_cfg, 0);
}

static void sound_set_volume(void)
{
    PWM_SetDuty(&pwm_cfg, game_volume_duty);
}

static void sound_nav(void)
{
    if (game_volume_duty == 0)
        return;

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 900, 30);
    HAL_Delay(30);
    sound_off();
}

static void sound_select(void)
{
    if (game_volume_duty == 0)
        return;

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 1000, 40);
    HAL_Delay(40);

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 1400, 40);
    HAL_Delay(50);

    sound_off();
}

static void sound_back(void)
{
    if (game_volume_duty == 0)
        return;

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 1200, 40);
    HAL_Delay(40);

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 700, 40);
    HAL_Delay(50);

    sound_off();
}

static void sound_shoot(void)
{
    if (game_volume_duty == 0)
        return;

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 1800, 5);
    HAL_Delay(5);
    sound_off();
}

static void sound_hit(void)
{
    if (game_volume_duty == 0)
        return;

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 1200, 8);
    HAL_Delay(8);
    sound_off();
}

static void sound_game_over(void)
{
    if (game_volume_duty == 0)
        return;

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 900, 50);
    HAL_Delay(120);

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 750, 50);
    HAL_Delay(120);

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 600, 50);
    HAL_Delay(160);

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 450, 50);
    HAL_Delay(180);

    sound_set_volume();
    buzzer_tone(&buzzer_cfg, 300, 50);
    HAL_Delay(250);

    sound_off();
}
static void menu_music_update(void)
{
    static const uint16_t melody[] = {
        262, 294, 330, 392, 330, 294, 262, 0,
        196, 220, 247, 294, 247, 220, 196, 0,
        262, 294, 330, 392, 440, 392, 330, 294,
        247, 294, 330, 294, 262, 220, 196, 0
    };

    static const uint16_t duration[] = {
        160, 160, 160, 240, 160, 160, 260, 120,
        160, 160, 160, 240, 160, 160, 260, 120,
        160, 160, 160, 220, 220, 160, 160, 160,
        160, 160, 220, 160, 220, 160, 300, 150
    };

    uint32_t now = HAL_GetTick();

    if (!menu_music_on)
        return;

    if (now - menu_music_tick < duration[menu_music_step])
        return;

    menu_music_tick = now;

    if (game_volume_duty == 0 || melody[menu_music_step] == 0) {
        sound_off();
    } else {
        sound_set_volume();
        buzzer_tone(&buzzer_cfg, melody[menu_music_step], duration[menu_music_step]);
    }

    menu_music_step++;

    if (menu_music_step >= 32)
        menu_music_step = 0;
}

static void anim_update(void)
{
    uint32_t now = HAL_GetTick();

    if (now - last_anim_tick >= 120) {
        last_anim_tick = now;
        title_x += title_dir;

        if (title_x >= 45)
            title_dir = -1;

        if (title_x <= 10)
            title_dir = 1;

        blink = !blink;
    }
}
static void led_blink_update(void)
{
    uint32_t now = HAL_GetTick();

    if (now - led_blink_tick >= 300)
    {
        led_blink_tick = now;
        HAL_GPIO_TogglePin(GREEN_LED_PORT, GREEN_LED_PIN);
    }
}

static int16_t next_enemy_x(void)
{
    static const int16_t lanes[] = {35, 70, 105, 135, 170, 205};

    spawn_seed = (spawn_seed * 73 + 41) % 6;

    return lanes[spawn_seed];
}

static void enemy_reset(uint8_t i)
{
    static const int16_t start_delay[] = {0, 55, 110};

    enemies[i].z = 120 + start_delay[i];
    enemies[i].x = next_enemy_x();
    enemies[i].y = 25;
    enemies[i].size = 4;

    if (mode == G2_EASY)
        enemies[i].speed = 1;
    else if (mode == G2_MODERATE)
        enemies[i].speed = 2;
    else
        enemies[i].speed = 3;

    if (score >= 8 && i == 1)
        enemies[i].speed++;

    if (score >= 14 && i == 2)
        enemies[i].speed++;

    if (score >= 22)
        enemies[i].speed++;
}

static void enemies_init(void)
{
    spawn_seed = 17;

    for (uint8_t i = 0; i < MAX_ENEMIES; i++) {
        enemy_reset(i);
    }
}

static void game_init(void)
{
    aim_x = 120;
    aim_y = 120;
    score = 0;
    lives = 3;
    last_move_tick = HAL_GetTick();
    last_shot_tick = 0;
    shot_flash = 0;
    shot_flash_tick = 0;
    enemies_init();
}

static void game_update(void)
{
    uint32_t now = HAL_GetTick();

    if (now - last_move_tick >= 25) {
        last_move_tick = now;

        if (input.direction == W || input.direction == NW || input.direction == SW)
            aim_x -= 3;

        if (input.direction == E || input.direction == NE || input.direction == SE)
            aim_x += 3;

        if (input.direction == N || input.direction == NE || input.direction == NW)
            aim_y -= 3;

        if (input.direction == S || input.direction == SE || input.direction == SW)
            aim_y += 3;
    }

    if (aim_x < 20) aim_x = 20;
    if (aim_x > 220) aim_x = 220;
    if (aim_y < 35) aim_y = 35;
    if (aim_y > 190) aim_y = 190;

    if (shot_flash && (now - shot_flash_tick > 70)) {
        shot_flash = 0;
    }

    for (uint8_t i = 0; i < MAX_ENEMIES; i++) {
        enemies[i].z -= enemies[i].speed;

        enemies[i].size = 4 + ((120 - enemies[i].z) / 6);

        if (enemies[i].size < 4)
            enemies[i].size = 4;

        if (enemies[i].size > 18)
            enemies[i].size = 18;

        enemies[i].y = 35 + ((120 - enemies[i].z) * 155) / 110;

        if (enemies[i].y < 30)
            enemies[i].y = 30;

        if (enemies[i].z <= 10) {
            if (lives > 0)
                lives--;

            enemy_reset(i);
        }
    }

    if (lives == 0) {
        PWM_SetDuty(&pwm_cfg, 0);
        sound_game_over();
        state = G2_GAME_OVER;
    }
}

static void shoot_check(void)
{
    uint32_t now = HAL_GetTick();

    if (now - last_shot_tick < SHOOT_COOLDOWN_MS)
        return;

    last_shot_tick = now;
    shot_flash = 1;
    shot_flash_tick = now;
    shot_x = aim_x;
    shot_y = aim_y;

    sound_shoot();

    for (uint8_t i = 0; i < MAX_ENEMIES; i++) {
        int16_t s = enemies[i].size;

        int16_t ex1 = enemies[i].x - (s * 2);
        int16_t ex2 = enemies[i].x + (s * 2);
        int16_t ey1 = enemies[i].y - (s * 2);
        int16_t ey2 = enemies[i].y + (s * 2);

        if (aim_x >= ex1 && aim_x <= ex2 && aim_y >= ey1 && aim_y <= ey2) {
            score++;

            PWM_SetDuty(&pwm_cfg, 0);

            sound_hit();
            enemy_reset(i);
            break;
        }
    }
}
static void draw_start(void)
{
    LCD_Fill_Buffer(0);

    LCD_printString("STM BLASTER", title_x + 3, 58, 0, 3);
    LCD_printString("STM BLASTER", title_x + 1, 56, 7, 3);
    LCD_printString("STM BLASTER", title_x, 55, 1, 3);

    LCD_Draw_Rect(52, 115, 136, 44, 1, 0);
    LCD_Draw_Rect(55, 118, 130, 38, 7, 1);
    LCD_Draw_Line(60, 122, 180, 122, 1);
    LCD_Draw_Line(60, 150, 180, 150, 0);

    LCD_printString("START", 88, 130, 1, 2);
    LCD_printString("MOVE UP", 75, 175, 1, 1);

    LCD_Refresh(&cfg0);
}

static void draw_mode(void)
{
    int16_t target_y;

    LCD_Fill_Buffer(0);

    LCD_printString("SELECT MODE", title_x + 2, 27, 0, 3);
    LCD_printString("SELECT MODE", title_x, 25, 7, 3);

    if (mode == G2_EASY)
        target_y = 90;
    else if (mode == G2_MODERATE)
        target_y = 130;
    else
        target_y = 170;

    mode_selector_y = target_y;

    LCD_Draw_Rect(40, 80, 160, 30, (mode == G2_EASY) ? 7 : 1, (mode == G2_EASY) ? 1 : 0);
    LCD_printString("EASY", 90, 90, 1, 2);

    LCD_Draw_Rect(40, 120, 160, 30, (mode == G2_MODERATE) ? 7 : 1, (mode == G2_MODERATE) ? 1 : 0);
    LCD_printString("MODERATE", 65, 130, 1, 2);

    LCD_Draw_Rect(40, 160, 160, 30, (mode == G2_HARD) ? 7 : 1, (mode == G2_HARD) ? 1 : 0);
    LCD_printString("HARD", 90, 170, 1, 2);

    LCD_Draw_Rect(36, mode_selector_y - 14, 168, 38, 7, 0);
    LCD_Draw_Rect(34, mode_selector_y - 16, 172, 42, 1, 0);

    if (blink)
        LCD_printString(">", 18, mode_selector_y, 1, 3);

    LCD_Refresh(&cfg0);
}

static void draw_map_menu(void)
{
    int16_t target_y;
    uint32_t now = HAL_GetTick();

    if (current_map == MAP_CITY)
    {
        LCD_Fill_Buffer(7);

        LCD_Draw_Rect(0, 175, 30, 65, 0, 1);
        LCD_Draw_Rect(38, 155, 28, 85, 0, 1);
        LCD_Draw_Rect(75, 185, 26, 55, 0, 1);
        LCD_Draw_Rect(140, 180, 28, 60, 0, 1);
        LCD_Draw_Rect(178, 150, 30, 90, 0, 1);
        LCD_Draw_Rect(218, 170, 22, 70, 0, 1);

        LCD_printString("SELECT MAP", title_x, 25, 1, 3);
    }
    else
    {
        int16_t px = (now / 18) % 300 - 60;
        int16_t py = 215;

        LCD_Fill_Buffer(0);

        LCD_Draw_Circle(190, 30, 12, 1, 1);
        LCD_Draw_Circle(196, 26, 9, 0, 1);

        LCD_Draw_Rect(30, 50, 2, 2, 1, 1);
        LCD_Draw_Rect(80, 20, 2, 2, 1, 1);
        LCD_Draw_Rect(140, 60, 2, 2, 1, 1);
        LCD_Draw_Rect(200, 90, 2, 2, 1, 1);

        if (px > -50 && px < 260)
        {
            LCD_Draw_Rect(px, py, 28, 6, 2, 1);

            LCD_Draw_Line(px + 28, py, px + 38, py + 3, 2);
            LCD_Draw_Line(px + 38, py + 3, px + 28, py + 6, 2);

            LCD_Draw_Line(px + 12, py, px + 4, py - 10, 1);
            LCD_Draw_Line(px + 16, py, px + 28, py - 10, 1);
            LCD_Draw_Line(px + 12, py + 6, px + 4, py + 16, 1);
            LCD_Draw_Line(px + 16, py + 6, px + 28, py + 16, 1);

            LCD_Draw_Line(px, py, px - 8, py - 7, 2);
            LCD_Draw_Line(px, py + 6, px - 8, py + 13, 2);

            LCD_Draw_Rect(px + 20, py + 2, 4, 2, 1, 1);
        }

        LCD_printString("SELECT MAP", title_x, 25, 1, 3);
    }

    if (current_map == MAP_CITY)
        target_y = 105;
    else
        target_y = 155;

    map_selector_y = target_y;

    LCD_Draw_Rect(25, 95, 190, 35,
                  (current_map == MAP_CITY) ? 0 : 1,
                  (current_map == MAP_CITY) ? 1 : 0);
    LCD_printString("BLASTER CITY", 45, 105, 1, 2);

    LCD_Draw_Rect(25, 145, 190, 35,
                  (current_map == MAP_HUNTED) ? 2 : 1,
                  (current_map == MAP_HUNTED) ? 1 : 0);
    LCD_printString("HUNTED", 80, 155, 1, 2);

    LCD_Draw_Rect(21, map_selector_y - 14, 198, 43, 7, 0);
    LCD_Draw_Rect(19, map_selector_y - 16, 202, 47, 1, 0);

    if (blink)
        LCD_printString(">", 8, map_selector_y, 1, 3);

    LCD_Refresh(&cfg0);
}
static void draw_game(void)
{
    char info[20];

    if (current_map == MAP_CITY)
    {
        LCD_Fill_Buffer(7);

        LCD_Draw_Rect(0, 145, 240, 95, 0, 1);
        LCD_Draw_Line(0, 145, 240, 145, 1);

        LCD_Draw_Rect(0, 105, 28, 40, 0, 1);
        LCD_Draw_Rect(35, 90, 26, 55, 0, 1);
        LCD_Draw_Rect(68, 112, 24, 33, 0, 1);

        LCD_Draw_Rect(148, 112, 24, 33, 0, 1);
        LCD_Draw_Rect(180, 90, 28, 55, 0, 1);
        LCD_Draw_Rect(215, 105, 25, 40, 0, 1);

        LCD_Draw_Line(120, 145, 55, 239, 1);
        LCD_Draw_Line(120, 145, 185, 239, 1);

        LCD_Draw_Line(95, 239, 112, 145, 7);
        LCD_Draw_Line(145, 239, 128, 145, 7);

        LCD_Draw_Rect(118, 168, 4, 10, 1, 1);
        LCD_Draw_Rect(117, 195, 6, 12, 1, 1);
        LCD_Draw_Rect(116, 225, 8, 16, 1, 1);
    }
    else
    {
        LCD_Fill_Buffer(0);

        LCD_Draw_Circle(200, 28, 13, 1, 1);
        LCD_Draw_Circle(207, 24, 10, 0, 1);

        LCD_Draw_Rect(20, 35, 2, 2, 1, 1);
        LCD_Draw_Rect(60, 70, 2, 2, 1, 1);
        LCD_Draw_Rect(105, 45, 2, 2, 1, 1);
        LCD_Draw_Rect(150, 85, 2, 2, 1, 1);
        LCD_Draw_Rect(215, 60, 2, 2, 1, 1);
        LCD_Draw_Rect(35, 115, 2, 2, 1, 1);
        LCD_Draw_Rect(190, 125, 2, 2, 1, 1);
    }

    for (uint8_t i = 0; i < MAX_ENEMIES; i++) {
        int16_t x = enemies[i].x;
        int16_t y = enemies[i].y + 8;
        int16_t s = enemies[i].size;
        int16_t walk = ((HAL_GetTick() / 180) + i) % 2;

        if (current_map == MAP_HUNTED)
        {
            LCD_Draw_Rect(x - s * 2, y + s + 8, s * 4, 2, 0, 1);

            LCD_Draw_Line(x, y - s - 10, x - s * 2, y + s, 2);
            LCD_Draw_Line(x, y - s - 10, x + s * 2, y + s, 2);
            LCD_Draw_Line(x - s * 2, y + s, x + s * 2, y + s, 2);

            LCD_Draw_Rect(x - s / 2, y - s, s, s * 2, 2, 1);

            LCD_Draw_Line(x - s / 2, y - s / 2, x - s * 2, y - s - 2, 1);
            LCD_Draw_Line(x + s / 2, y - s / 2, x + s * 2, y - s - 2, 1);

            LCD_Draw_Line(x - s / 2, y + s / 2, x - s * 2, y + s + 2, 1);
            LCD_Draw_Line(x + s / 2, y + s / 2, x + s * 2, y + s + 2, 1);

            LCD_Draw_Rect(x - 2, y - s - 4, 4, 3, 1, 1);
            LCD_Draw_Line(x - s / 2, y + s + 2, x + s / 2, y + s + 2, 6);

            LCD_Draw_Line(x - s * 2, y + s + 2, x - s * 2 - 4, y + s + 6, 6);
            LCD_Draw_Line(x + s * 2, y + s + 2, x + s * 2 + 4, y + s + 6, 6);
        }
        else
        {
            LCD_Draw_Rect(x - s * 2, y + s + 6, s * 4, 2, 0, 1);

            LCD_Draw_Circle(x, y - s - 7, s / 2, 2, 1);
            LCD_Draw_Rect(x - s - 1, y - s / 2 - 2, s * 2 + 2, s + 8, 2, 1);
            LCD_Draw_Rect(x - s + 2, y - s / 2, s * 2 - 4, 3, 0, 1);

            LCD_Draw_Line(x - s / 4, y - s - 8, x - s / 4, y - s - 6, 0);
            LCD_Draw_Line(x + s / 4, y - s - 8, x + s / 4, y - s - 6, 0);
            LCD_Draw_Line(x - s / 4, y - s - 3, x + s / 4, y - s - 3, 0);

            LCD_Draw_Line(x - s, y - s / 2, x - s - 7, y + 2, 2);
            LCD_Draw_Line(x + s, y - s / 2, x + s + 7, y + 2, 2);

            LCD_Draw_Line(x - s - 7, y + 2, x - s - 3, y + s / 2, 1);
            LCD_Draw_Line(x + s + 7, y + 2, x + s + 3, y + s / 2, 1);

            if (walk) {
                LCD_Draw_Line(x - s / 2, y + s / 2 + 5, x - s - 4, y + s + 12, 2);
                LCD_Draw_Line(x + s / 2, y + s / 2 + 5, x + s + 2, y + s + 9, 2);
                LCD_Draw_Line(x - s - 4, y + s + 12, x - s + 3, y + s + 12, 1);
                LCD_Draw_Line(x + s + 2, y + s + 9, x + s - 4, y + s + 9, 1);
            } else {
                LCD_Draw_Line(x - s / 2, y + s / 2 + 5, x - s - 2, y + s + 9, 2);
                LCD_Draw_Line(x + s / 2, y + s / 2 + 5, x + s + 4, y + s + 12, 2);
                LCD_Draw_Line(x - s - 2, y + s + 9, x - s + 4, y + s + 9, 1);
                LCD_Draw_Line(x + s + 4, y + s + 12, x + s - 3, y + s + 12, 1);
            }

            LCD_Draw_Line(x - s - 2, y - s / 2 - 2, x + s + 2, y - s / 2 - 2, 1);
        }
    }

    LCD_Draw_Line(aim_x - 7, aim_y, aim_x - 2, aim_y, 1);
    LCD_Draw_Line(aim_x + 2, aim_y, aim_x + 7, aim_y, 1);
    LCD_Draw_Line(aim_x, aim_y - 7, aim_x, aim_y - 2, 1);
    LCD_Draw_Line(aim_x, aim_y + 2, aim_x, aim_y + 7, 1);
    LCD_Draw_Circle(aim_x, aim_y, 8, 1, 0);

    int16_t gx = (aim_x - 120) / 12;
    int16_t gy = (aim_y - 120) / 16;

    int16_t gun_x = 174 + gx;
    int16_t gun_y = 212 + gy;

    int16_t dx = aim_x - gun_x;
    int16_t dy = aim_y - gun_y;

    dx /= 3;
    dy /= 3;

    int16_t barrel_x = gun_x + dx;
    int16_t barrel_y = gun_y + dy;

    if (shot_flash) {
        LCD_Draw_Line(barrel_x, barrel_y, shot_x, shot_y, 1);
        LCD_Draw_Line(barrel_x + 1, barrel_y, shot_x, shot_y, 1);

        LCD_Draw_Circle(barrel_x, barrel_y, 5, 6, 0);
        LCD_Draw_Line(barrel_x - 5, barrel_y, barrel_x + 5, barrel_y, 6);
        LCD_Draw_Line(barrel_x, barrel_y - 5, barrel_x, barrel_y + 5, 6);
    }

    sprintf(info, "S:%d", score);
    LCD_printString(info, 5, 5, 1, 1);

    sprintf(info, "L:%d", lives);
    LCD_printString(info, 205, 5, 1, 1);

    if (score < 5)
        LCD_printString("SILVER", 95, 5, 1, 1);
    else if (score < 10)
        LCD_printString("GOLD", 100, 5, 1, 1);
    else
        LCD_printString("PLATINUM", 85, 5, 1, 1);

    LCD_Refresh(&cfg0);
}
static void draw_game_over(void)
{
    LCD_Fill_Buffer(0);

    if ((HAL_GetTick() / 300) % 2 == 0) {
        LCD_printString("GAME OVER", 45, 60, 1, 3);
    }

    char info[20];
    sprintf(info, "SCORE:%d", score);
    LCD_printString(info, 55, 110, 1, 2);

    if (score < 5)
        LCD_printString("LEVEL: SILVER", 35, 140, 1, 2);
    else if (score < 10)
        LCD_printString("LEVEL: GOLD", 45, 140, 1, 2);
    else
        LCD_printString("LEVEL: PLATINUM", 20, 140, 1, 2);

    LCD_printString("UP = MODES", 55, 175, 1, 1);
    LCD_printString("DOWN = MENU", 50, 195, 1, 1);

    LCD_Refresh(&cfg0);
}

MenuState Game2_Run(void)
{
    state = G2_START_MENU;
    mode = G2_EASY;
    current_map = MAP_CITY;
    last_direction = CENTRE;
    last_shoot_button = GPIO_PIN_SET;

    menu_music_on = 1;
    menu_music_tick = HAL_GetTick();
    menu_music_step = 0;

    mode_selector_y = 90;
    map_selector_y = 105;

    title_x = 35;
    title_dir = 1;
    blink = 0;
    last_anim_tick = HAL_GetTick();

    PWM_SetDuty(&pwm_cfg, 0);
    LCD_Set_Palette(PALETTE_CUSTOM);

    LCD_Fill_Buffer(0);
    LCD_printString("CENTER JOYSTICK", 25, 90, 1, 2);
    LCD_printString("CALIBRATING...", 40, 120, 1, 2);
    LCD_Refresh(&cfg0);

    Joystick_Calibrate(&joystick_cfg);

    while (1)
    {
        uint32_t frame_start = HAL_GetTick();

        volume_update();
static uint32_t led_tick = 0;

if (HAL_GetTick() - led_tick > 300)
{
    led_tick = HAL_GetTick();

    HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
}
        Joystick_Read(&joystick_cfg, &joy);
        input = Joystick_GetInput(&joy);

        Direction d = input.direction;

        anim_update();

      if (state == G2_START_MENU || state == G2_MODE_MENU || state == G2_MAP_MENU || state == G2_PLAYING)
    menu_music_update();

if (state == G2_START_MENU)
{
           

            if (d != CENTRE && last_direction == CENTRE)
            {
                if (d == N || d == NE || d == NW)
                {
                    LCD_Draw_Rect(58, 121, 124, 34, 7, 1);
                    LCD_printString("START", 90, 132, 1, 2);
                    LCD_Refresh(&cfg0);
                    HAL_Delay(80);

                    sound_select();
                    state = G2_MODE_MENU;
                }
            }

            draw_start();
        }

        else if (state == G2_MODE_MENU)
        {
            PWM_SetDuty(&pwm_cfg, 0);

            if (d != CENTRE && last_direction == CENTRE)
            {
                if (d == N || d == NE || d == NW)
                {
                    mode = (mode == G2_EASY) ? G2_HARD : mode - 1;
                    sound_nav();
                }
                else if (d == S || d == SE || d == SW)
                {
                    mode = (mode == G2_HARD) ? G2_EASY : mode + 1;
                    sound_nav();
                }
                else if (d == E || d == NE || d == SE)
                {
                    LCD_Draw_Rect(44,
                                  (mode == G2_EASY) ? 84 :
                                  (mode == G2_MODERATE) ? 124 : 164,
                                  152,
                                  22,
                                  7,
                                  1);

                    if (mode == G2_EASY)
                        LCD_printString("EASY", 92, 91, 1, 2);
                    else if (mode == G2_MODERATE)
                        LCD_printString("MODERATE", 67, 131, 1, 2);
                    else
                        LCD_printString("HARD", 92, 171, 1, 2);

                    LCD_Refresh(&cfg0);
                    HAL_Delay(80);

                    sound_select();
                    state = G2_MAP_MENU;
                }
                else if (d == W || d == NW || d == SW)
                {
                    sound_back();
                    state = G2_START_MENU;
                }
            }

            draw_mode();
        }

        else if (state == G2_MAP_MENU)
        {
            PWM_SetDuty(&pwm_cfg, 0);

            if (d != CENTRE && last_direction == CENTRE)
            {
                if (d == N || d == NE || d == NW ||
                    d == S || d == SE || d == SW)
                {
                    current_map = (current_map == MAP_CITY) ?
                                   MAP_HUNTED : MAP_CITY;

                    sound_nav();
                }
                else if (d == E || d == NE || d == SE)
                {
                    LCD_Draw_Rect(30,
                                  (current_map == MAP_CITY) ? 100 : 150,
                                  180,
                                  25,
                                  7,
                                  1);

                    if (current_map == MAP_CITY)
                        LCD_printString("BLASTER CITY", 47, 106, 1, 2);
                    else
                        LCD_printString("HUNTED", 82, 156, 1, 2);

                    LCD_Refresh(&cfg0);
                    HAL_Delay(80);

                    menu_music_on = 1;
menu_music_tick = HAL_GetTick();
menu_music_step = 0;

sound_select();

game_init();
state = G2_PLAYING;
                }
                else if (d == W || d == NW || d == SW)
                {
                    sound_back();
                    state = G2_MODE_MENU;
                }
            }

            draw_map_menu();
        }
                else if (state == G2_PLAYING)
        {
            static uint32_t last_button_time = 0;

            uint8_t shoot_button = HAL_GPIO_ReadPin(SHOOT_BUTTON_PORT, SHOOT_BUTTON_PIN);
            uint32_t now = HAL_GetTick();

            if (shoot_button == GPIO_PIN_RESET &&
                last_shoot_button == GPIO_PIN_SET &&
                now - last_button_time > 150)
            {
                last_button_time = now;
                shoot_check();
            }

            last_shoot_button = shoot_button;

            game_update();
            draw_game();
        }

        else if (state == G2_GAME_OVER)
        {
            PWM_SetDuty(&pwm_cfg, 0);

            if (d != CENTRE && last_direction == CENTRE)
            {
                if (d == N || d == NE || d == NW)
                {
                    menu_music_on = 1;
                    menu_music_tick = HAL_GetTick();
                    menu_music_step = 0;

                    sound_select();
                    state = G2_MODE_MENU;
                }
                else if (d == S || d == SE || d == SW)
                {
                    menu_music_on = 1;
                    menu_music_tick = HAL_GetTick();
                    menu_music_step = 0;

                    sound_back();
                    state = G2_START_MENU;
                }
            }

            draw_game_over();
        }

        last_direction = d;

        uint32_t frame_time = HAL_GetTick() - frame_start;

        if (frame_time < GAME2_FRAME_TIME_MS)
        {
            HAL_Delay(GAME2_FRAME_TIME_MS - frame_time);
        }
    }
}