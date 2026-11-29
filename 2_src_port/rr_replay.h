/* rr_replay.h - snapshot scheduling for deterministic playback.
 *
 * The reader publishes a frame, the renderer consumes it. Bugs appear when those
 * two disagree about timing, so this module reproduces the disagreement on
 * demand instead of waiting for the network to produce it:
 *
 *   identity  - every frame delivered once, in order
 *   delayed   - frames arrive one tick late
 *   missing   - every Nth frame is dropped
 *   repeated  - every Nth frame is delivered twice
 *   reorder   - adjacent frames swap
 *
 * Each mode is a pure function of the tick number, so a capture is reproducible
 * byte for byte.
 */
#ifndef RR_REPLAY_H
#define RR_REPLAY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    REPLAY_IDENTITY = 0,
    REPLAY_DELAYED,
    REPLAY_MISSING,
    REPLAY_REPEATED,
    REPLAY_REORDER,
    REPLAY_MODE_COUNT
} REPLAY_MODE;

typedef struct {
    REPLAY_MODE mode;
    uint32_t    delay_ticks;    /* REPLAY_DELAYED                    */
    uint32_t    drop_every;     /* REPLAY_MISSING: 0 disables        */
    uint32_t    repeat_every;   /* REPLAY_REPEATED: 0 disables       */
    uint32_t    seed;           /* reserved for future jitter        */
} REPLAY_PLAN;

/* Counters a test asserts on. */
typedef struct {
    uint32_t delivered;    /* frames handed to the renderer         */
    uint32_t dropped;      /* frames the plan suppressed            */
    uint32_t repeated;     /* frames delivered more than once       */
    uint32_t out_of_order; /* frames whose tick went backwards      */
    uint32_t last_tick;
} REPLAY_STATS;

void replay_init(REPLAY_PLAN* plan, REPLAY_MODE mode);

/* Decides whether frame `tick` is delivered, and returns the tick the renderer
 * should use (which can be an older one when the plan reorders or delays).
 * Returns 0 when the frame is dropped.
 */
int replay_frame(REPLAY_PLAN* plan, REPLAY_STATS* stats, uint32_t tick, uint32_t* source_tick);

const char* replay_mode_name(REPLAY_MODE mode);
REPLAY_MODE replay_mode_from_name(const char* name);

#ifdef __cplusplus
}
#endif

#endif /* RR_REPLAY_H */
