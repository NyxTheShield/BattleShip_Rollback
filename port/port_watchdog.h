#pragma once

/**
 * port_watchdog.h — background hang-detection for the cooperative scheduler.
 *
 * The PC port runs the game inside cooperative coroutines. If any coroutine
 * enters an unyielded spin loop (e.g. a busy-wait on audio state that the
 * audio coroutine is supposed to clear), the main thread never returns from
 * port_resume_service_threads and the frame pump halts. Visible to the user
 * as a frozen window / macOS spinning beach ball.
 *
 * This module runs a separate OS thread that polls cheap liveness counters
 * (yield count, frame count) and, when they stop advancing, logs a snapshot
 * of which service-thread coroutine was last active so the bug can be
 * narrowed down. It does not interrupt or kill the hang — just surfaces it
 * in debug.log and on stderr.
 *
 * Thread-safety: all note_* entry points are lock-free and safe to call
 * from any thread (including coroutines running on the main thread).
 */

#ifdef __cplusplus
extern "C" {
#endif

void port_watchdog_init(void);
void port_watchdog_shutdown(void);

void port_watchdog_note_yield(void);
void port_watchdog_note_resume_start(int thread_id);
void port_watchdog_note_resume_end(int thread_id);
void port_watchdog_note_frame_end(void);
void port_watchdog_note_gc_context(
    int phase,
    const void *gobj,
    unsigned int gobj_id,
    unsigned int gobj_kind,
    const void *func,
    const void *proc,
    unsigned int proc_kind,
    unsigned int proc_priority);

/* Dump a main-thread backtrace to stderr + debug.log. Async-signal-safe. */
void port_dump_backtrace(void);

#ifdef __cplusplus
}
#endif
