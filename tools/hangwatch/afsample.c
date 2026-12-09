// afsample: the Frame side of the headset hang test (tools/hangwatch/README.md).
//
// No root needed. Every 10 ms it reads, for the threads that matter (SteamVR's vrserver and
// vrcompositor, XRService, Azahar, and the kernel's gpu-worker, ring0 kworkers, spi0 and
// ksoftirqd/0-4): state, wchan, the CPU it last ran on and schedstat (time run, time waiting to
// run). It also reads each CPU's timer interrupts and idle time, and the controller dongle's,
// GPI DMA's and the GPU's interrupt counts. Once a second it writes curve.txt (the worst of that
// second). It keeps the last 30 s in memory and writes them out (window-N.txt, plus whole-process
// snapshots snap-N.txt at +0/+250/+500/+800 ms) when:
//   - Azahar's events file (AZAHARFRAME_HANG_EVENTS) gets a "pre" (an XR call of 50 ms or more)
//     or "lost" line,
//   - this program itself wakes 50 ms late,
//   - vrserver or vrcompositor goes away,
//   - a crash dump lands in /tmp/dumps.
// Every file write is followed by fsync: a hang can end in a frozen system.
//
//   afsample OUTDIR SECONDS [EVENTS_FILE...]
//
// It pins itself to CPU 7 (SteamOS keeps SteamVR on 0-4) and stops after SECONDS or SIGTERM.

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PERIOD_MS 10
#define RING 3000          // samples kept: 30 s
#define AFTER 300          // samples recorded after a trigger before the window is written: 3 s
#define MAX_THREADS 64
#define MAX_CPUS 8
#define MAX_WINDOWS 20       // for stalls; SteamVR gone or a crash dump always gets one (up to 40)
#define MAX_ALL_WINDOWS 40
#define MAX_WCHAN 256
#define STALL_MS 50.0

typedef struct {
    int tid, pid;
    int kernel;            // a kernel thread (no wchan to read)
    char label[48];        // "vrserver:CRoyDongle::Spi"
    int fd_sched, fd_stat, fd_wchan;
    int alive;
} Thread;

typedef struct {
    uint64_t run_ns, wait_ns;
    char state;
    uint8_t cpu;
    uint16_t wchan;        // index into g_wchan
} TSample;

typedef struct {
    double t_ms;           // CLOCK_MONOTONIC
    double late_ms;        // how late this sample woke
    uint64_t timer[MAX_CPUS], idle[MAX_CPUS], busy[MAX_CPUS];
    uint64_t irq_roy, irq_gpi, irq_gpu;
    int nthreads;
    TSample t[MAX_THREADS];
} Sample;

static Thread g_threads[MAX_THREADS];
static int g_nthreads;
static Sample g_ring[RING];
static long g_count;       // samples taken
static char g_wchan[MAX_WCHAN][40];
static int g_nwchan = 1;   // 0: "-"
static const char* g_out;
static volatile sig_atomic_t g_stop;
static int g_ncpu = MAX_CPUS;

static double NowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void Log(const char* fmt, ...) {
    char path[512];
    snprintf(path, sizeof(path), "%s/sampler.log", g_out);
    FILE* f = fopen(path, "a");
    if (!f) return;
    fprintf(f, "%.1f ", NowMs());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
}

static int ReadAt(int fd, char* buf, size_t len) {
    if (fd < 0) return -1;
    ssize_t n = pread(fd, buf, len - 1, 0);
    if (n < 0) return -1;
    buf[n] = 0;
    return (int)n;
}

// A proc seq_file (/proc/interrupts, 26 KB on the Frame) gives about a page per read: read on
// until the end.
static int ReadAllAt(int fd, char* buf, size_t len) {
    if (fd < 0 || lseek(fd, 0, SEEK_SET) < 0) return -1;
    size_t n = 0;
    while (n < len - 1) {
        ssize_t r = read(fd, buf + n, len - 1 - n);
        if (r < 0) return -1;
        if (r == 0) break;
        n += (size_t)r;
    }
    buf[n] = 0;
    return (int)n;
}

static int ReadFile(const char* path, char* buf, size_t len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    int n = ReadAt(fd, buf, len);
    close(fd);
    return n;
}

