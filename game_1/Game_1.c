#include <stdio.h>
#include <stdlib.h>

#include "Game_1.h"
#include "InputHandler.h"
#include "Menu.h"
#include "LCD.h"
#include "PWM.h"
#include "Buzzer.h"
#include "Joystick.h"
#include "stm32l4xx_hal.h"
#include "adc.h"

extern ST7789V2_cfg_t cfg0;
extern PWM_cfg_t pwm_cfg;
extern Buzzer_cfg_t buzzer_cfg;
extern Joystick_cfg_t joystick_cfg;
extern Joystick_t joystick_data;
extern ADC_HandleTypeDef hadc1;

#define MAP_W 15
#define MAP_H 15
#define CELL_SIZE 15
#define MAP_Y 15

#define COL_BLACK 0
#define COL_WHITE 1
#define COL_RED 2
#define COL_BLUE 4
#define COL_YELLOW 6
#define COL_CYAN 14
#define COL_GREEN 3

typedef enum {
    DIFF_EASY = 0,
    DIFF_MEDIUM,
    DIFF_HARD
} Difficulty;

static Difficulty difficulty = DIFF_EASY;

static int pac_move_frames = 2;
static int ghost_move_frames = 5;
static uint32_t frame_delay_ms = 45;

static const char maze_easy[MAP_H][MAP_W + 1] = {
    "###############",
    "#.............#",
    "#.###.....###.#",
    "#.............#",
    "#.###.#.#.###.#",
    "#.....#.#.....#",
    "###.#.....#.###",
    "#...#.###.#...#",
    "#.###.....###.#",
    "#.............#",
    "#.###.#.#.###.#",
    "#.....#.#.....#",
    "#.###.....###.#",
    "#.............#",
    "###############"
};

static const char maze_medium[MAP_H][MAP_W + 1] = {
    "###############",
    "#.....#.......#",
    "#.###.#.###.#.#",
    "#.....#.....#.#",
    "###.#.###.#.#.#",
    "#...#.....#...#",
    "#.#.#######.#.#",
    "#.#...#...#.#.#",
    "#.###.#.#.###.#",
    "#.....#.#.....#",
    "#.###.#.#.###.#",
    "#.....#.......#",
    "#.###########.#",
    "#.............#",
    "###############"
};

static const char maze_hard[MAP_H][MAP_W + 1] = {
    "###############",
    "#.....#...#...#",
    "#.###.#.#.#.#.#",
    "#...#...#...#.#",
    "###.###.###.#.#",
    "#.....#.....#.#",
    "#.###.#.#####.#",
    "#.#...#.....#.#",
    "#.#.#######.#.#",
    "#.#.....#...#.#",
    "#.#####.#.###.#",
    "#.....#.#.....#",
    "#.###.#.#####.#",
    "#.............#",
    "###############"
};

static const char (*current_maze)[MAP_W + 1] = maze_easy;

static uint8_t pellets[MAP_H][MAP_W];

static int pac_x, pac_y;
static int ghost_x, ghost_y;
static int score;
static int lives;
static uint32_t frame_count;
static uint8_t pac_speed_level = 1;

static int last_dx = 1;
static int last_dy = 0;

static void fill_rect(int x, int y, int w, int h, uint8_t colour)
{
    for (int yy = y; yy < y + h; yy++) {
        for (int xx = x; xx < x + w; xx++) {
            if (xx >= 0 && xx < 240 && yy >= 0 && yy < 240) {
                LCD_Set_Pixel(xx, yy, colour);
            }
        }
    }
}

static void draw_wall(int x, int y)
{
    int px = x * CELL_SIZE;
    int py = MAP_Y + y * CELL_SIZE;

    fill_rect(px, py, CELL_SIZE, CELL_SIZE, COL_BLUE);
    fill_rect(px + 2, py + 2, CELL_SIZE - 4, CELL_SIZE - 4, COL_CYAN);
    fill_rect(px + 4, py + 4, CELL_SIZE - 8, CELL_SIZE - 8, COL_BLUE);
}

static void draw_pellet(int x, int y)
{
    int cx = x * CELL_SIZE + 7;
    int cy = MAP_Y + y * CELL_SIZE + 7;
    fill_rect(cx - 1, cy - 1, 3, 3, COL_WHITE);
}

