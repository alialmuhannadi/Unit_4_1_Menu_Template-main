#include "Menu.h"
#include "LCD.h"
#include "InputHandler.h"
#include "Joystick.h"
#include "Buzzer.h"
#include "PWM.h"
#include "stm32l4xx_hal.h"
#include "adc.h"

#include <stdio.h>

extern ST7789V2_cfg_t cfg0;
extern Joystick_cfg_t joystick_cfg;
extern Joystick_t joystick_data;
extern Buzzer_cfg_t buzzer_cfg;
extern PWM_cfg_t pwm_cfg;
extern ADC_HandleTypeDef hadc1;

#define GREEN_LED_PORT GPIOA
#define GREEN_LED_PIN  GPIO_PIN_5

static const char* menu_options[] = {
    "PAC-MAN",
    "STM BLASTER",
    "SUBWAY RUN"
};

#define NUM_MENU_OPTIONS 3
#define MENU_FRAME_TIME_MS 30

// Menu background music notes
static const uint16_t menu_melody[] = {
    659, 784, 988, 784,
    659, 784, 1047, 988,
    880, 988, 784, 659,
    523, 659, 784, 988
};

#define MENU_MELODY_LEN (sizeof(menu_melody) / sizeof(menu_melody[0]))
#define MENU_NOTE_TIME_MS 140
#define MENU_NOTE_GAP_MS 40

static uint8_t music_index = 0;
static uint32_t music_timer = 0;
static uint8_t music_playing_note = 0;

// Used to blink the green LED on the menu
static uint32_t led_blink_tick = 0;
static uint8_t led_blink_state = 0;


// Updates the LED while the menu is open
static void Menu_UpdateLEDs(void)
{
    uint32_t now = HAL_GetTick();

    if (now - led_blink_tick >= 250) {
        led_blink_tick = now;
        led_blink_state = !led_blink_state;

        HAL_GPIO_WritePin(GREEN_LED_PORT,
                          GREEN_LED_PIN,
                          led_blink_state ? GPIO_PIN_SET : GPIO_PIN_RESET);

        PWM_SetDuty(&pwm_cfg, led_blink_state ? 80 : 0);
    }
}


// Reads the potentiometer on PA6 and turns it into a volume value
static uint8_t Pot_GetVolume(void)
{
    ADC_ChannelConfTypeDef sConfig = {0};

    uint32_t adc_sum = 0;
    uint32_t adc_value = 0;

    sConfig.Channel = ADC_CHANNEL_11;
    sConfig.Rank = ADC_REGULAR_RANK_1;
    sConfig.SamplingTime = ADC_SAMPLETIME_247CYCLES_5;
    sConfig.SingleDiff = ADC_SINGLE_ENDED;
    sConfig.OffsetNumber = ADC_OFFSET_NONE;
    sConfig.Offset = 0;

    HAL_ADC_ConfigChannel(&hadc1, &sConfig);

    // Take more than one reading so the sound does not jump too much
    for (int i = 0; i < 10; i++) {
        HAL_ADC_Start(&hadc1);

        if (HAL_ADC_PollForConversion(&hadc1, 10) == HAL_OK) {
            adc_sum += HAL_ADC_GetValue(&hadc1);
        }

        HAL_ADC_Stop(&hadc1);
    }

    adc_value = adc_sum / 10;

    uint8_t volume = (adc_value * 100) / 4095;

    // This makes the lowest part of the potentiometer fully silent
    if (volume < 8) {
        volume = 0;
    }

    return volume;
}


