#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <wasi/__generated_wasip3.h>

// Command components have no async WIT adapter; they use this backend's loop.
extern bool zeo_wit_register_subtask(uint32_t, void (*)(void *, uint32_t), void *) __attribute__((weak));
extern void zeo_wit_unregister_subtask(uint32_t) __attribute__((weak));
extern void zeo_wit_detach_subtask(uint32_t) __attribute__((weak));
extern void zeo_wit_rejoin_subtask(uint32_t) __attribute__((weak));
extern bool zeo_wit_register_waitable(uint32_t, uint32_t, void (*)(void *, uint32_t), void (*)(void *), void *) __attribute__((weak));
extern void zeo_wit_unregister_waitable(uint32_t) __attribute__((weak));
extern void zeo_wit_detach_waitable(uint32_t) __attribute__((weak));
extern void zeo_wit_rejoin_waitable(uint32_t) __attribute__((weak));

enum { ZSTD_PENDING = 1, ZSTD_CANCELLED = -10000, ZSTD_REACTOR_UNSUPPORTED = -10002 };
typedef struct ZLoop ZLoop;
typedef struct ZTimer ZTimer;
typedef struct ZWait ZWait;
typedef struct { void *handle; int32_t code; uint16_t port; } ZOpen;

ZOpen zstd_waker_open(ZLoop *loop) { (void)loop; return (ZOpen){NULL, ZSTD_REACTOR_UNSUPPORTED, 0}; }
uint64_t zstd_waker_id(const void *waker) { (void)waker; return 0; }
int32_t zstd_waker_send(uint64_t id) { (void)id; return ZSTD_REACTOR_UNSUPPORTED; }
int32_t zstd_waker_take(void *waker) { (void)waker; return 0; }
void zstd_waker_close(void *waker) { (void)waker; }
ZOpen zstd_signal_open(ZLoop *loop) { (void)loop; return (ZOpen){NULL, ZSTD_REACTOR_UNSUPPORTED, 0}; }
int32_t zstd_signal_status(const void *shutdown) { (void)shutdown; return 0; }
void zstd_signal_close(void *shutdown) { (void)shutdown; }

struct ZTimer {
    ZTimer *next;
    ZLoop *loop;
    wasip3_subtask_t task;
    int32_t status;
    bool registered;
};

struct ZLoop {
    wasip3_waitable_set_t set;
    ZTimer *timers;
    ZWait *waits;
};

struct ZWait {
    ZWait *next;
    ZLoop *loop;
    uint32_t handle;
    uint32_t event;
    void (*complete)(void *, uint32_t);
    void *context;
    bool registered;
};

void *zstd_wasi_waitable_register(ZLoop *loop, uint32_t handle, uint32_t event,
                                  void (*complete)(void *, uint32_t),
                                  void (*cancel)(void *), void *context) {
    ZWait *wait = calloc(1, sizeof(*wait));
    if (!wait) return NULL;
    wait->loop = loop;
    wait->handle = handle;
    wait->event = event;
    wait->complete = complete;
    wait->context = context;
    wait->registered = zeo_wit_register_waitable &&
        zeo_wit_register_waitable(handle, event, complete, cancel, context);
    if (!wait->registered) wasip3_waitable_join(handle, loop->set);
    wait->next = loop->waits;
    loop->waits = wait;
    return wait;
}

void zstd_wasi_waitable_unregister(ZWait *wait) {
    if (!wait) return;
    ZWait **slot = &wait->loop->waits;
    while (*slot && *slot != wait) slot = &(*slot)->next;
    if (!*slot) abort();
    *slot = wait->next;
    wasip3_waitable_join(wait->handle, 0);
    if (wait->registered) zeo_wit_unregister_waitable(wait->handle);
    free(wait);
}

void zstd_wasi_waitable_detach(ZWait *wait) {
    if (!wait) return;
    if (wait->registered) zeo_wit_detach_waitable(wait->handle);
    else wasip3_waitable_join(wait->handle, 0);
}

void zstd_wasi_waitable_rejoin(ZWait *wait) {
    if (!wait) return;
    if (wait->registered) zeo_wit_rejoin_waitable(wait->handle);
    else wasip3_waitable_join(wait->handle, wait->loop->set);
}

static uint64_t milliseconds(void) {
    return monotonic_clock_now() / 1000000;
}

ZOpen zstd_loop_open(void) {
    ZLoop *loop = calloc(1, sizeof(*loop));
    if (!loop) return (ZOpen){NULL, ENOMEM, 0};
    loop->set = wasip3_waitable_set_new();
    return (ZOpen){loop, 0, 0};
}

uint64_t zstd_loop_now(ZLoop *loop) {
    (void)loop;
    return milliseconds();
}

uint64_t zstd_loop_poll_time(ZLoop *loop) {
    (void)loop;
    return milliseconds();
}

static void complete(ZLoop *loop, wasip3_event_t event) {
    for (ZWait *wait = loop->waits; wait; wait = wait->next) {
        if (wait->handle == event.waitable && wait->event == event.event) {
            wait->complete(wait->context, event.code);
            return;
        }
    }
    if (event.event != WASIP3_EVENT_SUBTASK) return;
    for (ZTimer *timer = loop->timers; timer; timer = timer->next) {
        if (timer->task == event.waitable && timer->status == ZSTD_PENDING) {
            timer->status = event.code == WASIP3_SUBTASK_RETURNED_CANCELLED
                ? ZSTD_CANCELLED : event.code == WASIP3_SUBTASK_RETURNED ? 0 : EIO;
            return;
        }
    }
}