static uint16_t Intern(const char* w) {
    if (!*w || strcmp(w, "0") == 0) return 0;
    for (int i = 1; i < g_nwchan; i++)
        if (strcmp(g_wchan[i], w) == 0) return (uint16_t)i;
    if (g_nwchan >= MAX_WCHAN) return 0;
    snprintf(g_wchan[g_nwchan], sizeof(g_wchan[0]), "%s", w);
    return (uint16_t)g_nwchan++;
}

// The process names to watch, and the threads in each (NULL: the main thread only, "*": all).
static const char* kVrserver[] = {"CRoyDongle::Spi", "posePreDriverCV", "ThreadWatchdog", NULL};
static const char* kCompositor[] = {"RenderThread", "SignalThread", "MESA_wsi_displa", "ThreadWatchdog", NULL};
static const char* kXrService[] = {"HmdTrackerQ", "TrackerControlQ", "XRServiceLoopTh", NULL};
static const char* kAzahar[] = {"FrameXR", "VulkanWorker", "VulkanPresent", "XrRelease", NULL};

static int Wanted(const char* list[], const char* comm) {
    for (int i = 0; list[i]; i++)
        if (strcmp(list[i], comm) == 0) return 1;
    return 0;
}

static int Tracked(int tid) {
    for (int i = 0; i < g_nthreads; i++)
        if (g_threads[i].tid == tid && g_threads[i].alive) return 1;
    return 0;
}

static void OpenThread(int pid, int tid, const char* proc, const char* comm, int kernel) {
    if (g_nthreads >= MAX_THREADS || Tracked(tid)) return;
    Thread* t = &g_threads[g_nthreads];
    memset(t, 0, sizeof(*t));
    t->pid = pid;
    t->tid = tid;
    t->kernel = kernel;
    snprintf(t->label, sizeof(t->label), "%s:%s", proc, comm);
    char path[96];
    snprintf(path, sizeof(path), "/proc/%d/task/%d/schedstat", pid, tid);
    t->fd_sched = open(path, O_RDONLY | O_CLOEXEC);
    snprintf(path, sizeof(path), "/proc/%d/task/%d/stat", pid, tid);
    t->fd_stat = open(path, O_RDONLY | O_CLOEXEC);
    t->fd_wchan = -1;
    if (!kernel) {
        snprintf(path, sizeof(path), "/proc/%d/task/%d/wchan", pid, tid);
        t->fd_wchan = open(path, O_RDONLY | O_CLOEXEC);
    }
    if (t->fd_sched < 0 || t->fd_stat < 0) {
        if (t->fd_sched >= 0) close(t->fd_sched);
        if (t->fd_stat >= 0) close(t->fd_stat);
        if (t->fd_wchan >= 0) close(t->fd_wchan);
        return;
    }
    t->alive = 1;
    g_nthreads++;
    Log("tracking %s tid %d", t->label, tid);
}

static void ScanProcess(int pid, const char* proc, const char* list[]) {
    char path[64], comm[32];
    snprintf(path, sizeof(path), "/proc/%d/task", pid);
    DIR* d = opendir(path);
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d))) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        int tid = atoi(e->d_name);
        char p[96];
        snprintf(p, sizeof(p), "/proc/%d/task/%d/comm", pid, tid);
        if (ReadFile(p, comm, sizeof(comm)) <= 0) continue;
        comm[strcspn(comm, "\n")] = 0;
        if (tid == pid || Wanted(list, comm)) OpenThread(pid, tid, proc, comm, 0);
    }
    closedir(d);
}

// Looks for new processes and threads (SteamVR restarts, Azahar's second launch).
static void Discover(void) {
    DIR* d = opendir("/proc");
    if (!d) return;
    struct dirent* e;
    char path[64], comm[32];
    while ((e = readdir(d))) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        int pid = atoi(e->d_name);
        snprintf(path, sizeof(path), "/proc/%d/comm", pid);
        if (ReadFile(path, comm, sizeof(comm)) <= 0) continue;
        comm[strcspn(comm, "\n")] = 0;
        if (strcmp(comm, "vrserver") == 0) ScanProcess(pid, "vrserver", kVrserver);
        else if (strcmp(comm, "vrcompositor") == 0) ScanProcess(pid, "vrcompositor", kCompositor);
        else if (strcasestr(comm, "xrservice")) ScanProcess(pid, "XRService", kXrService);
        else if (strcmp(comm, "azahar") == 0) ScanProcess(pid, "azahar", kAzahar);
        else if (strcmp(comm, "gpu-worker") == 0 || strcmp(comm, "spi0") == 0 ||
                 (strncmp(comm, "kworker/", 8) == 0 && strstr(comm, "ring0")) ||
                 (strncmp(comm, "ksoftirqd/", 10) == 0 && atoi(comm + 10) <= 4))
            OpenThread(pid, pid, "k", comm, 1);
    }
    closedir(d);
}