// Plays one tone with the current potentiometer volume
static void Menu_BuzzerTone(uint16_t freq)
{
    if (freq == 0) {
        __HAL_TIM_SET_COMPARE(buzzer_cfg.htim, buzzer_cfg.channel, 0);
        return;
    }

    uint8_t volume = Pot_GetVolume();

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


// Stops the menu music
static void Menu_StopMusic(void)
{
    __HAL_TIM_SET_COMPARE(buzzer_cfg.htim, buzzer_cfg.channel, 0);
}


// Keeps the menu melody running without stopping the whole menu
static void Menu_UpdateMusic(void)
{
    uint32_t now = HAL_GetTick();

    if (music_playing_note) {
        if (now - music_timer >= MENU_NOTE_TIME_MS) {
            Menu_BuzzerTone(0);
            music_timer = now;
            music_playing_note = 0;
        }
    }
    else {
        if (now - music_timer >= MENU_NOTE_GAP_MS) {
            Menu_BuzzerTone(menu_melody[music_index]);

            music_index++;

            if (music_index >= MENU_MELODY_LEN) {
                music_index = 0;
            }

            music_timer = now;
            music_playing_note = 1;
        }
    }
}


// Small Pac-Man style logo
static void draw_pacman_logo(int x, int y)
{
    LCD_Draw_Circle(x + 13, y + 13, 10, 6, 1);

    LCD_Draw_Line(x + 13, y + 13, x + 23, y + 7, 0);
    LCD_Draw_Line(x + 13, y + 13, x + 23, y + 19, 0);
    LCD_Draw_Line(x + 14, y + 13, x + 23, y + 13, 0);

    LCD_Draw_Rect(x + 32, y + 12, 3, 3, 1, 1);
    LCD_Draw_Rect(x + 40, y + 12, 3, 3, 1, 1);

    LCD_Draw_Rect(x + 49, y + 8, 14, 13, 2, 1);
    LCD_Draw_Circle(x + 53, y + 12, 2, 1, 1);
    LCD_Draw_Circle(x + 59, y + 12, 2, 1, 1);
}


// Small STM Blaster style logo
static void draw_blaster_logo(int x, int y)
{
    LCD_Draw_Circle(x + 17, y + 14, 13, 1, 0);
    LCD_Draw_Circle(x + 17, y + 14, 8, 7, 0);
    LCD_Draw_Circle(x + 17, y + 14, 3, 2, 1);

    LCD_Draw_Line(x + 4, y + 14, x + 30, y + 14, 1);
    LCD_Draw_Line(x + 17, y + 1, x + 17, y + 27, 1);

    LCD_Draw_Rect(x + 38, y + 12, 22, 6, 6, 1);
    LCD_Draw_Rect(x + 53, y + 18, 7, 8, 6, 1);
    LCD_Draw_Line(x + 60, y + 15, x + 66, y + 15, 1);
}


// Small Subway Runner style logo
static void draw_runner_logo(int x, int y)
{
    LCD_Draw_Line(x + 5, y + 2, x + 0, y + 28, 13);
    LCD_Draw_Line(x + 35, y + 2, x + 40, y + 28, 13);
    LCD_Draw_Line(x + 20, y + 2, x + 20, y + 28, 1);

    LCD_Draw_Rect(x + 18, y + 5, 4, 8, 1, 1);
    LCD_Draw_Rect(x + 18, y + 18, 4, 8, 1, 1);

    LCD_Draw_Circle(x + 55, y + 8, 4, 6, 1);
    LCD_Draw_Rect(x + 51, y + 13, 8, 9, 3, 1);

    LCD_Draw_Line(x + 51, y + 16, x + 45, y + 20, 6);
    LCD_Draw_Line(x + 59, y + 16, x + 65, y + 20, 6);

    LCD_Draw_Line(x + 53, y + 22, x + 48, y + 29, 1);
    LCD_Draw_Line(x + 57, y + 22, x + 63, y + 29, 1);
}


// Draws the home menu screen
static void render_home_menu(MenuSystem* menu)
{
    LCD_Fill_Buffer(0);

    LCD_Draw_Rect(4, 4, 232, 232, 13, 0);
    LCD_Draw_Rect(8, 8, 224, 224, 1, 0);

    LCD_printString("NAF", 91, 15, 10, 3);
    LCD_printString("ARCADES", 44, 45, 6, 3);

    LCD_Draw_Line(28, 78, 212, 78, 13);

    for (int i = 0; i < NUM_MENU_OPTIONS; i++) {
        uint16_t y = 91 + (i * 42);

        if (i == menu->selected_option) {
            LCD_printString(">", 22, y + 4, 10, 2);
            LCD_Draw_Line(42, y + 28, 212, y + 28, 6);
        }

        if (i == 0) {
            draw_pacman_logo(38, y - 4);
            LCD_printString((char*)menu_options[i], 112, y + 4, 6, 2);
        }
        else if (i == 1) {
            draw_blaster_logo(38, y - 4);
            LCD_printString((char*)menu_options[i], 105, y + 4, 7, 2);
        }
        else {
            draw_runner_logo(38, y - 4);
            LCD_printString((char*)menu_options[i], 108, y + 4, 3, 2);
        }
    }

    LCD_Draw_Line(30, 218, 210, 218, 13);

    LCD_printString("UP/DOWN MOVE", 42, 204, 1, 1);
    LCD_printString("BT3 SELECT", 62, 224, 3, 1);

    LCD_Refresh(&cfg0);
}


// Starts the menu at the first option
void Menu_Init(MenuSystem* menu)
{
    menu->selected_option = 0;
}


// Runs the main menu until the user selects a game
MenuState Menu_Run(MenuSystem* menu)
{
    static Direction last_direction = CENTRE;
    MenuState selected_game = MENU_STATE_HOME;

    music_index = 0;
    music_timer = HAL_GetTick();
    music_playing_note = 0;

    led_blink_tick = HAL_GetTick();
    led_blink_state = 0;

    while (1) {
        uint32_t frame_start = HAL_GetTick();

        Input_Read();
        Joystick_Read(&joystick_cfg, &joystick_data);

        Menu_UpdateMusic();
        Menu_UpdateLEDs();

        Direction current_direction = joystick_data.direction;

        if (current_direction == S && last_direction != S) {
            menu->selected_option++;

            if (menu->selected_option >= NUM_MENU_OPTIONS) {
                menu->selected_option = 0;
            }

            Menu_BuzzerTone(1200);
        }
        else if (current_direction == N && last_direction != N) {
            if (menu->selected_option == 0) {
                menu->selected_option = NUM_MENU_OPTIONS - 1;
            }
            else {
                menu->selected_option--;
            }

            Menu_BuzzerTone(1000);
        }

        last_direction = current_direction;

        if (current_input.btn3_pressed) {
            Menu_BuzzerTone(1600);
            HAL_Delay(80);

            Menu_StopMusic();

            HAL_GPIO_WritePin(GREEN_LED_PORT,
                              GREEN_LED_PIN,
                              GPIO_PIN_RESET);

            PWM_SetDuty(&pwm_cfg, 0);

            if (menu->selected_option == 0) {
                selected_game = MENU_STATE_GAME_1;
            }
            else if (menu->selected_option == 1) {
                selected_game = MENU_STATE_GAME_2;
            }
            else if (menu->selected_option == 2) {
                selected_game = MENU_STATE_GAME_3;
            }

            current_input.btn3_pressed = 0;
            break;
        }

        render_home_menu(menu);

        uint32_t frame_time = HAL_GetTick() - frame_start;

        if (frame_time < MENU_FRAME_TIME_MS) {
            HAL_Delay(MENU_FRAME_TIME_MS - frame_time);
        }
    }

    Menu_StopMusic();

    HAL_GPIO_WritePin(GREEN_LED_PORT,
                      GREEN_LED_PIN,
                      GPIO_PIN_RESET);

    PWM_SetDuty(&pwm_cfg, 0);

    return selected_game;
}