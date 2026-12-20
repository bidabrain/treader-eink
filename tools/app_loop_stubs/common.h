/* 中文：调度测试替身。/ English: Scheduler test shim. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NOT_FINISHED 1
#define ESP_ERR_INVALID_STATE 2
const char* esp_err_to_name(int err);
// 板级接口（tr_board.h）里主循环用到的部分。/ The part of the board interface (tr_board.h) the loop uses.
#define TR_TOUCH_MAX_POINTS 2
typedef struct { bool active; uint16_t x,y; } tr_touch_point_t;
typedef struct { bool touched; uint8_t count; uint16_t x,y; tr_touch_point_t points[2]; } tr_touch_t;
esp_err_t tr_board_touch_read(tr_touch_t*);
#define TR_BOARD_CAP_POWER_KEY (1u << 0)
uint32_t tr_board_caps(void);
bool tr_board_take_power_key(void);
const void* tr_board_waveform(void);
typedef struct { bool mounted, present; } tr_sd_info_t;
esp_err_t tr_board_sd_get_info(tr_sd_info_t*);
esp_err_t tr_board_sd_start_probe(void);
esp_err_t tr_board_sd_check(void);
esp_err_t tr_board_sd_remount(void);
int tr_board_key_hit(int x, int y);
typedef struct { int unused; } EpdiyHighlevelState;
typedef struct { int x,y,width,height; } EpdRect;
enum EpdDrawError { EPD_DRAW_SUCCESS };
enum EpdFontFlags { EPD_DRAW_ALIGN_LEFT, EPD_DRAW_ALIGN_CENTER, EPD_DRAW_ALIGN_RIGHT };
#define MODE_DU 1
#define MODE_GL16 2
#define MODE_GC16 3
int64_t esp_timer_get_time(void);
void vTaskDelay(int);
#define pdMS_TO_TICKS(x) (x)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
void guard_draw_result(EpdiyHighlevelState*, enum EpdDrawError);
enum EpdDrawError update_display_area_with(EpdiyHighlevelState*, const void*, int, EpdRect);
enum EpdDrawError update_display_full(EpdiyHighlevelState*);
enum EpdDrawError update_display_mode(EpdiyHighlevelState*, int);
enum EpdDrawError update_display_white(EpdiyHighlevelState*);
bool display_take_white_exit(void);
void rails_idle_check(int64_t);
void enter_lock_and_sleep(EpdiyHighlevelState*, int64_t*);
bool app_lock_powers_down(void);
const char* app_settings_font_path(void);
bool ttf_font_path_is_builtin(const char*);
bool ttf_font_ready(void);
bool ttf_font_is_builtin(void);
const char* ttf_font_path(void);
int ttf_font_open(const char*);
int ttf_font_open_builtin(void);

int epd_rotated_display_width(void);
void epd_fill_triangle(int,int,int,int,int,int,uint8_t,uint8_t*);

// Treader 以后主循环多调用的接口。/ Interfaces the loop calls since Treader.
int app_settings_display_pct(void);
int64_t app_settings_lock_idle_ms(void);
void book_cover_release(void);
void pinyin_ime_unload(void);
bool tr_net_busy(void);
void tr_net_cancel(void);
bool tr_net_stop(int timeout_ms);
void tr_pin_gate(EpdiyHighlevelState* hl, int64_t* ignore_until_ms);
void tr_update_boot_cleanup(void);
bool ttf_font_sd_suspended(void);
void tr_time_restore(void);