static void ReadThread(Thread* t, TSample* s) {
    char buf[512];
    memset(s, 0, sizeof(*s));
    s->state = '-';
    if (!t->alive) return;
    if (ReadAt(t->fd_sched, buf, sizeof(buf)) <= 0) {
        t->alive = 0;
        Log("gone %s tid %d", t->label, t->tid);
        return;
    }
    unsigned long long run = 0, wait = 0;
    sscanf(buf, "%llu %llu", &run, &wait);
    s->run_ns = run;
    s->wait_ns = wait;
    if (ReadAt(t->fd_stat, buf, sizeof(buf)) > 0) {
        char* p = strrchr(buf, ')'); // the comm may hold spaces
        if (p && p[1] == ' ') {
            s->state = p[2];
            // Field 39 (processor) counted from field 3 (state).
            int field = 3;
            for (char* q = p + 2; *q && field < 39; q++)
                if (*q == ' ') field++, p = q;
            s->cpu = (uint8_t)atoi(p + 1);
        }
    }
    if (t->fd_wchan >= 0 && ReadAt(t->fd_wchan, buf, sizeof(buf)) > 0) s->wchan = Intern(buf);
}

static int g_fd_irq = -1, g_fd_stat = -1;
static int g_irq_logged[5];

static void ReadCpus(Sample* s) {
    static char buf[65536];
    if (ReadAllAt(g_fd_irq, buf, sizeof(buf)) > 0) {
        for (char* line = buf; line && *line; ) {
            char* next = strchr(line, '\n');
            if (next) *next++ = 0;
            while (*line == ' ') line++;
            // By the name at the end of the line: arch_timer (each CPU's tick), gpi-dma (SPI's
            // DMA), gpu-irq, roy_dongle_driver (the controller dongle's data-ready line).
            const char* end = line + strlen(line);
            while (end > line && end[-1] == ' ') end--;
            const char* name = end;
            while (name > line && name[-1] != ' ') name--;
            const size_t nlen = (size_t)(end - name);
            int which = 0;
            if (nlen == 10 && strncmp(name, "arch_timer", 10) == 0) which = 1;
            else if (nlen == 17 && strncmp(name, "roy_dongle_driver", 17) == 0) which = 2;
            else if (nlen == 7 && strncmp(name, "gpi-dma", 7) == 0) which = 3;
            else if (nlen == 7 && strncmp(name, "gpu-irq", 7) == 0) which = 4;
            if (which && isdigit((unsigned char)*line)) {
                char* p = strchr(line, ':') + 1;
                uint64_t v[MAX_CPUS] = {0};
                for (int c = 0; c < g_ncpu; c++) v[c] = strtoull(p, &p, 10);
                if (which == 1) memcpy(s->timer, v, sizeof(v));
                else if (which == 2) s->irq_roy = v[0];
                else if (which == 3) s->irq_gpi = v[0];
                else s->irq_gpu = v[0];
                if (!g_irq_logged[which]) {
                    g_irq_logged[which] = 1;
                    Log("irq line: %.*s", 120, line);
                }
            }
            line = next;
        }
    }
    if (ReadAt(g_fd_stat, buf, sizeof(buf)) > 0) {
        for (char* line = buf; line && *line; ) {
            char* next = strchr(line, '\n');
            if (next) *next++ = 0;
            if (strncmp(line, "cpu", 3) == 0 && isdigit((unsigned char)line[3])) {
                int c = atoi(line + 3);
                unsigned long long f[10] = {0};
                sscanf(strchr(line, ' '), "%llu %llu %llu %llu %llu %llu %llu %llu", &f[0], &f[1],
                       &f[2], &f[3], &f[4], &f[5], &f[6], &f[7]);
                if (c < MAX_CPUS) {
                    s->idle[c] = f[3] + f[4];
                    s->busy[c] = f[0] + f[1] + f[2] + f[5] + f[6] + f[7];
                }
            }
            line = next;
        }
    }
}

