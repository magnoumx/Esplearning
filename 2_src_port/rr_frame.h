/* rr_frame.h - frame timing accounting for the reader and the renderer.
 *
 * Four numbers get conflated in ordinary overlay code, and every "the ESP lags"
 * report is ambiguous because of it:
 *
 *   acquisition   how long reading the scene took          (reader work)
 *   age           how old the sample is when it is painted (publication delay)
 *   render        how long the paint itself took           (draw work)
 *   interval      how long the compositor held the frame   (presentation)
 *
 * This module keeps them apart. It is deliberately dependency-free so the
 * offline harness can link it and assert on the same numbers the overlay logs.
 */
#ifndef RR_FRAME_H
#define RR_FRAME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t seq;              /* publication sequence, monotonically growing */
    uint32_t tick;             /* reader tick at which the scene was sampled   */
    uint32_t acquire_ms;       /* acquisition duration                        */
    uint32_t publish_ms;       /* timeGetTime() when the snapshot was published */
    uint32_t camera_tick;      /* tick the camera was last refreshed at       */
    uint64_t generation;       /* world/model identity this frame belongs to  */
    int      entities;
    int      camera_valid;
} FRAME_SNAPSHOT;

typedef struct {
    /* delivered frames */
    uint32_t published;
    uint32_t rejected;         /* publication skipped: invalid or stale       */
    uint32_t stale;            /* painted with a snapshot older than budget   */
    uint32_t repeated;         /* painted the same sequence twice             */
    uint32_t reordered;        /* a frame arrived with a lower sequence       */
    uint32_t missing;          /* sequence gap observed on the render side    */
    uint32_t dropped;          /* never painted before the next one arrived   */

    /* timing, all in milliseconds */
    uint32_t acquire_last, acquire_max;
    uint32_t age_last, age_max;
    uint32_t render_last, render_max;
    uint32_t interval_last, interval_max;

    /* pose sampling: the bone reader reuses a pose while the simulation clock
     * has not advanced. These count what actually happened, because "the
     * skeleton is a frame behind" is otherwise indistinguishable from "the
     * skeleton was never re-read". */
    uint32_t poses_fresh;      /* rigs read this pass                        */
    uint32_t poses_reused;     /* rigs served from the pose cache            */
    uint32_t poses_discontinuous; /* rig changed: bone count, mesh or root    */
    uint32_t pose_age_max;     /* oldest reused pose, milliseconds           */
    uint32_t split_retries;    /* snapshots re-read because the tick split   */
    uint32_t generation_mismatch; /* frame carries entities from two worlds  */
    uint32_t camera_skew;         /* camera tick older than the entity tick  */

    /* derived, recomputed on demand */
    uint32_t paint_count;
    uint64_t age_sum, render_sum, interval_sum;
} FRAME_STATS;

void frame_stats_reset(FRAME_STATS* s);

/* Reader side: stamps a snapshot as it is published. `now` is timeGetTime(). */
void frame_publish(FRAME_SNAPSHOT* snap, FRAME_STATS* stats,
                   uint32_t tick, uint32_t acquire_ms, int entities, int camera_valid,
                   uint64_t generation, uint32_t now);

/* Reader side: a snapshot that failed validation never becomes a frame. */
void frame_reject(FRAME_STATS* stats);

/* Camera freshness: the camera is refreshed on the paint path, so its tick is
 * reported separately from the entity tick. A camera tick older than the entity
 * tick means the projection uses a pose from a previous frame.
 */
void frame_note_camera(FRAME_SNAPSHOT* snap, uint32_t tick);

/* Renderer side: records what was actually painted. `budget_ms` is the age past
 * which a sample counts as stale (0 disables the check).
 */
void frame_render(FRAME_SNAPSHOT* snap, FRAME_STATS* stats,
                  uint32_t render_ms, uint32_t interval_ms, uint32_t now,
                  uint32_t budget_ms);

/* Pose reuse window, derived from the simulation tick period.
 *
 * The reader reuses a cached skeleton while the simulation clock has not
 * advanced: within one tick nothing in the animation has changed. The window was
 * a literal 4 ms, which at the measured 50 ms tick meant roughly 92% of the
 * reads inside a tick were redundant re-reads of identical bytes. Returns the
 * tick period clamped to 2..64 ms, or 4 ms when the period is unknown (0), so
 * behaviour is unchanged when the clock is unavailable.
 */
uint32_t pose_reuse_window(uint32_t tick_period_ms);

/* How long a last-good pose may be held across a read gap, derived from the
 * simulation tick. Two windows exist because two things are held: the cham
 * silhouette (2 ticks) and the skeleton (3 ticks - bones tolerate a longer gap
 * than a filled silhouette, and the shipped values were 100/150 ms at the
 * measured 50 ms tick). Clamped so a long tick cannot freeze a body on screen.
 */
/* The reuse decision: window is an upper bound, the clock is the authority. */
int pose_reuse_allowed(uint32_t elapsed_ms, uint32_t window_ms, int clock_changed);

uint32_t pose_hold_window(uint32_t tick_period_ms);       /* chams    */
uint32_t pose_hold_window_mesh(uint32_t tick_period_ms);  /* skeleton */

/* Pose accounting. `fresh` adds one rig read, `reused` adds one cache hit with
 * its age, `discontinuous` adds one rig change. */
void frame_pose_fresh(FRAME_STATS* s);
void frame_pose_reused(FRAME_STATS* s, uint32_t age_ms);
void frame_pose_discontinuous(FRAME_STATS* s);
void frame_split_retry(FRAME_STATS* s);

/* Paint-side sequence accounting: repeated, missing, reordered and camera
 * skew for the frame actually painted. One owner so the overlay and the
 * harness count the same way.
 */
void frame_paint_seq(FRAME_SNAPSHOT* snap, FRAME_STATS* stats);

/* Derived means; 0 when nothing has been painted. */
/* Staleness budget derived from the measured presentation interval. */
uint32_t frame_stale_budget(const FRAME_STATS* s);
uint32_t frame_age_mean(const FRAME_STATS* s);
uint32_t frame_render_mean(const FRAME_STATS* s);
uint32_t frame_interval_mean(const FRAME_STATS* s);

#ifdef __cplusplus
}
#endif

#endif /* RR_FRAME_H */
