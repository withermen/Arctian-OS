#include "net_task.h"
#ifdef __x86_64__
#include "sched.h"
#include "sync.h"
#include "caps.h"
#include "clock.h"
#include "net.h"
#include "ipv4.h"
#include "tcp.h"

#define NET_TASK_STACK_SIZE (256 * 1024)

static uint8_t s_stack[NET_TASK_STACK_SIZE] __attribute__((aligned(16)));
static spinlock_t s_net_task_lock;
static volatile int s_state;
static volatile int s_wake_req;
static volatile int s_worker_waiting;
static sched_tid_t s_worker_tid = -1;
static void (*s_fn)(void *);
static asi_net_done_t s_done;
static void *s_user;
static uint32_t s_caps;

enum {
    NET_TASK_IDLE = 0,
    NET_TASK_RUNNING,
    NET_TASK_DONE
};

static uint32_t net_task_drain_burst(uint64_t *last_active_ms) {
    uint32_t passes = 0;
    while (passes < 16u && __atomic_load_n(&s_state, __ATOMIC_ACQUIRE) != NET_TASK_RUNNING) {
        bool had_rx = net_has_packet();
        tcp_poll();
        if (had_rx) *last_active_ms = clock_ms();
        passes++;
        if (!net_has_packet()) break;
    }
    return passes;
}

static void net_task_wait_adaptive(uint32_t sleep_ms) {
    uint64_t f = sched_irq_save();
    spin_lock(&s_net_task_lock);
    if (s_state == NET_TASK_RUNNING || s_wake_req) {
        s_wake_req = 0;
        spin_unlock(&s_net_task_lock);
        sched_irq_restore(f);
        return;
    }
    if (sleep_ms == 0xFFFFFFFFu) {
        sched_prepare_block();
    } else {
        sched_prepare_sleep_ms(sleep_ms);
    }
    s_worker_waiting = 1;
    spin_unlock(&s_net_task_lock);
    sched_commit_block();
    s_worker_waiting = 0;
    sched_irq_restore(f);
}

static void net_task_worker(void *arg) {
    (void)arg;
    uint64_t last_active_ms = clock_ms();

    for (;;) {
        uint64_t f = sched_irq_save();
        spin_lock(&s_net_task_lock);
        if (s_state == NET_TASK_RUNNING) {
            void (*fn)(void *) = s_fn;
            void *user = s_user;
            uint32_t caps = s_caps;
            s_wake_req = 0;
            spin_unlock(&s_net_task_lock);
            sched_irq_restore(f);

            if (fn) { caps_set(caps); fn(user); caps_clear(); }

            f = sched_irq_save();
            spin_lock(&s_net_task_lock);
            s_state = NET_TASK_DONE;
            spin_unlock(&s_net_task_lock);
            sched_irq_restore(f);
            last_active_ms = clock_ms();
            continue;
        }
        s_wake_req = 0;
        spin_unlock(&s_net_task_lock);
        sched_irq_restore(f);

        uint32_t sleep_ms = 0xFFFFFFFFu;
        if (net_is_ready() && ipv4_config.configured) {
            net_task_drain_burst(&last_active_ms);

            if (net_has_packet()) {
                sched_yield();
                continue;
            }

            int act = tcp_activity_state();
            uint64_t now = clock_ms();
            if (act >= 2) {
                last_active_ms = now;
                sleep_ms = 1u;
            } else if (act == 1) {
                uint64_t idle_for = now - last_active_ms;
                if (idle_for < 100ull)       sleep_ms = 1u;
                else if (idle_for < 400ull)  sleep_ms = 4u;
                else if (idle_for < 1500ull) sleep_ms = 10u;
                else                         sleep_ms = 20u;
            } else {
                sleep_ms = 0xFFFFFFFFu;
            }

            if (net_has_packet()) {
                sched_yield();
                continue;
            }
        }

        net_task_wait_adaptive(sleep_ms);
    }
}

