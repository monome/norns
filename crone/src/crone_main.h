#ifndef _CRONE_MAIN_H_
#define _CRONE_MAIN_H_

int crone_main();
void crone_stop_input();
void crone_stop_audio();
// finish accepted writes after command callbacks and audio have stopped
void crone_finish_disk();
// close clients after disk work has finished
void crone_cleanup();

#endif
