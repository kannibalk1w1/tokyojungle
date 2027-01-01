/* Steam Deck: full graphics clock while a scene needs it.
 *
 * Left alone, the Deck keeps the graphics chip at 1040 of its 1600 MHz in this game, also when the frame
 * rate drops: the load comes in short bursts, which its clock control does not see as busy. In crowded
 * Survival scenes that is 50 fps instead of 60. So: ask for 1600 MHz when frames come late in a scene
 * with much to draw, and give the clock back once there is clearly less to draw.
 *
 * The processor has the same habit: no thread of this game is busy for more than about 60% of the time, and
 * so all cores sit at 2.4 of 3.5 GHz while frames come late. There is no setting for that a game may touch, but one
 * thread that is awake half of the time keeps them up. It has the lowest priority there is (SCHED_IDLE) and runs only
 * together with the full graphics clock. Deck, busy crossing: 48 fps with neither, 54 with one, 57-58 with both.
 *
 * The other way round, most of the time the processor is faster than it has to be: it jumps to 3 GHz and more for work
 * that could take twice as long and still be in time. So the thread below also lowers the processor's highest clock,
 * step by step, for as long as every frame is ready well before it is shown, and raises it at once when one is not.
 * Same picture, same 60 fps, 1.2 to 1.5 W less of 7 to 8.5. TJ_CPU_SAVER=0 leaves the processor alone.
 *
 * The clock is set with Valve's own helper, the one behind "Manual GPU Clock Control" in Steam's menu.
 * A clock set there (or by run.sh's TJ_DECK_GPU_PIN) is never touched. A small guard process does the
 * setting and restores the clock when the game ends in any way; if even the guard was killed, a marker
 * file tells the next start to do it. */
#include "tj_gpu_clock.h"
#include <atomic>
static std::atomic<int> s_on;
#ifdef __linux__
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <glob.h>
#include <pthread.h>
#include <sched.h>
#include <immintrin.h>
#include <signal.h>
#include <spawn.h>
#include <dirent.h>
#include <algorithm>
#include <map>
#include <cmath>
#include <string>
#include <time.h>
#include <vector>
#include <unistd.h>
#include "recomp_bridge.h"
#include "rsx_vk_bridge.h"
extern "C" void cellSpursHostSetSpin(int on);

int tj_present_frame_times(uint32_t* seen, uint32_t out[64]);       /* tj_present.cpp */

namespace {
const char* const HELPER = "/usr/bin/steamos-polkit-helpers/steamos-priv-write";
std::string s_gpu, s_mark;
int s_pipe = -1;

/* $1 helper, $2 device folder, $3 marker, $4 "helper": never write the files directly. Reads "up" and "auto" for the
 * graphics clock and "cpu <highest MHz>"; the end of input is the end of the game. */
const char GUARD[] = R"sh(
for f in /proc/$$/fd/*; do n=${f##*/}; [ "$n" -gt 2 ] && eval "exec $n>&-"; done 2>/dev/null
trap '' INT TERM HUP PIPE
H=$1 L="$2/power_dpm_force_performance_level" V="$2/pp_od_clk_voltage" M=$3 S=200 C=3500
# The helper makes a file it wrote writable for the user: later changes need no new process.
w() { if [ -z "$D" ] && [ -w "$1" ]; then printf %s "$2" > "$1"; else "$H" "$1" "$2"; fi >/dev/null 2>&1 </dev/null; }
D=$4
range() { sed -n '/^OD_SCLK/,/^OD_RANGE/s/^[01]:[^0-9]*\([0-9]*\).*/\1/p' "$V" | tr '\n' ' '; }
ours() { [ -e "$M" ] && [ "$(cat "$L")" = manual ] && case "$(range)" in "1600 1600 "|"200 1600 ") true ;; *) false ;; esac; }
# The driver passes on only the core named last, so each core needs its own "c".
cpu() { for i in 0 1 2 3; do w "$V" "p $i 0 1400" && w "$V" "p $i 1 $1" && w "$V" c; done; }
down() {
  [ -e "$M" ] || return 0
  if ours; then cpu 3500; w "$V" r; w "$V" c; w "$L" auto
  elif [ "$(cat "$L")" = manual ]; then cpu 3500; fi      # somebody set the graphics clock meanwhile: theirs stays
  rm -f "$M"
}
apply() {
  [ $S = 200 ] && [ "$C" = 3500 ] && { down; return; }
  if [ -e "$M" ]; then ours || { down; return; }
  else [ "$(cat "$L")" = auto ] && : > "$M" && w "$L" manual || { rm -f "$M"; return; }; fi
  [ "$1" = cpu ] || { w "$V" "s 0 $S" && w "$V" "s 1 1600" && w "$V" c; } || { down; return; }
  [ "$1" = gpu ] || cpu "$C"
}
down
while read -r c n; do case $c in up) S=1600; apply gpu ;; auto) S=200; apply gpu ;; cpu) C=$n; apply cpu ;; esac; done
down
)sh";
bool start_guard()
{
    int p[2];
    if (pipe2(p, O_CLOEXEC)) return false;
    std::string env_path = "PATH=/usr/bin:/bin";
    char* env[] = { env_path.data(), nullptr };         /* without Steam's overlay and our own SDL */
    const char* argv[] = { "bash", "-c", GUARD, "tj-gpu-clock", HELPER, s_gpu.c_str(), s_mark.c_str(), "", nullptr };
    posix_spawn_file_actions_t files; posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, p[0], 0);
    posix_spawn_file_actions_addopen(&files, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&files, 2, "/dev/null", O_WRONLY, 0);
    posix_spawnattr_t attr; posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);     /* not in the game's group: a signal to that misses it */
    posix_spawnattr_setpgroup(&attr, 0);
    pid_t pid;
    const int bad = posix_spawn(&pid, "/bin/bash", &files, &attr, const_cast<char**>(argv), env);
    posix_spawn_file_actions_destroy(&files); posix_spawnattr_destroy(&attr);
    close(p[0]);
    if (bad) { close(p[1]); return false; }
    s_pipe = p[1];
    return true;
}
void tell(const char* word)
{
    if (write(s_pipe, word, strlen(word)) < 0) { close(s_pipe); s_pipe = -1; }
}

