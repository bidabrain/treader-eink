/* 中文：配网界面测试替身：日志不输出。
 * English: Provisioning UI test stand-in: logging prints nothing. */
#pragma once
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGD(tag, ...) ((void)(tag))
