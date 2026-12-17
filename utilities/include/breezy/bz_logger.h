#ifndef BZ_LOGGER_H
#define BZ_LOGGER_H
// #################################################################################################


#include <stdint.h>
#include <stdio.h>

enum bz_log_level { BZ_LOG_DEBUG, BZ_LOG_INFO, BZ_LOG_WARN, BZ_LOG_ERROR, BZ_LOG_OFF };

// -- Configuring the Logger --
void bz_log_initialize(enum bz_log_level default_level);
void bz_log_initialize_custom(enum bz_log_level default_level, FILE *out, FILE *err);
void bz_log_set_level(uint8_t category, char *file, int line, enum bz_log_level level);

// -- Using the Logger --
void bz_debug(uint8_t category, char *file, int line, const char *message_fmt, ...);
void bz_info(uint8_t category, char *file, int line, const char *message_fmt, ...);
void bz_warn(uint8_t category, char *file, int line, const char *message_fmt, ...);
void bz_error(uint8_t category, char *file, int line, const char *message_fmt, ...);

// -- Categories for Breezy --
#define BZ_LOG_TEMP 0, __FILE__, __LINE__
#define BZ_LOG_MAIN 1, __FILE__, __LINE__
#define BZ_LOG_GRAPHICS 2, __FILE__, __LINE__
#define BZ_LOG_INPUT 3, __FILE__, __LINE__
#define BZ_LOG_SEAT 4, __FILE__, __LINE__
#define BZ_LOG_WAYLAND 5, __FILE__, __LINE__
#define BZ_LOG_LIST 6, __FILE__, __LINE__
#define BZ_LOG_WINDOW_MGMT 7, __FILE__, __LINE__
#define BZ_LOG_USER_CONFIG 8, __FILE__, __LINE__
#define BZ_LOG_WL_DISPLAY 9, __FILE__, __LINE__
#define BZ_LOG_WL_DEVICES 10, __FILE__, __LINE__
#define BZ_LOG_WL_XDG_SHELL 11, __FILE__, __LINE__
#define BZ_LOG_WL_XDG_OUTPUT 12, __FILE__, __LINE__
#define BZ_LOG_WL_XDG_DECORATION 13, __FILE__, __LINE__
#define BZ_LOG_WL_WP_VIEWPORTER 14, __FILE__, __LINE__
#define BZ_LOG_WL_WP_FRACTIONAL_SCALE 15, __FILE__, __LINE__
#define BZ_LOG_ANIMATION 16, __FILE__, __LINE__


// #################################################################################################
#endif