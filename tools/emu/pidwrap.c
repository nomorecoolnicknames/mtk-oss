/*
 * pidwrap - run a command while the host PID/TID counter is low.
 *
 * 32-bit bionic aborts at startup when gettid() > 65535
 * (bionic/libc/bionic/libc_init_common.cpp, __check_max_thread_id:
 * "Limited by the size of pthread_mutex_t, 32 bit bionic libc only accepts
 * pid <= 65535").  On a busy host the PID counter sits far above 65535, so
 * every qemu-arm run of a 32-bit Android binary aborts before main() and
 * produces no output at all.
 *
 * The kernel hands out PIDs from a counter that wraps at pid_max
 * (/proc/sys/kernel/pid_max).  This tool advances the counter with a tight
 * vfork loop until the wrap happens, then immediately execs the command:
 * the command and everything it spawns then get PIDs climbing from the
 * bottom of the range, and the 32-bit bionic check passes.
 *
 * Usage: pidwrap [-j N] [--] command [args...]
 *   -j N   number of spinner processes advancing the counter (default 2)
 *
 * The wrap is detected by watching /proc/sys/kernel/ns_last_pid for a
 * decrease.  Exit status: the command's status, or 1 if no wrap happened.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static const char* kLastPidPath = "/proc/sys/kernel/ns_last_pid";

static long read_last_pid(void) {
    int fd = open(kLastPidPath, O_RDONLY);
    if (fd < 0) return -1;
    char buf[32];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    return atol(buf);
}

/* One spinner: advance the counter with vfork, watch for the wrap. */
static void spinner(int notify_fd) {
    /* Auto-reap children: no waitpid round-trip per iteration. */
    signal(SIGCHLD, SIG_IGN);
    long prev = read_last_pid();
    if (prev < 0) _exit(2);
    unsigned long iter = 0;
    for (;;) {
        pid_t p = vfork();
        if (p == 0) _exit(0);
        if (p < 0) { /* transient EAGAIN: back off briefly */
            struct timespec ts = {0, 1000000};
            nanosleep(&ts, NULL);
            continue;
        }
        if (++iter % 256 == 0) {
            long cur = read_last_pid();
            if (cur < 0) continue;
            if (cur < prev) { /* the counter wrapped */
                char b = 'W';
                if (write(notify_fd, &b, 1) < 0) {}
                _exit(0);
            }
            prev = cur;
        }
    }
}

int main(int argc, char** argv) {
    int spinners = 2;
    int i = 1;
    while (i < argc && argv[i][0] == '-') {
        if (strcmp(argv[i], "-j") == 0 && i + 1 < argc) {
            spinners = atoi(argv[i + 1]);
            i += 2;
        } else if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        } else {
            fprintf(stderr, "pidwrap: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    if (i >= argc) {
        fprintf(stderr, "usage: pidwrap [-j N] [--] command [args...]\n");
        return 2;
    }
    if (spinners < 1) spinners = 1;
    if (spinners > 16) spinners = 16;

    long start = read_last_pid();
    long pid_max = 0;
    {
        int fd = open("/proc/sys/kernel/pid_max", O_RDONLY);
        if (fd >= 0) {
            char buf[32];
            ssize_t n = read(fd, buf, sizeof buf - 1);
            if (n > 0) { buf[n] = 0; pid_max = atol(buf); }
            close(fd);
        }
    }

    /* Already inside a fresh low window (a previous pidwrap run wrapped the
     * counter recently): no need to spin a full cycle. */
    if (start >= 0 && start < 20000) {
        fprintf(stderr, "pidwrap: counter already low (%ld), execing %s\n",
                start, argv[i]);
        pid_t c = fork();
        if (c == 0) {
            execvp(argv[i], &argv[i]);
            fprintf(stderr, "pidwrap: exec %s: %s\n", argv[i], strerror(errno));
            _exit(127);
        }
        int st;
        while (waitpid(c, &st, 0) < 0 && errno == EINTR)
            ;
        if (WIFEXITED(st)) return WEXITSTATUS(st);
        if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
        return 1;
    }

    fprintf(stderr,
            "pidwrap: counter at %ld (pid_max %ld), spinning %d spinner(s) "
            "until the wrap...\n",
            start, pid_max, spinners);

    int pipefd[2];
    if (pipe(pipefd) < 0) { perror("pipe"); return 1; }

    pid_t kids[16];
    for (int k = 0; k < spinners; k++) {
        pid_t p = fork();
        if (p == 0) {
            close(pipefd[0]);
            spinner(pipefd[1]);
            _exit(2);
        }
        if (p < 0) { perror("fork"); return 1; }
        kids[k] = p;
    }
    close(pipefd[1]);

    /* Wait for the wrap notification, but notice if every spinner died. */
    for (;;) {
        struct pollfd pfd = {pipefd[0], POLLIN, 0};
        int r = poll(&pfd, 1, 5000);
        if (r > 0 && (pfd.revents & POLLIN)) {
            char b;
            if (read(pipefd[0], &b, 1) == 1) break;
        }
        int alive = 0;
        for (int k = 0; k < spinners; k++) {
            int st;
            pid_t w = waitpid(kids[k], &st, WNOHANG);
            if (w == 0) alive++;
            else if (w < 0 && errno == EINTR) alive++;
        }
        if (!alive) {
            fprintf(stderr, "pidwrap: all spinners exited without a wrap\n");
            return 1;
        }
    }

    for (int k = 0; k < spinners; k++) kill(kids[k], SIGKILL);
    for (int k = 0; k < spinners; k++) {
        int st;
        while (waitpid(kids[k], &st, 0) < 0 && errno == EINTR)
            ;
    }
    long now = read_last_pid();
    fprintf(stderr, "pidwrap: wrap observed, counter now %ld; execing %s\n",
            now, argv[i]);

    /* Fork so the command itself gets a low PID, not just its children. */
    pid_t c = fork();
    if (c == 0) {
        execvp(argv[i], &argv[i]);
        fprintf(stderr, "pidwrap: exec %s: %s\n", argv[i], strerror(errno));
        _exit(127);
    }
    if (c < 0) { perror("fork"); return 1; }
    int st;
    while (waitpid(c, &st, 0) < 0 && errno == EINTR)
        ;
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return 1;
}