/* When to ask for the clock, called every half second with the draws a frame and the frame rate as a share of
 * the wanted one (at most 1). Separate from the thread so that a test can drive it. */
constexpr float TJ_GPU_CLOCK_BUSY = 0.65f;
struct governor {
    bool up = false;
    float share = 1;                    /* the frame rate's share, over the last seconds */
    float last[4] = { 1, 1, 1, 1 };     /* the last two seconds, without the limit below: how slow it really is */
    int n = 0;
    float before = 1, at = 0;           /* that, and the draws a frame, when the clock was raised */
    int held = 0, light = 0, quiet = 16;/* half seconds: since it was raised, with clearly less to draw, until then */
    int late = 0;                       /* half seconds with frames coming late */
    int since = 1000;                   /* ... and since it was given back */
    float vain = 0; int vain_for = 0;   /* it did not help with this many draws: not again for a while */

    /* `work`: the longest frame of this half second, as a share of the time there is for one; below 0: none known */
    /* `busy`: how much of the time the graphics chip worked lately (0 to 1); below 0: not known. */
    bool step(bool on, float load, float now, float work = -1, float busy = -1)     /* true: `up` changed */
    {
        share += ((now > 0.87f ? now : 0.87f) - share) * 0.25f;     /* limited, so that a single hitch does not count */
        last[n++ % 4] = now;
        const float real = (last[0] + last[1] + last[2] + last[3]) / 4;
        if (vain_for) vain_for--;
        if (since < 1000) since++;
        if (up) {
            held++;
            /* Fewer draws, or frames that would also be done in time at the automatic 1040 MHz. (Up to 0.1.8 only the
             * draws: 4 W for nothing in a place with as many draws but little else to do.) */
            light = load < at * 0.8f || (work >= 0 && work < 0.58f) ? light + 1 : 0;
            /* After 8 s: slow for another reason, such as the processor? Not to be told when there is more to draw
             * than before. (Up to 0.1.7 this looked at `share`, which ends at 0.87: below 52 fps every gain, also
             * 48 to 58 fps, counted as none.) */
            const bool help = share >= 0.965f || real >= before + 0.024f || load > at * 1.1f;
            if (held == 16 && !help) { vain = load; vain_for = 120; }
            else if (on && light < quiet) return false;
            up = false; since = 0; share = 1;
            return true;
        }
        if (load < TJ_GPU_CLOCK_DRAWS) share = 1;
        late = share < 0.965f ? late + 1 : 0;
        if (!on || late < 5 || (vain_for && load < vain * 1.2f)) return false;
        /* Slow for want of the processor, as with a pack of animals on screen: 3 to 5 W for nothing (up to 0.1.9). */
        if (busy >= 0 && busy < TJ_GPU_CLOCK_BUSY) return false;
        quiet = since < 60 ? (quiet < 120 ? quiet * 2 : 120) : 16;      /* needed again soon: keep it for longer */
        before = real; at = load; held = light = late = 0; up = true;
        return true;
    }
};

