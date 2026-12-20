# Metalio E-Ink4-Plus：ESP32-S31。用到的驱动由 components/board/CMakeLists.txt 列出。
# Metalio E-Ink4-Plus: ESP32-S31. The drivers it uses are listed in components/board/CMakeLists.txt.
set(BOARD_TARGET esp32s31)
set(BOARD_DISPLAY_NAME "Metalio E-Ink4-Plus")
# 发布文件名里的板子标记：升级包叫 treader-metalio-<版本>-upgrade.bin，在线升级只认带自己标记的包。不写就是没有标记
# （小纸 Pico 的 treader-<版本>-upgrade.bin）。/ The board tag in release file names: the upgrade is
# treader-metalio-<version>-upgrade.bin and the online upgrade takes only packages with its own tag. Unset means no tag
# (Read Pico's treader-<version>-upgrade.bin).
set(BOARD_OTA_TAG metalio)
# 高压轨空闲多久断电（毫秒）：TreaderOS 用户反馈画面静置后发灰发黑，官方固件和 FreeInk 都是每次刷完就断，这里也是 0。
# 不写就是 8000（小纸 Pico）。/ How long the rails stay up when idle (ms): TreaderOS users saw still images drift gray;
# the stock firmware and FreeInk power down after every update, so 0 here too. Unset means 8000 (Read Pico).
set(BOARD_RAILS_IDLE_MS 0)
# 差分刷连续多少次后升一次整屏 GC16：Metalio 官方固件是 15。不写就是 14（小纸 Pico）。/ Soft updates before one is
# promoted to a full GC16: 15 in the Metalio vendor firmware. Unset means 14 (Read Pico).
set(BOARD_GC16_EVERY 15)
# 图片压成 16 级灰度前的变暗伽马（照 TreaderOS）：这块屏的中间灰阶显得比小纸还浅，淡色照片几乎看不清，压得更深。不写就
# 不调（小纸 Pico）。/ Darkening gamma before pictures are reduced to 16 grays (after TreaderOS): this panel shows mid
# grays even lighter than the Read Pico and pale photos nearly vanish, so press them darker. Unset means no change (Read
# Pico).
set(BOARD_IMAGE_GAMMA 1.6)
