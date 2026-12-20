#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# 提取真实相位调度函数，模拟 DMA 结束和任务汇合边界。/ Exercise production phase scheduling with mocked DMA and task joins.
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
source_path = Path(sys.argv[1]) if len(sys.argv) > 1 else root / 'drivers/epdiy/src/output_lcd/render_lcd.c'
source = source_path.read_text()
start = source.index('static void IRAM_ATTR handle_lcd_frame_done(')
end = source.index('__attribute__', start)
production = source[start:end]
harness = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#define IRAM_ATTR
#define NUM_RENDER_THREADS 2
#define EPD_DRAW_EMPTY_LINE_QUEUE 0x400
#define pdFALSE 0
#define pdTRUE 1
#define portMAX_DELAY -1
#define pdMS_TO_TICKS(ms) (ms)
#define portYIELD_FROM_ISR() ((void)0)
#define ESP_LOGE(...) ((void)0)
typedef int BaseType_t;
typedef void (*frame_done_func_t)(void*);
typedef struct { int current, last; } LineQueue_t;
typedef struct {
 int lines_consumed, lines_total, error, current_frame, cycle_frames;
 int frame_done, feed_done_smphr[2], feed_tasks[2];
 LineQueue_t line_queues[2];
} RenderContext_t;
static RenderContext_t *active;
static frame_done_func_t done_cb;
static int notifications, joins, phases, mode, failure, aborts;
// failure：0 正常；1 扫描提前结束；2 生产者欠载；3 驱动报 DMA 错位；4 帧结束信号不来（仅 S31 有超时）。
// failure: 0 normal; 1 short scan; 2 producer underrun; 3 driver reports DMA desync; 4 no end-of-frame (S31 timeout only).
static void epd_lcd_frame_done_cb(frame_done_func_t cb, void *ctx) {
 done_cb=cb; if (ctx) active=ctx;
}
static void epd_lcd_line_source_cb(void *cb, void *ctx) {(void)cb; (void)ctx;}
static bool epd_lcd_scan_failed(void) {return failure == 3;}
static void epd_lcd_abort_frame(void) {aborts++; done_cb=NULL;}
static void xSemaphoreGiveFromISR(int sem, int *awoken) {(void)sem; (void)awoken;}
static void epd_set_mode(int m) {mode=m;}
static int xPortGetCoreID(void) {return 0;}
static void prepare_context_for_next_frame(RenderContext_t *ctx) {
 phases++; joins=0; ctx->lines_consumed=0;
}
static void xTaskNotifyGive(int task) {(void)task; notifications++;}
static int xSemaphoreTake(int sem, int timeout) {
 if (sem == 10) {
  // 超时场景：等帧结束和收迟到信号都拿不到。/ Timeout case: neither the wait nor the late-signal drain succeeds.
  if (failure == 4) {assert(timeout != portMAX_DELAY); return pdFALSE;}
  active->lines_consumed = failure == 1 ? 676 : 688;
  if (failure == 2) active->error = EPD_DRAW_EMPTY_LINE_QUEUE;
  active->line_queues[0]=(LineQueue_t){11,12};
  active->line_queues[1]=(LineQueue_t){39,40};
  if (!failure) active->line_queues[0]=active->line_queues[1]=(LineQueue_t){5,5};
  assert(done_cb); done_cb(active);
 } else { joins++; }
 return pdTRUE;
}
static void lq_reset(LineQueue_t *q) {
 assert(joins==2); q->current=q->last=0;
}
static void vTaskDelay(int ticks) {(void)ticks;}
'''
tests = r'''
int main(void) {
#if defined(CONFIG_IDF_TARGET_ESP32S31)
 const int cases = 5;
#else
 const int cases = 4;
#endif
 for (failure=0; failure<cases; failure++) {
  RenderContext_t ctx={.lines_total=688,.cycle_frames=36,.frame_done=10,
   .feed_done_smphr={11,12},.feed_tasks={0,1}};
  notifications=joins=phases=aborts=0;
  lcd_do_update(&ctx);
  assert(mode==0 && !done_cb);
  if (failure) {
   assert(ctx.error & EPD_DRAW_EMPTY_LINE_QUEUE);
   assert(phases==1 && notifications==2 && joins==2);
   assert(aborts == (failure == 4));
   assert(ctx.line_queues[0].current==ctx.line_queues[0].last);
   assert(ctx.line_queues[1].current==ctx.line_queues[1].last);
  } else assert(!ctx.error && phases==36 && ctx.current_frame==36 && !aborts);
 }
#if defined(CONFIG_IDF_TARGET_ESP32S31)
 puts("LCD lifecycle PASS (S31): incomplete scan, underrun, DMA desync, frame timeout, join-before-reset, normal phases");
#else
 puts("LCD lifecycle PASS (S3): incomplete scan, underrun, DMA desync, join-before-reset, normal phases");
#endif
}
'''
out = root / 'build/book-tests'
out.mkdir(parents=True, exist_ok=True)
cfile = out / 'lcd_frame_lifecycle.c'
cfile.write_text(harness + production + tests)
# 小纸 Pico（S3，一直等）和 Metalio（S31，帧超时）两条路径各编一次。
# Build once for each path: Read Pico (S3, waits forever) and Metalio (S31, frame timeout).
for suffix, defines in (('s3', []), ('s31', ['-DCONFIG_IDF_TARGET_ESP32S31'])):
    binary = out / f'lcd_frame_lifecycle_{suffix}'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Wno-unused-function',
                    '-fsanitize=address,undefined', '-g', *defines, str(cfile), '-o', str(binary)],
                   check=True)
    subprocess.run([str(binary)], check=True)