static void draw_pacman(int x, int y)
{
    int cx = x * CELL_SIZE + 7;
    int cy = MAP_Y + y * CELL_SIZE + 7;
    int open = ((frame_count / 4) % 2 == 0);

    for (int yy = -6; yy <= 6; yy++) {
        for (int xx = -6; xx <= 6; xx++) {
            if (xx * xx + yy * yy <= 36) {
                int mouth = 0;

                if (open) {
                    if (last_dx == 1 && xx > 1 && abs(yy) <= xx / 2) mouth = 1;
                    if (last_dx == -1 && xx < -1 && abs(yy) <= (-xx) / 2) mouth = 1;
                    if (last_dy == 1 && yy > 1 && abs(xx) <= yy / 2) mouth = 1;
                    if (last_dy == -1 && yy < -1 && abs(xx) <= (-yy) / 2) mouth = 1;
                }

                LCD_Set_Pixel(cx + xx, cy + yy, mouth ? COL_BLACK : COL_YELLOW);
            }
        }
    }
}

static void draw_ghost(int x, int y)
{
    int px = x * CELL_SIZE + 2;
    int py = MAP_Y + y * CELL_SIZE + 2;

    fill_rect(px + 2, py, 7, 2, COL_RED);
    fill_rect(px + 1, py + 2, 10, 8, COL_RED);
    fill_rect(px, py + 5, 12, 6, COL_RED);

    fill_rect(px + 1, py + 11, 2, 2, COL_RED);
    fill_rect(px + 5, py + 11, 2, 2, COL_RED);
    fill_rect(px + 9, py + 11, 2, 2, COL_RED);

    fill_rect(px + 3, py + 4, 2, 2, COL_WHITE);
    fill_rect(px + 8, py + 4, 2, 2, COL_WHITE);
    LCD_Set_Pixel(px + 4, py + 5, COL_BLACK);
    LCD_Set_Pixel(px + 9, py + 5, COL_BLACK);
}

static int can_move(int x, int y)
{
    if (x < 0 || x >= MAP_W || y < 0 || y >= MAP_H) return 0;
    return current_maze[y][x] != '#';
}

static void apply_difficulty(Difficulty d)
{
    difficulty = d;

    if (difficulty == DIFF_EASY) {
        current_maze = maze_easy;
        lives = 4;
        pac_move_frames = 2;
        ghost_move_frames = 6;
        frame_delay_ms = 45;
    }
    else if (difficulty == DIFF_MEDIUM) {
        current_maze = maze_medium;
        lives = 3;
        pac_move_frames = 2;
        ghost_move_frames = 4;
        frame_delay_ms = 40;
    }
    else {
        current_maze = maze_hard;
        lives = 2;
        pac_move_frames = 2;
        ghost_move_frames = 3;
        frame_delay_ms = 35;
    }
}

static void reset_positions(void)
{
    pac_x = 1;
    pac_y = 1;
    ghost_x = 13;
    ghost_y = 13;
    last_dx = 1;
    last_dy = 0;
}

static void reset_game(void)
{
    score = 0;
    frame_count = 0;
    pac_speed_level = 1;

    apply_difficulty(difficulty);
    reset_positions();

    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            pellets[y][x] = (current_maze[y][x] == '.');
        }
    }

    pellets[pac_y][pac_x] = 0;
}

static int pellets_left(void)
{
    int count = 0;

    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            if (pellets[y][x]) count++;
        }
    }

    return count;
}

static int distance_to_pacman(int x, int y)
{
    return abs(pac_x - x) + abs(pac_y - y);
}

static uint8_t read_pot_pacman_speed(void)
{
    ADC_ChannelConfTypeDef sConfig = {0};

    sConfig.Channel = ADC_CHANNEL_11;
    sConfig.Rank = ADC_REGULAR_RANK_1;
    sConfig.SamplingTime = ADC_SAMPLETIME_47CYCLES_5;
    sConfig.SingleDiff = ADC_SINGLE_ENDED;
    sConfig.OffsetNumber = ADC_OFFSET_NONE;
    sConfig.Offset = 0;

    HAL_ADC_ConfigChannel(&hadc1, &sConfig);

    uint32_t adc_value = 0;

    HAL_ADC_Start(&hadc1);
    if (HAL_ADC_PollForConversion(&hadc1, 10) == HAL_OK) {
        adc_value = HAL_ADC_GetValue(&hadc1);
    }
    HAL_ADC_Stop(&hadc1);

    if (adc_value < 1365) {
        return 1;
    }
    else if (adc_value < 2730) {
        return 2;
    }
    else {
        return 3;
    }
}

