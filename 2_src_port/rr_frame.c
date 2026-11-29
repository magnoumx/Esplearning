/* rr_frame.c - frame timing accounting. See rr_frame.h. */
#include <string.h>
#include "rr_frame.h"

void frame_stats_reset(FRAME_STATS* s) {
    if (s) memset(s, 0, sizeof(*s));
}

void frame_publish(FRAME_SNAPSHOT* snap, FRAME_STATS* stats,
                   uint32_t tick, uint32_t acquire_ms, int entities, int camera_valid,
                   uint64_t generation, uint32_t now) {
    if (!snap) return;
    snap->seq += 1;
    snap->tick = tick;
    snap->acquire_ms = acquire_ms;
    snap->publish_ms = now;
    snap->entities = entities;
    snap->camera_valid = camera_valid;

    if (stats) {
        /* A frame that changes world/model mid-read is a mixed frame: entities
         * and camera came from two different scenes. Counting it here is the
         * only place that sees both the previous and the new generation.
         */
        if (snap->generation && generation && snap->generation != generation)
            ++stats->generation_mismatch;
        ++stats->published;
        stats->acquire_last = acquire_ms;
        if (acquire_ms > stats->acquire_max) stats->acquire_max = acquire_ms;
    }
    snap->generation = generation;
}

void frame_reject(FRAME_STATS* stats) {
    if (stats) ++stats->rejected;
}

void frame_note_camera(FRAME_SNAPSHOT* snap, uint32_t tick) {
    if (snap) snap->camera_tick = tick;
}

/* Staleness budget: three presentation intervals, clamped to 40-200 ms.
 * A fixed 90 ms meant "stale" at 20 fps and "never stale" at 144 fps, which is
 * why the counter disagreed with what the eye saw.
 */
uint32_t pose_reuse_window(uint32_t tick_period_ms) {
    if (!tick_period_ms) return 4u;              /* clock unavailable: keep 4 */
    uint32_t w = tick_period_ms;
    if (w < 2u) w = 2u;
    if (w > 64u) w = 64u;
    return w;
}

uint32_t pose_hold_window(uint32_t tick_period_ms) {
    if (!tick_period_ms) return 100u;          /* clock unavailable: shipped value */
    uint32_t w = tick_period_ms * 2u;
    if (w < 16u) w = 16u;
    if (w > 200u) w = 200u;
    return w;
}

uint32_t pose_hold_window_mesh(uint32_t tick_period_ms) {
    if (!tick_period_ms) return 150u;
    uint32_t w = tick_period_ms * 3u;
    if (w < 24u) w = 24u;
    if (w > 240u) w = 240u;
    return w;
}

/* The whole reuse decision, in one testable place. The window is an upper
 * bound; the clock is the authority. If the simulation clock advanced, the pose
 * is stale no matter how recently it was read - that conjunct is what makes a
 * 50 ms window safe, so it lives here rather than at each call site.
 */
int pose_reuse_allowed(uint32_t elapsed_ms, uint32_t window_ms, int clock_changed) {
    if (clock_changed) return 0;
    return elapsed_ms < window_ms;
}

void frame_pose_fresh(FRAME_STATS* s) { if (s) ++s->poses_fresh; }

void frame_pose_reused(FRAME_STATS* s, uint32_t age_ms) {
    if (!s) return;
    ++s->poses_reused;
    if (age_ms > s->pose_age_max) s->pose_age_max = age_ms;
}

void frame_pose_discontinuous(FRAME_STATS* s) { if (s) ++s->poses_discontinuous; }

void frame_split_retry(FRAME_STATS* s) { if (s) ++s->split_retries; }

uint32_t frame_stale_budget(const FRAME_STATS* s) {
    uint32_t interval = frame_interval_mean(s);
    if (!interval) interval = 16;
    uint32_t budget = interval * 3u;
    if (budget < 40u) budget = 40u;
    if (budget > 200u) budget = 200u;
    return budget;
}

void frame_render(FRAME_SNAPSHOT* snap, FRAME_STATS* stats,
                  uint32_t render_ms, uint32_t interval_ms, uint32_t now,
                  uint32_t budget_ms) {
    if (!snap) return;

    /* Age is only meaningful when the frame was published before it was painted.
     * The harness publishes after painting (it builds the scene, draws, then
     * stamps), and a naive subtraction then wraps to ~4.29e9 ms. Guard both
     * directions and treat a publish timestamp in the future as age 0.
     */
    uint32_t age = 0;
    if (snap->publish_ms && now >= snap->publish_ms)
        age = now - snap->publish_ms;
    else if (snap->publish_ms && now < snap->publish_ms)
        age = 0;
    if (age > 5000) age = 5000;   /* clamp: anything past 5 s is a stale counter */

    if (stats) {
        ++stats->paint_count;
        stats->render_last = render_ms;
        stats->interval_last = interval_ms;
        stats->age_last = age;
        if (render_ms > stats->render_max) stats->render_max = render_ms;
        if (interval_ms > stats->interval_max) stats->interval_max = interval_ms;
        if (age > stats->age_max) stats->age_max = age;
        stats->render_sum += render_ms;
        stats->age_sum += age;
        stats->interval_sum += interval_ms;
        if (budget_ms && age > budget_ms) ++stats->stale;
    }
}

uint32_t frame_age_mean(const FRAME_STATS* s) {
    if (!s || !s->paint_count) return 0;
    return (uint32_t)(s->age_sum / s->paint_count);
}

uint32_t frame_render_mean(const FRAME_STATS* s) {
    if (!s || !s->paint_count) return 0;
    return (uint32_t)(s->render_sum / s->paint_count);
}

uint32_t frame_interval_mean(const FRAME_STATS* s) {
    if (!s || !s->paint_count) return 0;
    return (uint32_t)(s->interval_sum / s->paint_count);
}

/* One painter thread owns this state, exactly like the overlay's paint path. */
void frame_paint_seq(FRAME_SNAPSHOT* snap, FRAME_STATS* stats) {
    static uint32_t last_seq;
    if (!snap || !stats) return;
    uint32_t seq = snap->seq;
    if (last_seq && seq == last_seq) ++stats->repeated;
    else if (last_seq && seq > last_seq + 1) stats->missing += seq - last_seq - 1;
    else if (last_seq && seq < last_seq) ++stats->reordered;
    if (snap->camera_tick && snap->tick > snap->camera_tick) ++stats->camera_skew;
    last_seq = seq;
}