static long ReadLong(const char* path) {
    char buf[64];
    return ReadFile(path, buf, sizeof(buf)) > 0 ? atol(buf) : -1;
}

// ---- per-second curve ----

typedef struct {
    double max_wait_ms;    // the most a thread waited to run within one 10 ms sample
    double sum_wait_ms;
    int run_streak, max_run_streak; // samples in a row it ran >= 9 ms of 10 (an RT hog)
    int d_samples;         // samples in state D
} TSecond;

static TSecond g_sec[MAX_THREADS];
static double g_sec_late;
static int g_sec_stuck[MAX_CPUS], g_stuck_run[MAX_CPUS];
static uint64_t g_sec_roy0, g_sec_gpi0, g_sec_gpu0;
static FILE* g_curve;

static void SecondStart(const Sample* s) {
    memset(g_sec, 0, sizeof(g_sec));
    memset(g_sec_stuck, 0, sizeof(g_sec_stuck));
    g_sec_late = 0;
    g_sec_roy0 = s->irq_roy;
    g_sec_gpi0 = s->irq_gpi;
    g_sec_gpu0 = s->irq_gpu;
}

static void SecondNote(const Sample* prev, const Sample* s) {
    g_sec_late = s->late_ms > g_sec_late ? s->late_ms : g_sec_late;
    for (int i = 0; i < s->nthreads && i < prev->nthreads; i++) {
        if (s->t[i].state == '-' || prev->t[i].state == '-') continue;
        TSecond* q = &g_sec[i];
        double w = (s->t[i].wait_ns - prev->t[i].wait_ns) / 1e6;
        double r = (s->t[i].run_ns - prev->t[i].run_ns) / 1e6;
        double dt = s->t_ms - prev->t_ms;
        if (w > q->max_wait_ms) q->max_wait_ms = w;
        q->sum_wait_ms += w;
        q->run_streak = (dt > 0 && r >= 0.9 * dt) ? q->run_streak + 1 : 0;
        if (q->run_streak > q->max_run_streak) q->max_run_streak = q->run_streak;
        if (s->t[i].state == 'D') q->d_samples++;
    }
    // A CPU with no timer tick, no idle time and no busy time over a sample: it did not run
    // its tick at all (interrupts off, or the whole SoC stalled). Counted in samples in a row.
    for (int c = 0; c < g_ncpu; c++) {
        int none = s->timer[c] == prev->timer[c] && s->idle[c] == prev->idle[c] &&
                   s->busy[c] == prev->busy[c];
        g_stuck_run[c] = none ? g_stuck_run[c] + 1 : 0;
        if (g_stuck_run[c] > g_sec_stuck[c]) g_sec_stuck[c] = g_stuck_run[c];
    }
}

static void SecondWrite(const Sample* s) {
    if (!g_curve) return;
    long gpu = ReadLong("/sys/class/devfreq/3d00000.gpu/cur_freq");
    long gcool = ReadLong("/sys/class/thermal/cooling_device4/cur_state");
    long ddr = ReadLong("/sys/class/thermal/thermal_zone22/temp");
    long gmax = -1;
    for (int z = 26; z <= 30; z++) {
        char p[64];
        snprintf(p, sizeof(p), "/sys/class/thermal/thermal_zone%d/temp", z);
        long v = ReadLong(p);
        if (v > gmax) gmax = v;
    }
    fprintf(g_curve, "%.1f sec gpu_mhz=%ld gpu_c=%.1f ddr_c=%.1f gcool=%ld late=%.1f roy=%llu gpi=%llu gpuirq=%llu stuck=",
            s->t_ms, gpu / 1000000, gmax / 1000.0, ddr / 1000.0, gcool, g_sec_late,
            (unsigned long long)(s->irq_roy - g_sec_roy0), (unsigned long long)(s->irq_gpi - g_sec_gpi0),
            (unsigned long long)(s->irq_gpu - g_sec_gpu0));
    for (int c = 0; c < g_ncpu; c++) fprintf(g_curve, "%s%d", c ? "," : "", g_sec_stuck[c] * PERIOD_MS);
    for (int i = 0; i < g_nthreads; i++) {
        if (!g_threads[i].alive) continue;
        const TSecond* q = &g_sec[i];
        fprintf(g_curve, " %s=w%.1f/s%.0f/r%d/d%d", g_threads[i].label, q->max_wait_ms, q->sum_wait_ms,
                q->max_run_streak * PERIOD_MS, q->d_samples * PERIOD_MS);
    }
    fputc('\n', g_curve);
    fflush(g_curve);
}