/* The highest clock the processor may use, called every tenth of a second with the longest frame since the last call as a
 * share of the time there is for one (1 = only just in time; below 0: there was none). */
struct saver {
    /* No limit, or one from 2800 down: left alone the busiest core averages about that, and at a limit of 3000 or
     * 3200 it sits there all the time, which takes more power than no limit at all. */
    static constexpr int STEPS = 9;
    static constexpr int MHZ[STEPS] = { 3500, 2800, 2600, 2400, 2200, 2000, 1800, 1600, 1400 };
    int at = 0;                         /* step in use */
    int hold = 0, close = 0, none = 0;  /* tenths: until it may go down again; with frames nearly late; without any */
    int late = 0, lates = 0, late_at = 0;   /* tenths left in which late frames count together; how many; the lowest step */
    int deepest = STEPS - 1, wary = 0;  /* late frames came with a lower clock than this: not again for so long */
    int again_for = 300;                /* that long; doubled each time, up to five minutes */
    float seen[15] = {}; int n = 0;     /* since the last change */

    bool set(int to, int wait)
    {
        hold = wait; n = 0; close = 0;
        if (to < 0) to = 0;
        if (to == at) return false;
        at = to;
        return true;
    }
    bool step(bool on, float share)     /* true: `at` changed */
    {
        if (hold) hold--;
        if (late) late--;
        if (wary && !--wary) deepest = STEPS - 1;
        none = share < 0 ? none + 1 : 0;
        if (!on || none >= 3) return set(0, 10);        /* loading: as fast as it goes */
        if (none) return false;
        if (share >= 2.5f) return at > 1 ? set(1, 10) : set(at, 10);    /* something is being loaded: no sign of a low clock */
        if (share >= 0.97f) {
            /* One late frame now and then comes at any clock. Two within ten seconds: this one is too low, but the
             * first step only after ten: in the busiest scenes they come as often with no limit, and it saves the most. */
            if (!late) { lates = 0; late = 100; }
            lates++;
            if (at > late_at || lates == 1) late_at = at;
            if (lates < (at == 1 ? 10 : 2)) return at > 1 ? set(at - 1, 20) : set(at, 20);
            if (at > 1) { deepest = late_at > 1 ? late_at - 1 : 1; wary = again_for; if (again_for < 3000) again_for *= 2; }
            else if (at) { deepest = 0; wary = 150; }
            lates = late = 0;
            return set(at > 4 ? at - 3 : at > 1 ? 1 : 0, 20);
        }
        close = share >= 0.90f ? close + 1 : 0;
        if (close >= 2 && at) return set(at - 1, 15);
        seen[n++ % 15] = share;
        if (hold || n < 15 || at >= deepest) return false;
        float a = 0, b = 0;                             /* the two longest: a single one may be a hitch of its own */
        for (float v : seen) { if (v > a) { b = a; a = v; } else if (v > b) b = v; }
        const float now = at ? (float)MHZ[at] : 2800;
        if (b * now / (float)MHZ[at + 1] >= (at ? 0.74f : 0.88f)) return false;     /* the first step is hardly slower */
        return set(at + 1, 0);
    }
};
constexpr int saver::MHZ[];

/* For the log only: what the machine and the game's world were doing over the last seconds, so that a slow
 * part of somebody's play can be explained afterwards. */
