#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/mutex.h>
#include <linux/kthread.h>
#include <linux/delay.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Team");
MODULE_DESCRIPTION("Mini-Lockdep: Lock dependency tracker with cycle detection");

/* ─────────────────────────────────────────────
 * CONFIGURATION
 * ───────────────────────────────────────────── */
#define MAX_LOCKS    16   /* max distinct lock IDs we track          */
#define MAX_THREADS  16   /* max threads we track simultaneously     */
#define LOCK_NAME_LEN 32

/* ─────────────────────────────────────────────
 * DATA STRUCTURES
 * ───────────────────────────────────────────── */

/* Adjacency matrix: dep_graph[A][B] = 1 means
   "some thread held A and then acquired B"       */
static int dep_graph[MAX_LOCKS][MAX_LOCKS];

/* Per-thread lock stack: records which locks a
   thread currently holds, in acquisition order  */
struct thread_state {
    pid_t  pid;
    int    held_locks[MAX_LOCKS]; /* stack of lock IDs                */
    int    depth;                 /* how many locks currently held    */
    int    in_use;
};

static struct thread_state thread_table[MAX_THREADS];

/* Human-readable names for each lock ID         */
static char lock_names[MAX_LOCKS][LOCK_NAME_LEN];
static int  num_locks = 0;

/* Protects all Mini-Lockdep metadata            */
static DEFINE_SPINLOCK(ml_lock);

/* ─────────────────────────────────────────────
 * HELPERS
 * ───────────────────────────────────────────── */

/* Return index for this pid, allocating if new */
static int get_thread_slot(pid_t pid)
{
    int i;
    for (i = 0; i < MAX_THREADS; i++)
        if (thread_table[i].in_use && thread_table[i].pid == pid)
            return i;
    for (i = 0; i < MAX_THREADS; i++) {
        if (!thread_table[i].in_use) {
            thread_table[i].pid    = pid;
            thread_table[i].depth  = 0;
            thread_table[i].in_use = 1;
            return i;
        }
    }
    return -1; /* table full */
}

/* Register a lock name and return its ID (0-based) */
static int register_lock(const char *name)
{
    int i;
    for (i = 0; i < num_locks; i++)
        if (strncmp(lock_names[i], name, LOCK_NAME_LEN) == 0)
            return i;
    if (num_locks >= MAX_LOCKS)
        return -1;
    strncpy(lock_names[num_locks], name, LOCK_NAME_LEN - 1);
    return num_locks++;
}

/* ─────────────────────────────────────────────
 * CYCLE DETECTION  (iterative DFS)
 * ───────────────────────────────────────────── */
static int visited[MAX_LOCKS];
static int rec_stack[MAX_LOCKS];

static int dfs(int v)
{
    int w;
    visited[v]   = 1;
    rec_stack[v] = 1;

    for (w = 0; w < num_locks; w++) {
        if (!dep_graph[v][w])
            continue;
        if (!visited[w] && dfs(w))
            return 1;
        if (rec_stack[w]) {
            pr_warn("Mini-Lockdep: CYCLE detected: %s --> %s\n",
                    lock_names[v], lock_names[w]);
            return 1;
        }
    }
    rec_stack[v] = 0;
    return 0;
}

static int detect_cycle(void)
{
    int v;
    memset(visited,   0, sizeof(visited));
    memset(rec_stack, 0, sizeof(rec_stack));
    for (v = 0; v < num_locks; v++)
        if (!visited[v] && dfs(v))
            return 1;
    return 0;
}

/* ─────────────────────────────────────────────
 * PUBLIC API  (simulate lock acquire / release)
 * ───────────────────────────────────────────── */