// ---- triggers and windows ----

static int g_windows;
static long g_trigger_at = -1;   // the sample a pending window was triggered at
static char g_trigger_why[160];
static int g_snap_left;          // snapshots still to take for the pending window
static double g_snap_next;

static void Snapshot(int n, double since_ms) {
    char path[512];
    snprintf(path, sizeof(path), "%s/snap-%d.txt", g_out, n);
    FILE* f = fopen(path, "a");
    if (!f) return;
    fprintf(f, "== %.1f (+%.0f ms)\n", NowMs(), since_ms);
    // Every thread of SteamVR's and XRService's processes and Azahar: state, wchan, schedstat.
    DIR* d = opendir("/proc");
    struct dirent* e;
    char comm[32], p[128], buf[256];
    while (d && (e = readdir(d))) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        int pid = atoi(e->d_name);
        snprintf(p, sizeof(p), "/proc/%d/comm", pid);
        if (ReadFile(p, comm, sizeof(comm)) <= 0) continue;
        comm[strcspn(comm, "\n")] = 0;
        if (strcmp(comm, "vrserver") && strcmp(comm, "vrcompositor") && !strcasestr(comm, "xrservice") &&
            strcmp(comm, "azahar") && strcmp(comm, "eyetracking") && strcmp(comm, "vrmonitor"))
            continue;
        snprintf(p, sizeof(p), "/proc/%d/task", pid);
        DIR* td = opendir(p);
        struct dirent* te;
        while (td && (te = readdir(td))) {
            if (!isdigit((unsigned char)te->d_name[0])) continue;
            int tid = atoi(te->d_name);
            char tcomm[32] = "?", wchan[64] = "?", sched[96] = "?", state = '?';
            snprintf(p, sizeof(p), "/proc/%d/task/%d/comm", pid, tid);
            if (ReadFile(p, tcomm, sizeof(tcomm)) > 0) tcomm[strcspn(tcomm, "\n")] = 0;
            snprintf(p, sizeof(p), "/proc/%d/task/%d/wchan", pid, tid);
            ReadFile(p, wchan, sizeof(wchan));
            snprintf(p, sizeof(p), "/proc/%d/task/%d/schedstat", pid, tid);
            if (ReadFile(p, sched, sizeof(sched)) > 0) sched[strcspn(sched, "\n")] = 0;
            snprintf(p, sizeof(p), "/proc/%d/task/%d/stat", pid, tid);
            if (ReadFile(p, buf, sizeof(buf)) > 0) {
                char* q = strrchr(buf, ')');
                if (q && q[1]) state = q[2];
            }
            fprintf(f, "%s %d %d %s %c %s %s\n", comm, pid, tid, tcomm, state, wchan, sched);
        }
        if (td) closedir(td);
    }
    if (d) closedir(d);
    if (ReadFile("/proc/loadavg", buf, sizeof(buf)) > 0) fprintf(f, "loadavg %s", buf);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
}

static char g_priority_why[160]; // SteamVR gone or a dump while a window was pending: the next one

// `priority`: SteamVR gone or a crash dump, which always get a window of their own.
static void Trigger(const char* why, int priority) {
    if (priority && g_trigger_at >= 0) {
        if (!g_priority_why[0]) snprintf(g_priority_why, sizeof(g_priority_why), "%s", why);
        Log("trigger while a window is pending (next): %s", why);
        return;
    }
    if (g_trigger_at >= 0 || g_windows >= (priority ? MAX_ALL_WINDOWS : MAX_WINDOWS)) return;
    g_trigger_at = g_count;
    snprintf(g_trigger_why, sizeof(g_trigger_why), "%s", why);
    Log("trigger %d: %s", g_windows, why);
    g_snap_left = 4;
    g_snap_next = NowMs();
}