static void complete_registered(void *context, uint32_t code) {
    ZTimer *timer = context;
    timer->status = code == WASIP3_SUBTASK_RETURNED_CANCELLED
        ? ZSTD_CANCELLED : code == WASIP3_SUBTASK_RETURNED ? 0 : EIO;
}

int32_t zstd_loop_wait(ZLoop *loop, uint64_t maximum_ms) {
    wasip3_event_t event = {0};
    if (!maximum_ms) {
        wasip3_waitable_set_poll(loop->set, &event);
        complete(loop, event);
        return 0;
    }
    if (maximum_ms > UINT64_MAX / 1000000) return EINVAL;
    wasip3_subtask_status_t wait = monotonic_clock_wait_for(maximum_ms * 1000000);
    wasip3_subtask_state_t state = WASIP3_SUBTASK_STATE(wait);
    wasip3_subtask_t sentinel = 0;
    if (state == WASIP3_SUBTASK_STARTED) {
        sentinel = WASIP3_SUBTASK_HANDLE(wait);
        wasip3_waitable_join(sentinel, loop->set);
        wasip3_waitable_set_wait(loop->set, &event);
        complete(loop, event);
        if (event.waitable != sentinel) {
            wasip3_waitable_join(sentinel, 0);
            wait = wasip3_subtask_cancel(sentinel);
            state = WASIP3_SUBTASK_STATE(wait);
            if (state == WASIP3_SUBTASK_STARTED_CANCELLED)
                wasip3_waitable_join(sentinel, loop->set);
            while (state == WASIP3_SUBTASK_STARTED_CANCELLED) {
                wasip3_waitable_set_wait(loop->set, &event);
                complete(loop, event);
                if (event.waitable == sentinel) break;
            }
        }
        wasip3_subtask_drop(sentinel);
    } else if (state != WASIP3_SUBTASK_RETURNED) {
        return EIO;
    }
    return 0;
}

int32_t zstd_loop_close(ZLoop *loop) {
    if (loop->timers || loop->waits) return EBUSY;
    wasip3_waitable_set_drop(loop->set);
    free(loop);
    return 0;
}

ZOpen zstd_timer_start(ZLoop *loop, uint64_t duration_ms) {
    if (duration_ms > UINT64_MAX / 1000000) return (ZOpen){NULL, EINVAL, 0};
    ZTimer *timer = calloc(1, sizeof(*timer));
    if (!timer) return (ZOpen){NULL, ENOMEM, 0};
    timer->loop = loop;
    timer->status = ZSTD_PENDING;
    wasip3_subtask_status_t wait = monotonic_clock_wait_for(duration_ms * 1000000);
    switch (WASIP3_SUBTASK_STATE(wait)) {
        case WASIP3_SUBTASK_RETURNED:
            timer->status = 0;
            break;
        case WASIP3_SUBTASK_STARTED:
            timer->task = WASIP3_SUBTASK_HANDLE(wait);
            timer->registered = zeo_wit_register_subtask && zeo_wit_register_subtask(
                timer->task, complete_registered, timer);
            if (!timer->registered) wasip3_waitable_join(timer->task, loop->set);
            break;
        default:
            free(timer);
            return (ZOpen){NULL, EIO, 0};
    }
    timer->next = loop->timers;
    loop->timers = timer;
    return (ZOpen){timer, 0, 0};
}

int32_t zstd_timer_status(ZTimer *timer) {
    return timer->status;
}

int32_t zstd_timer_cancel(ZTimer *timer) {
    if (timer->status != ZSTD_PENDING) return 0;
    if (timer->registered) zeo_wit_detach_subtask(timer->task);
    else wasip3_waitable_join(timer->task, 0);
    wasip3_subtask_status_t status = wasip3_subtask_cancel(timer->task);
    switch (WASIP3_SUBTASK_STATE(status)) {
        case WASIP3_SUBTASK_RETURNED:
            timer->status = 0;
            return 0;
        case WASIP3_SUBTASK_RETURNED_CANCELLED:
            timer->status = ZSTD_CANCELLED;
            return 0;
        case WASIP3_SUBTASK_STARTED_CANCELLED:
            if (timer->registered) zeo_wit_rejoin_subtask(timer->task);
            else wasip3_waitable_join(timer->task, timer->loop->set);
            return 0;
        default:
            return EIO;
    }
}

int32_t zstd_timer_release(ZTimer *timer) {
    if (timer->status == ZSTD_PENDING) return EBUSY;
    ZLoop *loop = timer->loop;
    ZTimer **slot = &loop->timers;
    while (*slot && *slot != timer) slot = &(*slot)->next;
    if (!*slot) return EINVAL;
    *slot = timer->next;
    if (timer->registered) zeo_wit_unregister_subtask(timer->task);
    if (timer->task) wasip3_subtask_drop(timer->task);
    free(timer);
    return 0;
}
