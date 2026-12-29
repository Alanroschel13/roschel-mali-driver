#pragma once
#include <vulkan/vulkan_core.h>
#ifndef ROSCHEL_VERSION
#define ROSCHEL_VERSION "dev"
#endif
#define ROSCHEL_NAME "Roschel Mali Driver"

// log.c: one line to the log file (and logcat on Android). Lines before log_open() are kept and written once the file is open
void log_open(void);
void log_line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// watch.c: the function the caller gets for this name, given the stock driver's own. Returns the stock one when there is nothing to watch
PFN_vkVoidFunction watch(const char *name, PFN_vkVoidFunction stock);