long read_number(const std::string& file)
{
    long v = 0;
    if (FILE* f = fopen(file.c_str(), "r")) { if (fscanf(f, "%ld", &v) != 1) v = 0; fclose(f); }
    return v;
}
struct machine {
    std::string hwmon;
    std::map<int, long> before;         /* processor time by thread */
    timespec when = {};
    machine()
    {
        glob_t g;
        if (!glob((s_gpu + "/hwmon/hwmon*").c_str(), 0, nullptr, &g)) { if (g.gl_pathc) hwmon = g.gl_pathv[0]; globfree(&g); }
    }
    std::string line(bool in_game, float gpu)
    {
        std::vector<long> mhz;
        for (int i = 0; i < 8; i++) mhz.push_back(read_number("/sys/devices/system/cpu/cpu" + std::to_string(i) + "/cpufreq/scaling_cur_freq") / 1000);
        std::sort(mhz.rbegin(), mhz.rend());
        timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
        const double secs = (double)(now.tv_sec - when.tv_sec) + (double)(now.tv_nsec - when.tv_nsec) / 1e9;
        std::map<int, long> after; std::vector<int> busy;
        if (DIR* d = opendir("/proc/self/task")) {
            while (dirent* e = readdir(d)) {
                const int id = atoi(e->d_name); long u = 0, k = 0;
                if (!id) continue;
                if (FILE* f = fopen(("/proc/self/task/" + std::string(e->d_name) + "/stat").c_str(), "r")) {
                    char text[512]; const size_t n = fread(text, 1, sizeof text - 1, f); text[n] = 0; fclose(f);
                    const char* p = strrchr(text, ')');
                    if (!p || sscanf(p + 1, " %*c %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %ld %ld", &u, &k) != 2) continue;
                    after[id] = u + k;
                    const auto old = before.find(id);
                    if (old != before.end() && secs > 0) busy.push_back((int)((double)(u + k - old->second) * 100 / (double)sysconf(_SC_CLK_TCK) / secs));
                }
            }
            closedir(d);
        }
        before.swap(after); when = now;
        std::sort(busy.rbegin(), busy.rend()); busy.resize(5);
        char out[320];
        int n = snprintf(out, sizeof out, "; gpu %ld%% %ld MHz, cpu %ld MHz, %.1f W, %ld C, threads %d %d %d %d %d",
                         std::lround(gpu * 100), read_number(hwmon + "/freq1_input") / 1000000, (mhz[0] + mhz[1] + mhz[2] + mhz[3]) / 4,
                         (double)read_number(hwmon + "/power1_average") / 1e6, read_number(hwmon + "/temp1_input") / 1000, busy[0], busy[1], busy[2], busy[3], busy[4]);
        /* time 3 = night; weather 0 = heat, 5 = rain */
        if (in_game && vm_base) snprintf(out + n, sizeof out - (size_t)n, ", time %u weather %u smog %u", vm_read32(0xA701E0), vm_read32(0xA701E8), vm_read8(0xA701EC));
        return out;
    }
};

std::atomic<int> s_awake;               /* the processor must not slow down now; the thread below waits for it */
pthread_mutex_t s_awake_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t s_awake_cond = PTHREAD_COND_INITIALIZER;
void stay_awake(bool on)
{
    pthread_mutex_lock(&s_awake_lock);
    s_awake = on;
    pthread_cond_signal(&s_awake_cond);
    pthread_mutex_unlock(&s_awake_lock);
}
void* keep_awake(void*)
{
    pthread_setname_np(pthread_self(), "tj-awake");
    const sched_param lowest = {};
    if (pthread_setschedparam(pthread_self(), SCHED_IDLE, &lowest)) return nullptr;     /* never in the game's way */
    for (;;) {
        pthread_mutex_lock(&s_awake_lock);
        while (!s_awake) pthread_cond_wait(&s_awake_cond, &s_awake_lock);
        pthread_mutex_unlock(&s_awake_lock);
        /* Half a millisecond of every one: as good as all of it, and at its 15 W limit the Deck has none to waste. */
        while (s_awake.load(std::memory_order_relaxed)) {
            timespec from, now;
            clock_gettime(CLOCK_MONOTONIC, &from);
            do {
                for (int i = 0; i < 40; i++) _mm_pause();
                clock_gettime(CLOCK_MONOTONIC, &now);
            } while ((now.tv_sec - from.tv_sec) * 1000000000L + now.tv_nsec - from.tv_nsec < 500000);
            const timespec half = { 0, 500000 }; nanosleep(&half, nullptr);
        }
    }
}