static void update_red_led(void)
{
    int dist = abs(pac_x - ghost_x) + abs(pac_y - ghost_y);

    if (dist <= 3) {
        PWM_SetDuty(&pwm_cfg, 100);
    }
    else if (dist <= 6) {
        if ((frame_count / 4) % 2 == 0) {
            PWM_SetDuty(&pwm_cfg, 70);
        } else {
            PWM_SetDuty(&pwm_cfg, 0);
        }
    }
    else {
        PWM_SetDuty(&pwm_cfg, 5);
    }
}

static void move_pacman(void)
{
    Joystick_Read(&joystick_cfg, &joystick_data);
    UserInput joy = Joystick_GetInput(&joystick_data);

    int dx = 0;
    int dy = 0;

    if (joy.direction == N) dy = -1;
    else if (joy.direction == S) dy = 1;
    else if (joy.direction == E) dx = 1;
    else if (joy.direction == W) dx = -1;

    if (dx != 0 || dy != 0) {
        last_dx = dx;
        last_dy = dy;
    }

    int nx = pac_x + last_dx;
    int ny = pac_y + last_dy;

    if (can_move(nx, ny)) {
        pac_x = nx;
        pac_y = ny;
    }

    if (pellets[pac_y][pac_x]) {
        pellets[pac_y][pac_x] = 0;
        score += 10;

        buzzer_tone(&buzzer_cfg, 1200, 15);
        HAL_Delay(4);
        buzzer_off(&buzzer_cfg);
    }
}

static void move_ghost(void)
{
    int best_x = ghost_x;
    int best_y = ghost_y;
    int best_dist = 999;

    int directions[4][2] = {
        { 1, 0 },
        { -1, 0 },
        { 0, 1 },
        { 0, -1 }
    };

    for (int i = 0; i < 4; i++) {
        int nx = ghost_x + directions[i][0];
        int ny = ghost_y + directions[i][1];

        if (!can_move(nx, ny)) continue;

        int d = distance_to_pacman(nx, ny);

        if (d < best_dist) {
            best_dist = d;
            best_x = nx;
            best_y = ny;
        }
    }

    ghost_x = best_x;
    ghost_y = best_y;
}

static void draw_game(void)
{
    char text[40];

    LCD_Fill_Buffer(COL_BLACK);

    if (difficulty == DIFF_EASY) {
        sprintf(text, "EASY S:%d L:%d SPD:%d", score, lives, pac_speed_level);
    }
    else if (difficulty == DIFF_MEDIUM) {
        sprintf(text, "MED S:%d L:%d SPD:%d", score, lives, pac_speed_level);
    }
    else {
        sprintf(text, "HARD S:%d L:%d SPD:%d", score, lives, pac_speed_level);
    }

    LCD_printString(text, 2, 2, COL_WHITE, 1);

    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            if (current_maze[y][x] == '#') {
                draw_wall(x, y);
            } else if (pellets[y][x]) {
                draw_pellet(x, y);
            }
        }
    }

    draw_pacman(pac_x, pac_y);
    draw_ghost(ghost_x, ghost_y);

    LCD_Refresh(&cfg0);
}

static Difficulty difficulty_menu(void)
{
    uint8_t selected = 0;

    while (1) {
        Input_Read();
        Joystick_Read(&joystick_cfg, &joystick_data);
        UserInput joy = Joystick_GetInput(&joystick_data);

        if (joy.direction == N && selected > 0) {
            selected--;
            HAL_Delay(180);
        }
        else if (joy.direction == S && selected < 2) {
            selected++;
            HAL_Delay(180);
        }

        LCD_Fill_Buffer(COL_BLACK);
        LCD_printString("PAC-MAN", 55, 25, COL_YELLOW, 3);
        LCD_printString("SELECT LEVEL", 40, 70, COL_WHITE, 2);

        LCD_printString(selected == 0 ? "> EASY" : "  EASY", 55, 115, selected == 0 ? COL_GREEN : COL_WHITE, 2);
        LCD_printString(selected == 1 ? "> MEDIUM" : "  MEDIUM", 55, 145, selected == 1 ? COL_CYAN : COL_WHITE, 2);
        LCD_printString(selected == 2 ? "> HARD" : "  HARD", 55, 175, selected == 2 ? COL_RED : COL_WHITE, 2);

        LCD_printString("BT3 SELECT", 50, 215, COL_WHITE, 1);
        LCD_Refresh(&cfg0);

        if (current_input.btn3_pressed) {
            if (selected == 0) return DIFF_EASY;
            if (selected == 1) return DIFF_MEDIUM;
            return DIFF_HARD;
        }

        HAL_Delay(40);
    }
}

