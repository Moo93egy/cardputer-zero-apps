// LVGL 9.5 configuration for LabDash. Unset options take LVGL's defaults (lv_conf_internal.h).
#ifndef LV_CONF_H
#define LV_CONF_H

#ifndef USE_DESKTOP
#define USE_DESKTOP 0
#endif

#define LV_COLOR_DEPTH 16
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_USE_OS LV_OS_NONE

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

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

#define LV_DEF_REFR_PERIOD 33

// DejaVu through FreeType for full Unicode (torrent and monitor names), Montserrat as the fallback
// for the LV_SYMBOL icons.
#define LV_USE_FREETYPE 1
#define LV_FREETYPE_CACHE_FT_GLYPH_CNT 256
#define LV_FONT_MONTSERRAT_12 1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_16 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14
#define LV_USE_FONT_PLACEHOLDER 1

#define LV_USE_THEME_DEFAULT 0
#define LV_USE_LABEL 1
#define LV_USE_LINE 1
#define LV_USE_FLEX 1
#define LV_USE_SNAPSHOT 1
#define LV_USE_PERF_MONITOR 0
#define LV_USE_SYSMON 0

#endif /* LV_CONF_H */