/* Call this BEFORE a thread acquires a lock */
void ml_lock_acquire(const char *lock_name)
{
    unsigned long flags;
    int slot, lock_id, i, held;

    spin_lock_irqsave(&ml_lock, flags);

    lock_id = register_lock(lock_name);
    if (lock_id < 0) { spin_unlock_irqrestore(&ml_lock, flags); return; }

    slot = get_thread_slot(current->pid);
    if (slot < 0) { spin_unlock_irqrestore(&ml_lock, flags); return; }

    /* Add edges: every already-held lock → this new lock */
    for (i = 0; i < thread_table[slot].depth; i++) {
        held = thread_table[slot].held_locks[i];
        if (!dep_graph[held][lock_id]) {
            dep_graph[held][lock_id] = 1;
            pr_info("Mini-Lockdep: [PID %d] dependency added: %s --> %s\n",
                    current->pid, lock_names[held], lock_name);
        }
    }

    /* Push onto this thread's lock stack */
    if (thread_table[slot].depth < MAX_LOCKS)
        thread_table[slot].held_locks[thread_table[slot].depth++] = lock_id;

    pr_info("Mini-Lockdep: [PID %d] acquired %s (depth=%d)\n",
            current->pid, lock_name, thread_table[slot].depth);

    /* Check for cycles after updating the graph */
    if (detect_cycle())
        pr_err("Mini-Lockdep: *** DEADLOCK DETECTED *** (cycle in lock graph)\n");

    spin_unlock_irqrestore(&ml_lock, flags);
}
EXPORT_SYMBOL(ml_lock_acquire);

/* Call this AFTER a thread releases a lock */
void ml_lock_release(const char *lock_name)
{
    unsigned long flags;
    int slot, lock_id, i;

    spin_lock_irqsave(&ml_lock, flags);

    lock_id = register_lock(lock_name);
    slot    = get_thread_slot(current->pid);
    if (slot < 0 || lock_id < 0) {
        spin_unlock_irqrestore(&ml_lock, flags);
        return;
    }

    /* Pop from stack (remove last occurrence) */
    for (i = thread_table[slot].depth - 1; i >= 0; i--) {
        if (thread_table[slot].held_locks[i] == lock_id) {
            memmove(&thread_table[slot].held_locks[i],
                    &thread_table[slot].held_locks[i + 1],
                    (thread_table[slot].depth - i - 1) * sizeof(int));
            thread_table[slot].depth--;
            break;
        }
    }

    if (thread_table[slot].depth == 0)
        thread_table[slot].in_use = 0; /* thread is done */

    pr_info("Mini-Lockdep: [PID %d] released %s\n", current->pid, lock_name);

    spin_unlock_irqrestore(&ml_lock, flags);
}
EXPORT_SYMBOL(ml_lock_release);

/* ─────────────────────────────────────────────
 * BUILT-IN DEADLOCK TEST
 * Simulates:   Thread A: lock1 → lock2
 *              Thread B: lock2 → lock1   (cycle!)
 * ───────────────────────────────────────────── */
static struct task_struct *thread_a, *thread_b;

static int thread_a_fn(void *data)
{
    msleep(50);
    pr_info("Mini-Lockdep TEST: Thread A acquiring lock1 then lock2\n");
    ml_lock_acquire("lock1");
    msleep(100);
    ml_lock_acquire("lock2");   /* <── creates lock1→lock2 edge     */
    ml_lock_release("lock2");
    ml_lock_release("lock1");
    return 0;
}

static int thread_b_fn(void *data)
{
    msleep(50);
    pr_info("Mini-Lockdep TEST: Thread B acquiring lock2 then lock1\n");
    ml_lock_acquire("lock2");
    msleep(100);
    ml_lock_acquire("lock1");   /* <── creates lock2→lock1 edge → CYCLE */
    ml_lock_release("lock1");
    ml_lock_release("lock2");
    return 0;
}

/* ─────────────────────────────────────────────
 * MODULE INIT / EXIT
 * ───────────────────────────────────────────── */
static int __init mini_lockdep_init(void)
{
    pr_info("Mini-Lockdep: module loaded\n");
    pr_info("Mini-Lockdep: starting deadlock simulation test...\n");

    memset(dep_graph,    0, sizeof(dep_graph));
    memset(thread_table, 0, sizeof(thread_table));

    thread_a = kthread_run(thread_a_fn, NULL, "ml_thread_a");
    thread_b = kthread_run(thread_b_fn, NULL, "ml_thread_b");

    if (IS_ERR(thread_a) || IS_ERR(thread_b)) {
        pr_err("Mini-Lockdep: failed to create test threads\n");
        return -ENOMEM;
    }
    return 0;
}

static void __exit mini_lockdep_exit(void)
{
    pr_info("Mini-Lockdep: module unloaded\n");
}

module_init(mini_lockdep_init);
module_exit(mini_lockdep_exit);
