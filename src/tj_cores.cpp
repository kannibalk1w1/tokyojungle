/* TJ_DEDICATED_CORES=1 (Linux): the main PPU thread and the renderer thread
 * get a physical core each and every other thread shares the rest.
 *
 * On a 4-core handheld the two long threads otherwise move between all eight
 * logical CPUs, losing their caches, and at times share a core with each other
 * or with a job worker. Threads inherit their creator's CPUs, and libraries
 * make threads too, so a small thread looks for new ones once a second.
 * Needs four physical cores; anything else leaves the scheduler alone. */
#include "tj_cores.h"

#ifdef __linux__
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <pthread.h>
#include <sched.h>
#include <set>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>

static std::atomic<pid_t> s_renderer{0};
static pid_t s_main;
static cpu_set_t s_main_cpus, s_renderer_cpus, s_other_cpus;

/* The allowed CPUs grouped by physical core, lowest first. */
static std::vector<cpu_set_t> physical_cores()
{
    std::vector<cpu_set_t> cores;
    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof allowed, &allowed) != 0) return cores;
    std::vector<int> keys;
    for (int cpu = 0; cpu < CPU_SETSIZE; cpu++) {
        if (!CPU_ISSET(cpu, &allowed)) continue;
        int id[2] = {-1, -1};
        const char* names[2] = {"physical_package_id", "core_id"};
        for (int i = 0; i < 2; i++) {
            char path[128];
            snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/topology/%s", cpu, names[i]);
            FILE* f = fopen(path, "r");
            if (!f) return {};
            const int got = fscanf(f, "%d", &id[i]);
            fclose(f);
            if (got != 1) return {};
        }
        const int key = id[0] * 65536 + id[1];
        size_t at = 0;
        while (at < keys.size() && keys[at] != key) at++;
        if (at == keys.size()) {
            keys.push_back(key);
            cores.emplace_back();
            CPU_ZERO(&cores.back());
        }
        CPU_SET(cpu, &cores[at]);
    }
    return cores;
}

static void* cores_thread(void*)
{
    std::set<pid_t> placed;
    pid_t renderer = 0;
    for (;;) {
        const pid_t now = s_renderer.load();
        if (now != renderer) { placed.erase(now); renderer = now; }
        std::set<pid_t> alive;
        if (DIR* dir = opendir("/proc/self/task")) {
            while (dirent* e = readdir(dir)) {
                const pid_t tid = (pid_t)atoi(e->d_name);
                if (tid <= 0) continue;
                alive.insert(tid);
                if (placed.count(tid)) continue;
                const cpu_set_t* cpus = tid == s_main ? &s_main_cpus
                    : tid == renderer ? &s_renderer_cpus : &s_other_cpus;
                sched_setaffinity(tid, sizeof *cpus, cpus);
            }
            closedir(dir);
            placed.swap(alive);       /* a reused id is placed again */
        }
        sleep(1);
    }
    return nullptr;
}

void tj_cores_start(void)
{
    const char* v = getenv("TJ_DEDICATED_CORES");
    if (!v || v[0] != '1') return;
    const std::vector<cpu_set_t> cores = physical_cores();
    if (cores.size() < 4) {
        fprintf(stderr, "[TJ] dedicated cores: needs 4 physical cores, found %zu; off\n", cores.size());
        return;
    }
    /* Not the first core: it takes most of the system's interrupts. */
    s_main_cpus = cores[1];
    s_renderer_cpus = cores[2];
    CPU_ZERO(&s_other_cpus);
    for (size_t i = 0; i < cores.size(); i++)
        if (i != 1 && i != 2) CPU_OR(&s_other_cpus, &s_other_cpus, &cores[i]);
    s_main = (pid_t)syscall(SYS_gettid);
    pthread_t thread;
    if (pthread_create(&thread, nullptr, cores_thread, nullptr) == 0) {
        pthread_detach(thread);
        fprintf(stderr, "[TJ] dedicated cores for the main and renderer threads (%zu cores)\n", cores.size());
    }
}

void tj_cores_renderer_thread(void) { s_renderer = (pid_t)syscall(SYS_gettid); }
#else
void tj_cores_start(void) {}
void tj_cores_renderer_thread(void) {}
#endif
