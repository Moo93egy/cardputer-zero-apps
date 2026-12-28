/* LVGL 9.5 configuration for ZeroRouter. One file for the SDL simulator and the device.
 * Based on the CardputerZero Template config (MIT, M5Stack CardputerZero Community). */
#ifndef LV_CONF_H
#define LV_CONF_H

#ifndef USE_DESKTOP
#define USE_DESKTOP 0
#endif

#define LV_COLOR_DEPTH 16

/* The C library allocator: no fixed LVGL heap that could run out on a big list. */
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

/* LVGL is used from the UI thread only. */
#define LV_USE_OS LV_OS_NONE

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

/* LVGL's default assert handler is while(1): the app would freeze with the screen stuck.
 * abort() instead, so the crash handler writes a report and the launcher gets the screen back. */
#define LV_USE_ASSERT_NULL 1
#define LV_USE_ASSERT_MALLOC 1
#define LV_ASSERT_HANDLER_INCLUDE <stdlib.h>
#define LV_ASSERT_HANDLER abort();

#if !USE_DESKTOP
#define LV_USE_LINUX_FBDEV 1
#define LV_LINUX_FBDEV_RENDER_MODE LV_DISPLAY_RENDER_MODE_PARTIAL
#define LV_LINUX_FBDEV_BUFFER_COUNT 0
#define LV_LINUX_FBDEV_BUFFER_SIZE 60
#define LV_LINUX_FBDEV_MMAP 1
#endif
#define LV_USE_LINUX_DRM 0
#define LV_USE_EVDEV 0
#define LV_USE_SDL 0

#define LV_DEF_REFR_PERIOD 16

#define LV_USE_FREETYPE 1
#define LV_FREETYPE_CACHE_FT_GLYPH_CNT 256
#define LV_FONT_MONTSERRAT_12 1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_18 1
#define LV_FONT_MONTSERRAT_32 1
#define LV_USE_FONT_PLACEHOLDER 1

#define LV_USE_THEME_DEFAULT 0
#define LV_CACHE_DEF_SIZE (512 * 1024)

#define LV_USE_LABEL 1
#define LV_USE_BAR 1
#define LV_USE_CANVAS 1
#define LV_USE_QRCODE 1
#define LV_USE_CHART 1
#define LV_USE_LINE 1
#define LV_USE_IMAGE 1
#define LV_USE_FLEX 1
#define LV_USE_GRID 1

#define LV_USE_PERF_MONITOR 0
#define LV_USE_SYSMON 0


/* Arabic and other right-to-left text: bidi reordering, and Arabic letters joined into their
 * connected forms (the bundled DejaVu fonts have the Arabic presentation forms). */
#define LV_USE_BIDI 1
#define LV_BIDI_BASE_DIR_DEF LV_BASE_DIR_AUTO
#define LV_USE_ARABIC_PERSIAN_CHARS 1

#endif /* LV_CONF_H */
