// diagnostic logging. implementations must avoid blocking shutdown on
// stdio locks or full pipes and sockets
#pragma once

#include <stdio.h>

// output may be partial or dropped. regular-file writes may block
// preserves errno
void norns_log(FILE *stream, const char *format, ...) __attribute__((format(printf, 2, 3)));
