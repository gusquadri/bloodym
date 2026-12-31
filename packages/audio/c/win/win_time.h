#ifndef BYM_WIN_TIME_H
#define BYM_WIN_TIME_H

#include <time.h>

#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME 0
#endif

int clock_gettime(int clk_id, struct timespec *tp);

#endif
