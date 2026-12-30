#pragma once

inline void ignoreLog(const char*, const char*, ...) {}
#define LOG_DBG(...) ignoreLog(__VA_ARGS__)
#define LOG_INF(...) ignoreLog(__VA_ARGS__)
#define LOG_ERR(...) ignoreLog(__VA_ARGS__)
