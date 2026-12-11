#ifndef _MATRON_MAIN_H_
#define _MATRON_MAIN_H_

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

int matron_main(int argc, char **argv);
void matron_cleanup(void);
// true after initialization, including command workers and jack
bool matron_initialized(void);

#ifdef __cplusplus
}
#endif

#endif