static void WriteWindow(void) {
    char path[512];
    snprintf(path, sizeof(path), "%s/window-%d.txt", g_out, g_windows);
    FILE* f = fopen(path, "w");
    if (f) {
        fprintf(f, "# trigger: %s\n# threads:", g_trigger_why);
        for (int i = 0; i < g_nthreads; i++) fprintf(f, " %d=%s", i, g_threads[i].label);
        fprintf(f, "\n# per sample: t_ms late_ms | timer per CPU | idle per CPU | busy per CPU | roy gpi gpu | per thread: state cpu run_ns wait_ns wchan\n");
        long first = g_count - RING > 0 ? g_count - RING : 0;
        for (long k = first; k < g_count; k++) {
            const Sample* s = &g_ring[k % RING];
            fprintf(f, "%.1f %.1f |", s->t_ms, s->late_ms);
            for (int c = 0; c < g_ncpu; c++) fprintf(f, " %llu", (unsigned long long)s->timer[c]);
            fputs(" |", f);
            for (int c = 0; c < g_ncpu; c++) fprintf(f, " %llu", (unsigned long long)s->idle[c]);
            fputs(" |", f);
            for (int c = 0; c < g_ncpu; c++) fprintf(f, " %llu", (unsigned long long)s->busy[c]);
            fprintf(f, " | %llu %llu %llu |", (unsigned long long)s->irq_roy,
                    (unsigned long long)s->irq_gpi, (unsigned long long)s->irq_gpu);
            for (int i = 0; i < s->nthreads; i++)
                fprintf(f, " %c%u:%llu:%llu:%s", s->t[i].state, s->t[i].cpu,
                        (unsigned long long)s->t[i].run_ns, (unsigned long long)s->t[i].wait_ns,
                        g_wchan[s->t[i].wchan][0] ? g_wchan[s->t[i].wchan] : "-");
            fputc('\n', f);
        }
        fflush(f);
        fsync(fileno(f));
        fclose(f);
    }
    Log("window %d written", g_windows);
    g_windows++;
    g_trigger_at = -1;
    if (g_priority_why[0]) {
        char why[160];
        snprintf(why, sizeof(why), "%s", g_priority_why);
        g_priority_why[0] = 0;
        Trigger(why, 1);
    }
}

// Azahar's events files: new "pre" or "lost" lines trigger a window.
#define MAX_EVENTS 4
static const char* g_events[MAX_EVENTS];
static off_t g_events_off[MAX_EVENTS];
static int g_nevents;