static MenuState game_over_screen(void)
{
    PWM_SetDuty(&pwm_cfg, 0);

    while (1) {
        Input_Read();

        LCD_Fill_Buffer(COL_BLACK);
        LCD_printString("GAME OVER", 45, 60, COL_RED, 3);

        char text[32];
        sprintf(text, "Score: %d", score);
        LCD_printString(text, 55, 110, COL_WHITE, 2);

        LCD_printString("BT2 Restart", 45, 160, COL_CYAN, 2);
        LCD_printString("BT3 Menu", 60, 195, COL_CYAN, 2);

        LCD_Refresh(&cfg0);

        if (current_input.btn2_pressed) {
            reset_game();
            return MENU_STATE_GAME_1;
        }

        if (current_input.btn3_pressed) {
            PWM_SetDuty(&pwm_cfg, 0);
            return MENU_STATE_HOME;
        }

        HAL_Delay(80);
    }
}

static MenuState win_screen(void)
{
    PWM_SetDuty(&pwm_cfg, 0);

    while (1) {
        Input_Read();

        LCD_Fill_Buffer(COL_BLACK);
        LCD_printString("YOU WIN!", 55, 70, COL_YELLOW, 3);

        char text[32];
        sprintf(text, "Score: %d", score);
        LCD_printString(text, 55, 120, COL_WHITE, 2);

        LCD_printString("BT2 Restart", 45, 165, COL_CYAN, 2);
        LCD_printString("BT3 Menu", 60, 200, COL_CYAN, 2);

        LCD_Refresh(&cfg0);

        if (current_input.btn2_pressed) {
            reset_game();
            return MENU_STATE_GAME_1;
        }

        if (current_input.btn3_pressed) {
            PWM_SetDuty(&pwm_cfg, 0);
            return MENU_STATE_HOME;
        }

        HAL_Delay(80);
    }
}

MenuState Game1_Run(void)
{
    difficulty = difficulty_menu();
    reset_game();

    while (1) {
        uint32_t frame_start = HAL_GetTick();

        Input_Read();

        if (current_input.btn3_pressed) {
            PWM_SetDuty(&pwm_cfg, 0);
            return MENU_STATE_HOME;
        }

        frame_count++;
        pac_speed_level = read_pot_pacman_speed();

        if (frame_count % pac_move_frames == 0) {
            for (uint8_t i = 0; i < pac_speed_level; i++) {
                move_pacman();
            }
        }

        if (frame_count % ghost_move_frames == 0) {
            move_ghost();
        }

        if (pac_x == ghost_x && pac_y == ghost_y) {
            lives--;

            buzzer_tone(&buzzer_cfg, 250, 40);
            HAL_Delay(150);
            buzzer_off(&buzzer_cfg);

            if (lives <= 0) {
                MenuState choice = game_over_screen();

                if (choice == MENU_STATE_GAME_1) {
                    difficulty = difficulty_menu();
                    reset_game();
                    continue;
                }

                return MENU_STATE_HOME;
            }

            reset_positions();
            HAL_Delay(300);
        }

        if (pellets_left() == 0) {
            MenuState choice = win_screen();

            if (choice == MENU_STATE_GAME_1) {
                difficulty = difficulty_menu();
                reset_game();
                continue;
            }

            return MENU_STATE_HOME;
        }

        update_red_led();
        draw_game();

        uint32_t frame_time = HAL_GetTick() - frame_start;
        if (frame_time < frame_delay_ms) {
            HAL_Delay(frame_delay_ms - frame_time);
        }
    }
}