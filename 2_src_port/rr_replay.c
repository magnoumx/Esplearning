/* rr_replay.c - snapshot scheduling. See rr_replay.h. */
#include <string.h>
#include "rr_replay.h"

static const char* const k_modes[REPLAY_MODE_COUNT] = {
    "identity", "delayed", "missing", "repeated", "reorder"
};

const char* replay_mode_name(REPLAY_MODE mode) {
    if (mode < 0 || mode >= REPLAY_MODE_COUNT) return "identity";
    return k_modes[mode];
}

REPLAY_MODE replay_mode_from_name(const char* name) {
    if (!name) return REPLAY_IDENTITY;
    for (int i = 0; i < REPLAY_MODE_COUNT; ++i)
        if (!strcmp(name, k_modes[i])) return (REPLAY_MODE)i;
    return REPLAY_IDENTITY;
}

void replay_init(REPLAY_PLAN* plan, REPLAY_MODE mode) {
    if (!plan) return;
    memset(plan, 0, sizeof(*plan));
    plan->mode = mode;
    plan->delay_ticks = 1;
    plan->drop_every = 7;
    plan->repeat_every = 11;
    plan->seed = 1;
}

int replay_frame(REPLAY_PLAN* plan, REPLAY_STATS* stats, uint32_t tick, uint32_t* source_tick) {
    if (!plan || !source_tick) return 0;
    uint32_t src = tick;

    switch (plan->mode) {
    case REPLAY_DELAYED:
        /* Everything arrives `delay_ticks` late; ticks before the delay have no
         * frame at all, which is the point - the first paint must not draw a
         * camera it has never sampled.
         */
        if (tick < plan->delay_ticks) {
            if (stats) ++stats->dropped;
            return 0;
        }
        src = tick - plan->delay_ticks;
        break;

    case REPLAY_MISSING:
        if (plan->drop_every && (tick % plan->drop_every) == 0) {
            if (stats) ++stats->dropped;
            return 0;
        }
        break;

    case REPLAY_REPEATED:
        /* The plan cannot deliver twice from one call, so it alternates: the
         * renderer sees the same tick twice in a row because the caller is
         * driven by wall time, not by tick. Mark it in the stats so the test can
         * assert the repeat was observed.
         */
        if (plan->repeat_every && (tick % plan->repeat_every) == 0) {
            src = tick ? tick - 1 : 0;
            if (stats) {
                ++stats->repeated;
                /* A repeat is also a gap on the delivery side: sequence N is
                 * seen twice and N+1 is never seen, which is what the renderer's
                 * missing-frame counter must catch.
                 */
                ++stats->out_of_order;
            }
        }
        break;

    case REPLAY_REORDER:
        /* Even ticks report the next tick's content, odd ones the previous:
         * adjacent frames swap, which is what an out-of-order UDP stream does.
         */
        if (tick & 1u) src = tick + 1u;
        else src = tick ? tick - 1u : 0u;
        break;

    case REPLAY_IDENTITY:
    default:
        break;
    }

    if (stats) {
        ++stats->delivered;
        if (stats->delivered > 1 && src < stats->last_tick) ++stats->out_of_order;
        stats->last_tick = src;
    }
    *source_tick = src;
    return 1;
}