static void CheckEvents(void) {
    for (int i = 0; i < g_nevents; i++) {
        int fd = open(g_events[i], O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        char buf[4096];
        ssize_t n = pread(fd, buf, sizeof(buf) - 1, g_events_off[i]);
        close(fd);
        if (n <= 0) continue;
        buf[n] = 0;
        char* last_nl = strrchr(buf, '\n');
        if (!last_nl) continue;
        *(last_nl + 1) = 0;
        g_events_off[i] += (last_nl + 1) - buf;
        for (char* line = strtok(buf, "\n"); line; line = strtok(NULL, "\n")) {
            if (strstr(line, " pre ") || strstr(line, " lost")) {
                char why[160];
                snprintf(why, sizeof(why), "azahar: %s", line);
                Trigger(why, strstr(line, " lost") != NULL);
            }
        }
    }
}

static void OnSignal(int sig) {
    (void)sig;
    g_stop = 1;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: afsample OUTDIR SECONDS [EVENTS_FILE...]\n");
        return 2;
    }
    g_out = argv[1];
    mkdir(g_out, 0755);
    const double seconds = atof(argv[2]);
    for (int i = 3; i < argc && g_nevents < MAX_EVENTS; i++) g_events[g_nevents++] = argv[i];
    signal(SIGTERM, OnSignal);
    signal(SIGINT, OnSignal);

    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(7, &set);
    if (sched_setaffinity(0, sizeof(set), &set) != 0) Log("could not pin to CPU 7: %s", strerror(errno));
    long n = sysconf(_SC_NPROCESSORS_CONF);
    g_ncpu = n > 0 && n < MAX_CPUS ? (int)n : MAX_CPUS;

    g_fd_irq = open("/proc/interrupts", O_RDONLY | O_CLOEXEC);
    g_fd_stat = open("/proc/stat", O_RDONLY | O_CLOEXEC);
    int ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (ino >= 0) inotify_add_watch(ino, "/tmp/dumps", IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);
    char path[512];
    snprintf(path, sizeof(path), "%s/curve.txt", g_out);
    g_curve = fopen(path, "a");
    Log("start: %d CPUs, %.0f s, %d events file(s)", g_ncpu, seconds, g_nevents);
    for (int i = 0; i < g_nevents; i++) {
        struct stat st;
        g_events_off[i] = stat(g_events[i], &st) == 0 ? st.st_size : 0;
    }

    Discover();
    const double start = NowMs();
    double next = start;
    double next_second = start + 1000.0;
    double next_discover = start + 1000.0;
    int had_vrserver = 0, had_compositor = 0;

    while (!g_stop && NowMs() - start < seconds * 1000.0) {
        next += PERIOD_MS;
        const long long next_ns = (long long)(next * 1e6);
        struct timespec ts = {(time_t)(next_ns / 1000000000LL), (long)(next_ns % 1000000000LL)};
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
        const double now = NowMs();
        Sample* s = &g_ring[g_count % RING];
        memset(s, 0, sizeof(*s));
        s->t_ms = now;
        s->late_ms = now - next;
        if (s->late_ms > 1000.0) next = now; // after a long stall: carry on from now
        ReadCpus(s);
        s->nthreads = g_nthreads;
        for (int i = 0; i < g_nthreads; i++) ReadThread(&g_threads[i], &s->t[i]);
        if (g_count == 0) SecondStart(s);
        else SecondNote(&g_ring[(g_count - 1) % RING], s);
        g_count++;

        if (s->late_ms >= STALL_MS) {
            char why[96];
            snprintf(why, sizeof(why), "sampler woke %.0f ms late", s->late_ms);
            Trigger(why, 0);
        }
        CheckEvents();
        if (ino >= 0) {
            char ib[4096];
            ssize_t got = read(ino, ib, sizeof(ib));
            for (char* p = ib; got > 0 && p < ib + got;) {
                const struct inotify_event* ev = (const struct inotify_event*)p;
                if (ev->len && strstr(ev->name, ".dmp")) {
                    char why[160];
                    snprintf(why, sizeof(why), "crash dump %s", ev->name);
                    Trigger(why, 1);
                }
                p += sizeof(struct inotify_event) + ev->len;
            }
        }
        // vrserver/vrcompositor gone (a main thread no longer alive).
        int vrserver = 0, compositor = 0;
        for (int i = 0; i < g_nthreads; i++) {
            if (!g_threads[i].alive || g_threads[i].tid != g_threads[i].pid) continue;
            if (strcmp(g_threads[i].label, "vrserver:vrserver") == 0) vrserver = 1;
            if (strcmp(g_threads[i].label, "vrcompositor:vrcompositor") == 0) compositor = 1;
        }
        if (had_vrserver && !vrserver) Trigger("vrserver gone", 1);
        if (had_compositor && !compositor) Trigger("vrcompositor gone", 1);
        had_vrserver = vrserver;
        had_compositor = compositor;

        if (g_snap_left > 0 && now >= g_snap_next) {
            Snapshot(g_windows, (4 - g_snap_left) * 250.0);
            g_snap_left--;
            g_snap_next = now + 250.0;
        }
        if (g_trigger_at >= 0 && g_count - g_trigger_at >= AFTER) WriteWindow();
        if (now >= next_second) {
            SecondWrite(s);
            SecondStart(s);
            next_second += 1000.0;
            if (now > next_second) next_second = now + 1000.0;
        }
        if (now >= next_discover) {
            Discover();
            next_discover = now + 1000.0;
        }
    }
    if (g_trigger_at >= 0) WriteWindow();
    Log("stop after %ld samples, %d window(s)", g_count, g_windows);
    if (g_curve) {
        fsync(fileno(g_curve));
        fclose(g_curve);
    }
    return 0;
}