void* watch(void*)
{
    pthread_setname_np(pthread_self(), "tj-gpu-clock");
    sigset_t s; sigemptyset(&s); sigaddset(&s, SIGPIPE); pthread_sigmask(SIG_BLOCK, &s, nullptr);
    const bool talk = getenv("TJ_VKB_PERF") != nullptr;
    const char* save = getenv("TJ_CPU_SAVER");
    const bool saving = !save || strcmp(save, "0");
    governor g; machine m; saver c;
    float busy = -1;                                    /* over the last two seconds or so */
    uint32_t seen = 0, times[64]; float longest = 0, sum = 0; int frames = 0;
    for (int said = 1; s_pipe >= 0; said++) {
        float load = 0, work = -1;                      /* draws a frame, over half a second; its longest frame */
        for (int i = 0; i < 5; i++) {
            const timespec tenth = { 0, 100000000 }; nanosleep(&tenth, nullptr);
            load += (float)rsx_vkb_guest_draws() / 5;
            const float b = (float)read_number(s_gpu + "/gpu_busy_percent") / 100;
            busy = busy < 0 ? b : busy + (b - busy) * 0.05f;
            const int count = tj_present_frame_times(&seen, times);
            const uint32_t mode = vm_base ? vm_read32(0xC0410C) : 1;    /* the game's own: a new picture every 1 or 2 VBlanks */
            const float period = mode == 2 ? 33333.f : 16667.f;
            float share = -1;
            for (int k = 0; k < count; k++) {
                const float v = (float)times[k] / period;
                if (v > share) share = v;
                sum += v; frames++;
            }
            if (share > longest) longest = share;
            if (share > work) work = share;
            if (c.step(saving && !g.up, share)) tell(("cpu " + std::to_string(saver::MHZ[c.at]) + "\n").c_str());
            if (saving) cellSpursHostSetSpin(!c.at);    /* waits may poll only while the processor has no limit: 0.7 W */
        }
        const float fps = rsx_vkb_fps(), target = (float)tj_gpu_clock_target();
        const bool changed = g.step(s_on, load, fps < target ? fps / target : 1.0f, work, busy);
        if (changed) {
            tell(g.up ? "up\n" : "auto\n");
            stay_awake(g.up);
        }
        if (talk && (changed || said % 10 == 0)) {
            fprintf(stderr, "[TJ-CLOCK] %s%s: %.0f draws, %.1f fps, frame %.0f%% longest %.0f%%, cpu limit %d%s%s\n", changed ? "now " : "", g.up ? "full" : "automatic", load, fps,
                    frames ? 100 * sum / (float)frames : 0, 100 * longest, saver::MHZ[c.at],
                    changed && !g.up && g.vain_for == 120 ? " (did not help)" : "", m.line(load > 0, busy).c_str());
            longest = sum = 0; frames = 0;
        }
    }
    return nullptr;
}
}

bool tj_gpu_clock_supported()
{
    static const bool ok = [] {
        char vendor[32] = "";
        if (FILE* f = fopen("/sys/class/dmi/id/board_vendor", "r")) { if (!fgets(vendor, sizeof vendor, f)) *vendor = 0; fclose(f); }
        if (strncmp(vendor, "Valve", 5) || access(HELPER, X_OK) || access("/bin/bash", X_OK)) return false;
        glob_t g; bool found = false;
        if (!glob("/sys/class/drm/card*/device/pp_od_clk_voltage", 0, nullptr, &g)) {
            for (size_t i = 0; i < g.gl_pathc && !found; i++) {
                /* The Deck's range ends at 1600 MHz; leave any other chip alone. */
                char line[96]; bool sclk = false;
                if (FILE* f = fopen(g.gl_pathv[i], "r")) {
                    while (fgets(line, sizeof line, f)) if (!strncmp(line, "SCLK:", 5) && strstr(line, "1600M")) sclk = true;
                    fclose(f);
                }
                if (sclk) { s_gpu = g.gl_pathv[i]; s_gpu.resize(s_gpu.rfind('/')); found = true; }
            }
            globfree(&g);
        }
        return found;
    }();
    return ok;
}

void tj_gpu_clock_start(const char* marker, bool on)
{
    s_on = on;
    if (!marker || !*marker || !tj_gpu_clock_supported() || s_pipe >= 0) return;
    s_mark = marker;
    if (!start_guard()) return;
    pthread_t t;
    if (!pthread_create(&t, nullptr, watch, nullptr)) pthread_detach(t);
    const char* awake = getenv("TJ_CPU_AWAKE");
    if ((!awake || strcmp(awake, "0")) && !pthread_create(&t, nullptr, keep_awake, nullptr)) pthread_detach(t);
}
#else
bool tj_gpu_clock_supported() { return false; }
void tj_gpu_clock_start(const char*, bool) {}
#endif
void tj_gpu_clock_set(bool on) { s_on = on; }