void net_task_init(void) {
    spin_init(&s_net_task_lock);
    s_state = NET_TASK_IDLE;
    s_wake_req = 0;
    s_worker_waiting = 0;
    s_fn = 0;
    s_done = 0;
    s_user = 0;
    s_caps = CAP_ALL;
    s_worker_tid = sched_spawn_stack("netbg", net_task_worker, 0, 0, s_stack, sizeof(s_stack));
}

int net_task_available(void) { return 1; }

int net_task_busy(void) {
    return __atomic_load_n(&s_state, __ATOMIC_ACQUIRE) == NET_TASK_RUNNING ? 1 : 0;
}

void net_task_wake(void) {
    if (s_worker_tid < 0) return;
    uint64_t f = sched_irq_save();
    spin_lock(&s_net_task_lock);
    s_wake_req = 1;
    int do_wake = s_worker_waiting;
    if (do_wake) s_worker_waiting = 0;
    spin_unlock(&s_net_task_lock);
    if (do_wake) sched_wake(s_worker_tid);
    sched_irq_restore(f);
}

int net_task_submit(void (*fn)(void *), asi_net_done_t done, void *user) {
    if (!fn) return -1;
    uint64_t f = sched_irq_save();
    spin_lock(&s_net_task_lock);
    if (s_state != NET_TASK_IDLE) {
        spin_unlock(&s_net_task_lock);
        sched_irq_restore(f);
        return -1;
    }
    s_fn = fn;
    s_done = done;
    s_user = user;
    s_caps = caps_current();
    s_state = NET_TASK_RUNNING;
    s_wake_req = 1;
    int do_wake = s_worker_waiting;
    if (do_wake) s_worker_waiting = 0;
    spin_unlock(&s_net_task_lock);
    if (do_wake && s_worker_tid >= 0) sched_wake(s_worker_tid);
    sched_irq_restore(f);
    return 0;
}

void net_task_yield_point(void) {
    if (__atomic_load_n(&s_state, __ATOMIC_ACQUIRE) != NET_TASK_RUNNING) return;
    if (net_has_packet()) return;
    /* F2: her ipv4_poll'da yield yapmak netbg'yi masaustu kare hizina
     * (16+ ms) kilitliyordu; UI akiciligi icin en fazla 16 ms'de bir ver. */
    static uint64_t s_last_yield;
    uint64_t now = clock_ms();
    if (now - s_last_yield >= 16) {
        s_last_yield = now;
        sched_yield();
    }
}

void net_task_service(void) {
    if (__atomic_load_n(&s_state, __ATOMIC_ACQUIRE) != NET_TASK_DONE) return;
    uint64_t f = sched_irq_save();
    spin_lock(&s_net_task_lock);
    if (s_state != NET_TASK_DONE) {
        spin_unlock(&s_net_task_lock);
        sched_irq_restore(f);
        return;
    }
    asi_net_done_t done = s_done;
    void *user = s_user;
    s_state = NET_TASK_IDLE;
    s_done = 0;
    s_fn = 0;
    s_user = 0;
    spin_unlock(&s_net_task_lock);
    sched_irq_restore(f);
    if (done) done(0, user);
}
#else
/* AArch64: senkron/cooperative yoklama — ayri arka plan thread'i gerektirmez. */
static asi_net_done_t s_done;
static void *s_user;
static int   s_done_pending;

void net_task_init(void) {
    s_done = 0;
    s_user = 0;
    s_done_pending = 0;
}

int net_task_available(void) { return 1; }
int net_task_busy(void) { return 0; }
void net_task_wake(void) {}
void net_task_yield_point(void) {}

int net_task_submit(void (*fn)(void *), asi_net_done_t done, void *user) {
    if (!fn) return -1;
    if (s_done_pending) net_task_service();
    fn(user);
    if (done) {
        s_done = done;
        s_user = user;
        s_done_pending = 1;
    }
    return 0;
}

void net_task_service(void) {
    if (!s_done_pending) return;
    asi_net_done_t done = s_done;
    void *user = s_user;
    s_done = 0;
    s_user = 0;
    s_done_pending = 0;
    if (done) done(0, user);
}
#endif
