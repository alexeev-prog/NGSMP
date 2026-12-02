#ifndef CAVA_H
#define CAVA_H

/**
 * @brief CAVA visualizer bridge.
 *
 * Spawns the `cava` console audio visualizer as a child process, reads its raw
 * ASCII frames from a pipe and exposes smoothed bar levels for the UI.
 */

int cava_start(int bars, int framerate);
void cava_stop(void);
int cava_is_running(void);
int cava_bar_count(void);
int cava_snapshot(float* out, int max_bars);

#endif
