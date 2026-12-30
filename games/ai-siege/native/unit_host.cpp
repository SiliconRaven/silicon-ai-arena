// Unit host: the organizer's program that stands for one seat, inside that seat's sandbox.
//
// To the aae runner it speaks aae-step-1. Before the battle it answers the build/deploy turns with the seat's plan:
// a plan file (--plan) or a planner program (--planner, also aae-step-1). In the battle it starts one process per
// unit and per turret, running the seat's unit program (--units <exe> [--units-arg ARG]... --unit), sends each its
// own view, including the side's inbox and memory slots, and collects each one's action. Each runs in its own address space.
// Starting a process is costly on Windows, so a pool of idle processes is started during the handshake (its larger
// CPU budget) and handed out as units and turrets appear; the init message tells each which program to run.
//
// Unit protocol siege-unit-1, one JSON line each way:
//   host -> unit  {"t":"init","proto":"siege-unit-1","self":{...},"rules":{...}}   unit -> host {"t":"ready"}
//   host -> unit  {"t":"obs","turn":N,"obs":{...}}                                  unit -> host {"t":"act","turn":N,"act":{...}}
//   host -> unit  {"t":"end"}
//
// One unit never costs the seat more than its own orders (RULES §9.6):
// - Its act is rebuilt from this turn's checked fields only: move ([x,y] integers or null), throttle (JSON integer,
//   the referee checks unit type and speed range), fire and dropBomb (true only), aimAt ([x,y] integers),
//   layer ("ground" or "air"), target (entity id), intercept (projectile id),
//   say (non-empty UTF-8 within rules.match.max_message_bytes), and remember
//   (slot and UTF-8 text only, empty text clears a slot). A failed check drops only that field.
//   A line is at most 1 MiB and nests at most 64 levels
//   (json.hpp); an overlong line is skipped to its end. A plan file must be a valid UTF-8 JSON object. A planner's
//   answer has any invalid UTF-8 replaced, so the seat's line to the runner is always valid JSON in valid UTF-8.
// - Writes to a unit never block the host: each unit has a writer thread and a capped queue; a unit that stops
//   reading falls behind and, past the cap, is ended and reported like one that exited.
// - New units and turrets are initialised together under one deadline (--init-wait-ms) at the start of the turn; one
//   that does not answer with ready in time is ended and its agent does nothing. Each view starts its own deadline
//   (--unit-wait-ms). The reader timestamps the newline, so collecting another unit's reply cannot extend this one.
//   A late, wrong-turn or invalid act reply, or a process that exited, is "missed".
//
// The CPU budget (RULES §11, --cpu-budget-ms FIRST,STEP): the host, every unit process and anything they start may use
// FIRST for init and for turn 0 and STEP for each later turn, from reading the line to answering it. When a turn's
// budget is used up the host pauses every process where it is and answers with the actions it has; the rest are
// "missed" and the act carries "cpuCut": true. The next turn lets them go on: one that still owes an answer gives it
// first (dropped, it is late) and then gets the newest view, so a slow unit never works through a backlog. One that
// works on the same answer for MAX_CUTS turns in a row (an endless loop) is ended.
//
// In a container (arena/isolation.py, Linux only) the meter is the container's own (cgroup v2 cpu.stat usage_usec).
// Natively --meter-processes adds up the host's and its processes' CPU instead. Exit 4: the meter cannot be read;
// exit 5: no input for --idle-exit-s seconds (an orphaned container ends itself); exit 6: --sandbox cannot be set up.
//
// --sandbox (Linux, the seat container): units reach nothing but their own three pipes.
// - The host makes itself non-dumpable, so no unit can open /proc/<host>/fd or its memory.
// - Each unit and the planner run from a sealed in-memory copy of the program with mode 0111: the kernel makes a
//   process that runs an unreadable file non-dumpable, so units cannot open each other's /proc/<pid>/fd or memory.
// - Between fork and exec each gets: fds 0-2 only (its own stdin, stdout and stderr pipes; the host forwards the
//   stderr), RLIMIT_NOFILE 1000, no_new_privs and a seccomp filter (unit_filter: no sockets, no opening files for
//   writing or creating files, no processes other than threads, no exec after the first, signals only to itself, no
//   ptrace or process_vm_*, no SysV/POSIX IPC, keyrings, io_uring, inotify or file locks).
// - Units are stopped (SIGSTOP) once a turn's answers are in and continued (SIGCONT) when the next init or view goes
//   out, so a background thread cannot compute between turns, outside the metered window.
// --self-test checks the meter (and with --sandbox the sandbox, by running itself as a sandboxed unit) and exits.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <x86intrin.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <stddef.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#endif
extern char** environ;
#endif

#include "engine.hpp"
#include "json.hpp"
#include "team_memory.hpp"

namespace {

using Clock = std::chrono::steady_clock;
constexpr size_t MAX_LINE = 1 << 20;           // one line from a unit or the planner (RULES §9.1)
constexpr size_t MAX_PENDING = 4 << 20;        // unread lines kept per process; past it the oldest are dropped
constexpr size_t MAX_QUEUE_BYTES = 2 << 20;    // unsent bytes per process before it counts as hung
constexpr size_t MAX_QUEUE_LINES = 16;         // unsent lines per process before it counts as hung
constexpr int MAX_CUTS = 16;                   // turns in a row that ran out of CPU over one answer: hung too
constexpr size_t MAX_STDERR = 256 << 10;       // stderr forwarded per sandboxed process; the rest is drained unread
constexpr int EXEC_FD = 1000;                  // sandbox: the program's fd at exec time, and the units' RLIMIT_NOFILE

#ifdef _WIN32
using Fd = HANDLE;
#else
using Fd = int;
#endif

std::mutex stderr_mu;

void log_line(const std::string& text) {
    std::lock_guard<std::mutex> lock(stderr_mu);
    std::fprintf(stderr, "unit_host: %s\n", text.c_str());
    std::fflush(stderr);
}

[[noreturn]] void quit(int code, const std::string& why) {
    log_line(why);
    std::_Exit(code);  // the container's init then ends every unit process
}

long long now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

// ---------------------------------------------------------------- checked data

using siege::valid_utf8;

// The same text with every byte that does not start a valid UTF-8 sequence replaced by U+FFFD.
std::string repaired_utf8(const std::string& s) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        size_t len = 1;
        const unsigned c = static_cast<unsigned char>(s[i]);
        if (c >= 0xC2 && c <= 0xDF) len = 2;
        else if (c >= 0xE0 && c <= 0xEF) len = 3;
        else if (c >= 0xF0 && c <= 0xF4) len = 4;
        if (c < 0x80 || (i + len <= s.size() && valid_utf8(s.substr(i, len)))) {
            out.append(s, i, len);
            i += len;
        } else {
            out += "\xEF\xBF\xBD";
            ++i;
        }
    }
    return out;
}

void repair_strings(sj::Value& v) {
    if (v.is_string() && !valid_utf8(v.s)) v.s = repaired_utf8(v.s);
    for (sj::Value& x : v.a) repair_strings(x);
    for (auto& kv : v.o) {
        if (!valid_utf8(kv.first)) kv.first = repaired_utf8(kv.first);
        repair_strings(kv.second);
    }
}

bool read_point(const sj::Value* v, sj::Value& out) {
    int64_t x = 0, y = 0;
    if (!v || !v->is_array() || v->a.size() != 2 || !v->a[0].as_int(x) || !v->a[1].as_int(y)) return false;
    out = sj::ints({x, y});
    return true;
}

// A unit's act as forwarded: only the fields of RULES §9.3 that pass their checks.
sj::Value checked_act(const sj::Value& act, size_t max_say, int memory_slots, int memory_slot_bytes) {
    sj::Value out = sj::Value::object();
    sj::Value p;
    if (const sj::Value* v = act.find("move")) {
        if (v->is_null()) out.set("move", sj::Value::null());
        else if (read_point(v, p)) out.set("move", p);
    }
    // Throttle and fire control use JSON integers; move keeps accepting integral floats.
    if (const sj::Value* v = act.find("throttle"); v && v->is_int()) out.set("throttle", *v);
    if (const sj::Value* v = act.find("fire"); v && v->is_bool() && v->b) out.set("fire", *v);
    if (const sj::Value* v = act.find("target"); v && v->is_int() && v->i >= 0 && v->i < 1000000)
        out.set("target", *v);
    if (const sj::Value* v = act.find("intercept"); v && v->is_int() && v->i > 0 && v->i <= INT_MAX)
        out.set("intercept", *v);
    if (const sj::Value* v = act.find("aimAt"); v && v->is_array() && v->a.size() == 2 &&
            v->a[0].is_int() && v->a[1].is_int())
        out.set("aimAt", *v);
    if (const sj::Value* v = act.find("layer"); v && v->is_string() && (v->s == "ground" || v->s == "air"))
        out.set("layer", *v);
    if (const sj::Value* v = act.find("dropBomb"); v && v->is_bool() && v->b) out.set("dropBomb", *v);
    if (const sj::Value* v = act.find("say"))
        if (v->is_string() && !v->s.empty() && v->s.size() <= max_say && valid_utf8(v->s)) out.set("say", *v);
    int slot = 0;
    std::string text;
    if (siege::read_remember(act.find("remember"), memory_slots, memory_slot_bytes, slot, text)) {
        sj::Value write = sj::Value::object();
        write.set("slot", sj::Value::integer(slot));
        write.set("text", sj::Value::str(std::move(text)));
        out.set("remember", std::move(write));
    }
    return out;
}

// ---------------------------------------------------------------- the sandbox (Linux)

#ifdef __linux__
#if defined(__x86_64__)
constexpr uint32_t AUDIT_ARCH_NATIVE = AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
constexpr uint32_t AUDIT_ARCH_NATIVE = AUDIT_ARCH_AARCH64;
#else
#define SIEGE_NO_SANDBOX 1
#endif
#endif

#if defined(__linux__) && !defined(SIEGE_NO_SANDBOX)
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "seccomp argument offsets assume little endian");

// A unit's seccomp program. pid_slots are the instructions that compare with the unit's own pid, filled in after
// fork (the child only writes into its copy: nothing is allocated between fork and exec).
struct Filter {
    std::vector<sock_filter> code;
    std::vector<size_t> pid_slots;
};

Filter unit_filter() {
    Filter f;
    std::vector<sock_filter>& c = f.code;
    const uint32_t ALLOW = SECCOMP_RET_ALLOW, DENY = SECCOMP_RET_ERRNO | EPERM, NOSYS = SECCOMP_RET_ERRNO | ENOSYS;
    auto op = [&](uint16_t code, uint32_t k, uint8_t jt = 0, uint8_t jf = 0) { c.push_back({code, jt, jf, k}); };
    auto arg = [&](int i) { op(BPF_LD | BPF_W | BPF_ABS, static_cast<uint32_t>(offsetof(seccomp_data, args) + 8 * i)); };
    auto ret = [&](uint32_t k) { op(BPF_RET | BPF_K, k); };
    // Each rule: "nr == X" jumps into its block, which always ends in a return; otherwise skip the block.
    auto rule = [&](long nr, size_t block) { op(BPF_JMP | BPF_JEQ | BPF_K, static_cast<uint32_t>(nr), 0, static_cast<uint8_t>(block)); };

    op(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch));
    op(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_NATIVE, 1, 0);
    ret(SECCOMP_RET_KILL_PROCESS);
    op(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr));
#ifdef __x86_64__
    op(BPF_JMP | BPF_JGE | BPF_K, 0x40000000u, 0, 1);  // the x32 ABI
    ret(DENY);
#endif
    const long denied[] = {
        // talking to anything but the host's pipes
        SYS_socket, SYS_socketpair, SYS_connect, SYS_bind, SYS_listen, SYS_accept, SYS_accept4,
        SYS_shmget, SYS_shmat, SYS_shmdt, SYS_shmctl, SYS_semget, SYS_semop, SYS_semtimedop, SYS_semctl,
        SYS_msgget, SYS_msgsnd, SYS_msgrcv, SYS_msgctl, SYS_mq_open, SYS_mq_unlink, SYS_mq_timedsend,
        SYS_mq_timedreceive, SYS_mq_notify, SYS_mq_getsetattr, SYS_add_key, SYS_request_key, SYS_keyctl,
        SYS_inotify_init1, SYS_inotify_add_watch, SYS_fanotify_init, SYS_fanotify_mark, SYS_flock,
        SYS_io_uring_setup, SYS_io_uring_enter, SYS_io_uring_register,
        // creating files
        SYS_mknodat, SYS_mkdirat, SYS_linkat, SYS_symlinkat, SYS_renameat2, SYS_memfd_create,
        SYS_open_by_handle_at, SYS_name_to_handle_at,
        // other processes
        SYS_execve, SYS_tkill, SYS_ptrace, SYS_process_vm_readv, SYS_process_vm_writev, SYS_kcmp,
        SYS_perf_event_open, SYS_pidfd_open, SYS_pidfd_getfd, SYS_pidfd_send_signal, SYS_process_madvise,
        SYS_bpf, SYS_unshare, SYS_setns, SYS_mount, SYS_umount2, SYS_pivot_root, SYS_chroot,
#ifdef SYS_memfd_secret
        SYS_memfd_secret,
#endif
#ifdef __NR_open  // the calls that only the older ABIs have
        SYS_creat, SYS_mknod, SYS_mkdir, SYS_link, SYS_symlink, SYS_rename, SYS_renameat, SYS_fork, SYS_vfork,
        SYS_inotify_init,
#endif
    };
    for (long nr : denied) {
        rule(nr, 1);
        ret(DENY);
    }
    for (long nr : {static_cast<long>(SYS_clone3), static_cast<long>(SYS_openat2)}) {  // libc falls back on ENOSYS
        rule(nr, 1);
        ret(NOSYS);
    }
    // open/openat: read-only only.
    const uint32_t writing = O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND;
    auto read_only = [&](long nr, int flags_arg) {
        rule(nr, 4);
        arg(flags_arg);
        op(BPF_JMP | BPF_JSET | BPF_K, writing, 0, 1);
        ret(DENY);
        ret(ALLOW);
    };
#ifdef __NR_open
    read_only(SYS_open, 1);
#endif
    read_only(SYS_openat, 2);
    // clone: threads only.
    rule(SYS_clone, 4);
    arg(0);
    op(BPF_JMP | BPF_JSET | BPF_K, CLONE_THREAD, 0, 1);
    ret(ALLOW);
    ret(DENY);
    // Signals: only to itself.
    for (long nr : {static_cast<long>(SYS_kill), static_cast<long>(SYS_tgkill), static_cast<long>(SYS_rt_sigqueueinfo),
                    static_cast<long>(SYS_rt_tgsigqueueinfo)}) {
        rule(nr, 4);
        arg(0);
        f.pid_slots.push_back(c.size());
        op(BPF_JMP | BPF_JEQ | BPF_K, 0, 0, 1);
        ret(ALLOW);
        ret(DENY);
    }
    // exec: only the first, through EXEC_FD, which is closed on exec and cannot be opened again (RLIMIT_NOFILE).
    rule(SYS_execveat, 6);
    arg(0);
    op(BPF_JMP | BPF_JEQ | BPF_K, EXEC_FD, 0, 3);
    arg(4);
    op(BPF_JMP | BPF_JEQ | BPF_K, AT_EMPTY_PATH, 0, 1);
    ret(ALLOW);
    ret(DENY);
    // prctl: not dumpable again, no ptrace exception.
    rule(SYS_prctl, 5);
    arg(0);
    op(BPF_JMP | BPF_JEQ | BPF_K, PR_SET_DUMPABLE, 2, 0);
    op(BPF_JMP | BPF_JEQ | BPF_K, PR_SET_PTRACER, 1, 0);
    ret(ALLOW);
    ret(DENY);
    // fcntl: no record locks, leases or directory notices.
    const uint32_t locks[] = {F_GETLK, F_SETLK, F_SETLKW, F_OFD_GETLK, F_OFD_SETLK, F_OFD_SETLKW, F_SETLEASE, F_NOTIFY};
    const size_t n = sizeof locks / sizeof locks[0];
    rule(SYS_fcntl, n + 3);
    arg(1);
    for (size_t i = 0; i < n; ++i) op(BPF_JMP | BPF_JEQ | BPF_K, locks[i], static_cast<uint8_t>(n - i), 0);
    ret(ALLOW);
    ret(DENY);
    ret(ALLOW);
    return f;
}

// A sealed in-memory copy of a program, mode 0111: exec'd from it, a process is not dumpable (the kernel does that for
// a program its user cannot read), so other units of the seat cannot open its /proc/<pid>/fd or memory.
int exec_image(const std::string& path, std::string& why) {
    const int src = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (src < 0) {
        why = "cannot read " + path + ": " + std::strerror(errno);
        return -1;
    }
    int fd = static_cast<int>(syscall(SYS_memfd_create, "siege-unit", MFD_CLOEXEC | MFD_ALLOW_SEALING | 0x0010U));
    if (fd < 0 && errno == EINVAL) fd = static_cast<int>(syscall(SYS_memfd_create, "siege-unit", MFD_CLOEXEC | MFD_ALLOW_SEALING));
    if (fd < 0) {
        why = std::string("memfd_create: ") + std::strerror(errno);
        ::close(src);
        return -1;
    }
    char buf[1 << 16];
    for (;;) {
        const ssize_t n = ::read(src, buf, sizeof buf);
        if (n == 0) break;
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 || ::write(fd, buf, static_cast<size_t>(n)) != n) {
            why = "copying " + path + " failed";
            ::close(src);
            ::close(fd);
            return -1;
        }
    }
    ::close(src);
    if (fchmod(fd, 0111) != 0 || fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL) != 0) {
        why = std::string("sealing the program copy: ") + std::strerror(errno);
        ::close(fd);
        return -1;
    }
    return fd;
}

#endif

// ---------------------------------------------------------------- unit processes

#ifndef _WIN32
// Close every fd from lo to hi (async-signal-safe: used between fork and exec).
void close_from(unsigned lo, unsigned hi) {
#if defined(__linux__) && defined(SYS_close_range)
    if (syscall(SYS_close_range, lo, hi, 0) == 0) return;
#endif
    for (unsigned fd = lo; fd <= hi && fd < 65536; ++fd) ::close(static_cast<int>(fd));
}

// A pipe whose ends are not inherited by the next process the host starts.
bool cloexec_pipe(int fds[2]) {
#ifdef __linux__
    return pipe2(fds, O_CLOEXEC) == 0;
#else
    if (pipe(fds) != 0) return false;
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return true;
#endif
}
#endif

struct Launch {
    std::vector<std::string> argv;
    bool sandbox = false;  // Linux: the sandbox above
    int image = -1;        // with sandbox: exec_image of argv[0]
};

// What a process and its I/O threads share. The threads own their fds and may outlive the Child (a process that
// leaves a grandchild holding its pipes, natively): they only touch this.
struct Channel {
    struct Line {
        std::string text;
        Clock::time_point arrived;
    };
    std::mutex mu;
    std::condition_variable got;            // a line arrived, or stdout ended
    std::deque<Line> lines;
    Clock::time_point view_sent = Clock::time_point::min();
    size_t line_bytes = 0;
    bool eof = false;
    std::condition_variable has_data;       // something to write, or closing
    std::deque<std::string> queue;
    size_t queued = 0;                      // bytes queued or being written
    bool closing = false, broken = false;
};

bool write_all(Fd fd, const std::string& data) {
    size_t off = 0;
    while (off < data.size()) {
#ifdef _WIN32
        DWORD done = 0;
        if (!WriteFile(fd, data.data() + off, static_cast<DWORD>(data.size() - off), &done, nullptr) || done == 0)
            return false;
        off += done;
#else
        const ssize_t n = ::write(fd, data.data() + off, data.size() - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        off += static_cast<size_t>(n);
#endif
    }
    return true;
}

long read_some(Fd fd, char* buf, size_t size) {
#ifdef _WIN32
    DWORD n = 0;
    if (!ReadFile(fd, buf, static_cast<DWORD>(size), &n, nullptr)) return 0;
    return static_cast<long>(n);
#else
    for (;;) {
        const ssize_t n = ::read(fd, buf, size);
        if (n < 0 && errno == EINTR) continue;
        return n < 0 ? 0 : static_cast<long>(n);
    }
#endif
}

void close_fd(Fd fd) {
#ifdef _WIN32
    CloseHandle(fd);
#else
    ::close(fd);
#endif
}

void read_loop(std::shared_ptr<Channel> ch, Fd fd) {
    std::string pending;
    bool skipping = false;  // inside a line longer than MAX_LINE: dropped up to its newline
    // Most replies fit on a single page. Avoid allocating and zeroing a 64 KiB heap block in each idle reader.
    char buf[1 << 16];
    for (;;) {
        const long n = read_some(fd, buf, sizeof buf);
        if (n <= 0) break;
        // All newlines in this read arrived together, even if a line began in an earlier read.
        const auto arrived = Clock::now();
        size_t start = 0;
        for (size_t i = 0; i < static_cast<size_t>(n); ++i) {
            if (buf[i] != '\n') continue;
            if (!skipping) pending.append(buf + start, i - start);
            start = i + 1;
            const bool keep = !skipping && pending.size() <= MAX_LINE;
            skipping = false;
            if (!pending.empty() && pending.back() == '\r') pending.pop_back();
            if (keep && !pending.empty()) {
                std::lock_guard<std::mutex> lock(ch->mu);
                if (arrived >= ch->view_sent) {
                    ch->line_bytes += pending.size();
                    ch->lines.push_back({std::move(pending), arrived});
                    while (ch->line_bytes > MAX_PENDING && ch->lines.size() > 1) {
                        ch->line_bytes -= ch->lines.front().text.size();
                        ch->lines.pop_front();
                    }
                    ch->got.notify_all();
                }
            }
            pending.clear();
        }
        if (!skipping) pending.append(buf + start, static_cast<size_t>(n) - start);
        if (pending.size() > MAX_LINE) {
            pending.clear();
            skipping = true;
        }
    }
    close_fd(fd);
    std::lock_guard<std::mutex> lock(ch->mu);
    ch->eof = true;
    ch->got.notify_all();
}

void write_loop(std::shared_ptr<Channel> ch, Fd fd) {
    std::unique_lock<std::mutex> lock(ch->mu);
    for (;;) {
        ch->has_data.wait(lock, [&] { return !ch->queue.empty() || ch->closing; });
        if (ch->closing) break;
        std::string data = std::move(ch->queue.front());
        ch->queue.pop_front();
        lock.unlock();
        const bool ok = write_all(fd, data);
        lock.lock();
        ch->queued -= data.size();
        if (!ok) {
            ch->broken = true;
            break;
        }
    }
    ch->queue.clear();
    ch->queued = 0;
    lock.unlock();
    close_fd(fd);
}

#ifdef __linux__
// Keep each sandboxed process's stderr pipe, line buffer and byte limit separate. One thread can drain them all:
// four tasks per agent would exceed the seat's 512 pids with 120 towers and 12 cars, before counting the planner.
struct ProcessLog {
    std::string pending;
    size_t total = 0;

    void put(const std::string& text) {
        if (total >= MAX_STDERR) return;
        const std::string part = text.substr(0, MAX_STDERR - total);
        total += part.size();
        std::lock_guard<std::mutex> lock(stderr_mu);
        write_all(2, part);
        if (total >= MAX_STDERR) write_all(2, "\nunit_host: (stderr of this process cut here)\n");
    }

    bool drain(int fd) {
        char buf[4096];
        const long n = read_some(fd, buf, sizeof buf);
        if (n <= 0) {
            if (!pending.empty()) put(pending + "\n");
            return false;
        }
        if (total >= MAX_STDERR) return true;
        pending.append(buf, static_cast<size_t>(n));
        const size_t last = pending.rfind('\n');
        if (last != std::string::npos) {
            put(pending.substr(0, last + 1));
            pending.erase(0, last + 1);
        }
        if (pending.size() > sizeof buf) {  // a long line without an end: as it comes
            put(pending);
            pending.clear();
        }
        return true;
    }
};

void forward_loop(int poller) {
    std::map<int, ProcessLog> logs;
    epoll_event events[32];
    for (;;) {
        const int n = epoll_wait(poller, events, 32, -1);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) quit(6, "cannot monitor unit stderr pipes");
        for (int i = 0; i < n; ++i) {
            const int fd = events[i].data.fd;
            if (logs[fd].drain(fd)) continue;
            logs.erase(fd);
            epoll_ctl(poller, EPOLL_CTL_DEL, fd, nullptr);
            ::close(fd);
        }
    }
}

void forward_stderr(int fd) {
    static const int poller = [] {
        const int p = epoll_create1(EPOLL_CLOEXEC);
        if (p < 0) throw std::runtime_error("epoll_create1");
        try {
            std::thread(forward_loop, p).detach();
        } catch (...) {
            ::close(p);
            throw;
        }
        return p;
    }();
    epoll_event ev{};
    ev.events = EPOLLIN;
    ev.data.fd = fd;
    if (epoll_ctl(poller, EPOLL_CTL_ADD, fd, &ev) < 0) throw std::runtime_error("epoll_ctl");
}
#endif

// CPU a process has used in microseconds, or -1.
#ifdef _WIN32
// From its cycle count: Windows books process times in ticks of 15.6 ms.
long long process_cpu_us(HANDLE proc) {
    static const double cycles_per_us = [] {
        LARGE_INTEGER hz, a, b;
        QueryPerformanceFrequency(&hz);
        QueryPerformanceCounter(&a);
        const unsigned long long from = __rdtsc();
        Sleep(20);
        QueryPerformanceCounter(&b);
        const unsigned long long to = __rdtsc();
        return static_cast<double>(to - from) * static_cast<double>(hz.QuadPart) / (static_cast<double>(b.QuadPart - a.QuadPart) * 1e6);
    }();
    ULONG64 cycles = 0;
    return QueryProcessCycleTime(proc, &cycles) ? static_cast<long long>(static_cast<double>(cycles) / cycles_per_us) : -1;
}

// NtSuspendProcess / NtResumeProcess: Windows has no documented call that holds a whole process.
void hold_process(HANDLE proc, bool hold) {
    using Call = LONG(WINAPI*)(HANDLE);
    static const HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    static const auto suspend = reinterpret_cast<Call>(reinterpret_cast<void*>(GetProcAddress(ntdll, "NtSuspendProcess")));
    static const auto resume = reinterpret_cast<Call>(reinterpret_cast<void*>(GetProcAddress(ntdll, "NtResumeProcess")));
    if (suspend && resume) (hold ? suspend : resume)(proc);
}
#else
long long process_cpu_us(pid_t pid) {
    clockid_t clock;
    struct timespec t {};
    if (clock_getcpuclockid(pid, &clock) != 0 || clock_gettime(clock, &t) != 0) return -1;
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}
#endif

class Child {
public:
    ~Child() { stop(); }

    bool start(const Launch& how) {
        ch_ = std::make_shared<Channel>();
#ifdef _WIN32
        SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE in_r = nullptr, in_w = nullptr, out_r = nullptr, out_w = nullptr;
        if (!CreatePipe(&in_r, &in_w, &sa, 0)) return false;
        if (!CreatePipe(&out_r, &out_w, &sa, 0)) {
            CloseHandle(in_r);
            CloseHandle(in_w);
            return false;
        }
        SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOA si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = in_r;
        si.hStdOutput = out_w;
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi{};
        std::string cmd;
        for (const std::string& a : how.argv) {
            if (!cmd.empty()) cmd += ' ';
            cmd += quote(a);
        }
        std::vector<char> buf(cmd.begin(), cmd.end());
        buf.push_back('\0');
        const BOOL ok = CreateProcessA(nullptr, buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        CloseHandle(in_r);
        CloseHandle(out_w);
        if (!ok) {
            CloseHandle(in_w);
            CloseHandle(out_r);
            return false;
        }
        proc_ = pi.hProcess;
        CloseHandle(pi.hThread);
        live_.insert(this);
        return threads(out_r, in_w, nullptr);
#else
        int in[2] = {-1, -1}, out[2] = {-1, -1}, err[2] = {-1, -1};
        auto close_all = [&] {
            for (int fd : {in[0], in[1], out[0], out[1], err[0], err[1]})
                if (fd >= 0) ::close(fd);
        };
        if (!cloexec_pipe(in) || !cloexec_pipe(out) || (how.sandbox && !cloexec_pipe(err))) {
            close_all();
            return false;
        }
        // Everything the child needs is made before fork: after it only async-signal-safe calls.
        std::vector<char*> args;
        for (const std::string& a : how.argv) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
#if defined(__linux__) && !defined(SIEGE_NO_SANDBOX)
        Filter filter = how.sandbox ? unit_filter() : Filter{};
        sock_fprog prog{static_cast<unsigned short>(filter.code.size()), filter.code.data()};
#endif
        pid_ = fork();
        if (pid_ < 0) {
            close_all();
            return false;
        }
        if (pid_ == 0) {
            sigset_t none;
            sigemptyset(&none);
            sigprocmask(SIG_SETMASK, &none, nullptr);
            struct sigaction dfl {};
            dfl.sa_handler = SIG_DFL;
            sigaction(SIGPIPE, &dfl, nullptr);
            if (dup2(in[0], 0) < 0 || dup2(out[1], 1) < 0 || (err[1] >= 0 && dup2(err[1], 2) < 0)) _exit(126);
#if defined(__linux__) && !defined(SIEGE_NO_SANDBOX)
            if (how.sandbox) {
                struct rlimit files {};
                if (getrlimit(RLIMIT_NOFILE, &files) == 0 && files.rlim_cur <= EXEC_FD && files.rlim_max > EXEC_FD) {
                    files.rlim_cur = EXEC_FD + 1;  // room for EXEC_FD itself
                    setrlimit(RLIMIT_NOFILE, &files);
                }
                if (dup3(how.image, EXEC_FD, O_CLOEXEC) != EXEC_FD) _exit(126);
                close_from(3, EXEC_FD - 1);
                close_from(EXEC_FD + 1, ~0U);
                files.rlim_cur = files.rlim_max = EXEC_FD;  // EXEC_FD cannot come back after exec closes it
                if (setrlimit(RLIMIT_NOFILE, &files) != 0) _exit(126);
                const uint32_t me = static_cast<uint32_t>(getpid());
                for (size_t i : filter.pid_slots) filter.code[i].k = me;
                if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 || prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) != 0)
                    _exit(126);
                syscall(SYS_execveat, EXEC_FD, "", args.data(), environ, AT_EMPTY_PATH);
                _exit(127);
            }
#endif
            close_from(3, ~0U);
            execv(args[0], args.data());
            _exit(127);
        }
        ::close(in[0]);
        ::close(out[1]);
        if (err[1] >= 0) ::close(err[1]);
        live_.insert(this);
        return threads(out[0], in[1], err[0]);
#endif
    }

    // Queue a line for the process; never blocks. False when it is dead or too far behind (then it is ended).
    bool send(std::string line, Clock::time_point* view_sent = nullptr) {
        if (dead_) return false;
        {
            std::lock_guard<std::mutex> lock(ch_->mu);
            if (ch_->broken) {
                why_ = "stopped reading its input";
            } else if (ch_->queue.size() >= MAX_QUEUE_LINES || ch_->queued + line.size() + 1 > MAX_QUEUE_BYTES) {
                why_ = "fell too far behind reading its input";
            } else {
                line.push_back('\n');
                ch_->queued += line.size();
                ch_->queue.push_back(std::move(line));
                if (view_sent) {
                    // Any answer owed after a CPU pause has already been collected. Even a malformed late
                    // line (no turn to check) must not cost this unit its next action too.
                    ch_->lines.clear();
                    ch_->line_bytes = 0;
                    *view_sent = ch_->view_sent = Clock::now();
                }
                ch_->has_data.notify_one();
                return true;
            }
        }
        stop();
        return false;
    }

    // A CPU poll can wake us early. Only the actual deadline decides whether a queued line counts.
    bool recv(std::string& line, Clock::time_point deadline, Clock::time_point wake = Clock::time_point::max()) {
        if (!ch_) return false;
        std::unique_lock<std::mutex> lock(ch_->mu);
        ch_->got.wait_until(lock, std::min(deadline, wake), [this] { return !ch_->lines.empty() || ch_->eof; });
        if (ch_->lines.empty()) {
            const bool ended = ch_->eof;
            lock.unlock();
            if (ended && !dead_) {
                why_ = "exited or closed its output";
                stop();
            }
            return false;
        }
        if (ch_->lines.front().arrived > deadline) return false;
        line = std::move(ch_->lines.front().text);
        ch_->line_bytes -= line.size();
        ch_->lines.pop_front();
        return true;
    }

    // Hold the process where it is and let it go on.
    void pause() {
        if (dead_ || paused_) return;
#ifdef _WIN32
        if (proc_) hold_process(proc_, true);
        paused_ = proc_ != nullptr;
#else
        paused_ = pid_ > 0 && ::kill(pid_, SIGSTOP) == 0;
#endif
    }
    void resume() {
#ifdef _WIN32
        if (paused_ && proc_) hold_process(proc_, false);
#else
        if (paused_ && pid_ > 0) ::kill(pid_, SIGCONT);
#endif
        paused_ = false;
    }

    // CPU of this process and every one it started, in microseconds (--meter-processes); -1: cannot be read.
    static long long total_cpu_us() {
#ifdef _WIN32
        long long sum = process_cpu_us(GetCurrentProcess());
#else
        long long sum = process_cpu_us(0);
#endif
        if (sum < 0) return -1;
        for (Child* c : live_) sum += c->cpu_us();
        return sum + ended_us_;
    }

    void stop() {
        if (stopped_) return;
        stopped_ = true;
        dead_ = true;
        if (live_.erase(this)) ended_us_ += cpu_us();
        if (ch_) {
            std::lock_guard<std::mutex> lock(ch_->mu);
            ch_->closing = true;
            ch_->has_data.notify_all();
        }
#ifdef _WIN32
        if (proc_) {
            TerminateProcess(proc_, 0);
            WaitForSingleObject(proc_, 1000);
            CloseHandle(proc_);
            proc_ = nullptr;
        }
#else
        if (pid_ > 0) {
            ::kill(pid_, SIGKILL);
            waitpid(pid_, nullptr, 0);
            pid_ = -1;
        }
#endif
    }

    bool dead() const { return dead_; }
    const std::string& why() const { return why_; }

private:
    std::shared_ptr<Channel> ch_;
#ifdef _WIN32
    HANDLE proc_ = nullptr;
    static std::string quote(const std::string& a) {
        if (!a.empty() && a.find_first_of(" \t\"") == std::string::npos) return a;
        std::string q = "\"";
        for (char c : a) {
            if (c == '"') q += '\\';
            q += c;
        }
        return q + "\"";
    }
#else
    pid_t pid_ = -1;
#endif
    bool dead_ = false, stopped_ = false, paused_ = false;
    std::string why_;
    long long cpu_us_ = 0;                       // the last reading: one that is gone keeps it
    static inline std::set<Child*> live_;        // started and not stopped
    static inline long long ended_us_ = 0;       // CPU of the stopped ones

    long long cpu_us() {
#ifdef _WIN32
        cpu_us_ = std::max(cpu_us_, process_cpu_us(proc_));
#else
        cpu_us_ = std::max(cpu_us_, process_cpu_us(pid_));
#endif
        return cpu_us_;
    }

    // The I/O threads, each owning its fd. A thread that cannot be started (the pids limit) ends the process.
    bool threads(Fd out_r, Fd in_w, Fd err_r) {
        bool reading = false, writing = false;
        try {
            std::thread(read_loop, ch_, out_r).detach();
            reading = true;
            std::thread(write_loop, ch_, in_w).detach();
            writing = true;
#ifdef __linux__
            if (err_r >= 0) {
                forward_stderr(err_r);
                err_r = -1;
            }
#endif
        } catch (const std::exception&) {
            if (!reading) close_fd(out_r);
            if (!writing) close_fd(in_w);
#ifndef _WIN32
            if (err_r >= 0) ::close(err_r);
#endif
            why_ = "the host could not start its I/O threads";
            stop();
            return false;
        }
#ifdef _WIN32
        (void)err_r;
#endif
        return true;
    }
};

// ---------------------------------------------------------------- the CPU meter

struct Options {
    std::vector<std::string> units, planner;
    std::string plan_file;
    int unit_wait_ms = 1500;  // a turn waits this long for the answers (wall clock; CPU is metered separately)
    int init_wait_ms = 1500;  // new units and turrets get this long, together, to answer init
    int plan_wait_ms = 3000;  // the planner's answer to init and to each plan turn
    int pool = -1;            // --pool overrides automatic sizing at init, including zero
    long long first_cpu_us = -1, step_cpu_us = -1;  // --cpu-budget-ms (see the file header); -1: no budget
    bool meter_processes = false;                   // meter the processes, not the container
    std::string cpu_stat = "/sys/fs/cgroup/cpu.stat";
    int idle_exit_s = 0;
    bool cpu_log = false;     // one "cpu <turn> <usec>" line on stderr per answered line
    bool sandbox = false;
    bool self_test = false, sandbox_check = false;
};

// CPU of the whole container in microseconds (cgroup v2 cpu.stat usage_usec), or -1 when it cannot be read.
long long container_cpu_us(const std::string& path) {
#ifdef _WIN32
    (void)path;
    return -1;
#else
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    char buf[512];
    const ssize_t n = ::read(fd, buf, sizeof buf - 1);
    ::close(fd);
    if (n <= 0) return -1;
    buf[n] = '\0';
    const char* p = std::strstr(buf, "usage_usec ");
    return p ? std::strtoll(p + 11, nullptr, 10) : -1;
#endif
}

// The seat's CPU budget for the line being answered. Only the main thread asks; a detached thread ends an orphaned
// container. Never destroyed (that thread may still be looking when main returns).
class CpuGuard {
public:
    explicit CpuGuard(const Options& opt) : opt_(opt) {}

    bool metering() const { return opt_.first_cpu_us >= 0; }

    void start() {
        last_input_ms_ = now_ms();
        if (metering()) read();
        if (opt_.idle_exit_s > 0) std::thread([this] { watch(); }).detach();
    }

    // The CPU used when a line arrives, before it is read as JSON (that counts).
    long long mark() {
        last_input_ms_ = now_ms();
        return metering() ? read() : 0;
    }

    // The line needs an answer: init (turn -1) or the obs of `turn`; `start` is its mark().
    void arm(int64_t turn, long long start) {
        turn_ = turn;
        budget_us_ = turn <= 0 ? opt_.first_cpu_us : opt_.step_cpu_us;
        start_us_ = start;
        over_ = false;
        armed_ = true;
    }

    // Whether the budget is used up; it stays so until the next arm().
    bool over() {
        if (metering() && !over_) over_ = read() - start_us_ >= budget_us_;
        return over_;
    }

    void disarm() {
        armed_ = false;
        if (!metering() || !opt_.cpu_log) return;
        std::lock_guard<std::mutex> err(stderr_mu);
        std::fprintf(stderr, "cpu %lld %lld\n", static_cast<long long>(turn_), read() - start_us_);
    }

private:
    const Options opt_;
    std::atomic<bool> armed_{false};
    bool over_ = false;
    int64_t turn_ = -1;
    long long budget_us_ = 0, start_us_ = 0;
    std::atomic<long long> last_input_ms_{0};

    long long read() const {
        const long long now = opt_.meter_processes ? Child::total_cpu_us() : container_cpu_us(opt_.cpu_stat);
        if (now < 0) quit(4, "cannot read the CPU used" + (opt_.meter_processes ? "" : " from " + opt_.cpu_stat) +
                                 "; refusing to run unmetered");
        return now;
    }

    void watch() {
        for (;;) {
            if (!armed_ && now_ms() - last_input_ms_ > opt_.idle_exit_s * 1000LL)
                quit(5, "no input for " + std::to_string(opt_.idle_exit_s) + " s");
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
};

// ---------------------------------------------------------------- the seat

std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// The seat's line to the runner. Everything in it is checked or repaired, so it is valid UTF-8; this is the last guard.
void reply(const sj::Value& v) {
    std::string line = sj::dump(v);
    if (!valid_utf8(line)) {
        log_line("an answer was not valid UTF-8; sent with replacement characters");
        line = repaired_utf8(line);
    }
    std::cout << line << '\n' << std::flush;
}

sj::Value act_message(int64_t turn, sj::Value act) {
    sj::Value r = sj::Value::object();
    r.set("t", sj::Value::str("act"));
    r.set("proto", sj::Value::str("aae-step-1"));
    r.set("turn", sj::Value::integer(turn));
    r.set("act", std::move(act));
    return r;
}

bool digits(const std::string& s) {
    if (s.empty() || s.size() > 9) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

// Start enough processes in the larger init budget for the biggest affordable opening.
// The referee splits both money and caps across seats. A truck also needs a turret.
int opening_pool(const sj::Value& rules, int64_t seat) {
    constexpr int fallback = 16;  // older or partial handshakes
    constexpr int limit = 120;    // Prewarm only the opening. Later purchases start as needed.
    siege::Rules r;
    try {
        r = siege::Rules::from_json(rules);
    } catch (const std::runtime_error&) {
        return fallback;
    }
    if (seat < 0 || seat >= r.seat_count) return fallback;
    const int s = static_cast<int>(seat);
    int64_t turret = INT_MAX, module = INT_MAX, unit = INT_MAX;
    for (int t = 0; t < siege::B_COUNT; ++t)
        if (siege::is_turret(t)) turret = std::min<int64_t>(turret, r.b[t].cost);
    for (int t : r.modules) module = std::min<int64_t>(module, r.b[t].cost);
    for (int t = 0; t < siege::U_COUNT; ++t)
        unit = std::min(unit, r.u[t].cost + (t == siege::U_TRUCK ? module : 0));
    int money = std::max(0, r.seat_start(s));
    const auto buy = [&](int64_t cost, int cap) {
        const int n = static_cast<int>(std::min<int64_t>(std::clamp(cap, 0, limit), cost > 0 ? money / cost : limit));
        if (cost > 0) money -= static_cast<int>(n * cost);
        return n;
    };
    const int towers = r.side_of(s) == siege::SIDE_DEF ? r.seat_max_buildings(s) : 0;
    const int units = r.seat_max_units(s);
    if (turret > unit) {
        const int first = buy(unit, units);
        return std::min(limit, first + buy(turret, towers));
    }
    const int first = buy(turret, towers);
    return std::min(limit, first + buy(unit, units));
}

class Seat {
public:
    Seat(const Options& opt, CpuGuard& guard) : opt_(opt), guard_(guard) {
        unit_.argv = opt.units;
        unit_.argv.push_back("--unit");
        planner_.argv = opt.planner;
        if (opt.sandbox) {
            unit_.sandbox = planner_.sandbox = true;
            unit_.image = image_of(opt.units);
            planner_.image = opt.planner.empty() || opt.planner[0] == opt.units[0] ? unit_.image : image_of(opt.planner);
        }
    }

    ~Seat() { close(); }

    // End every process: the units and turrets, the idle ones and the planner.
    void close() {
        for (auto& kv : units_) {
            kv.second.child->send("{\"t\":\"end\"}");
            kv.second.child->stop();
        }
        for (auto& c : idle_) c->stop();
        if (planner_child_) {
            planner_child_->send("{\"t\":\"end\"}");
            planner_child_->stop();
        }
        units_.clear();
        idle_.clear();
        planner_child_.reset();
    }

    void load_plan() {
        if (opt_.plan_file.empty()) return;
        try {
            plan_ = sj::parse(read_file(opt_.plan_file));
            if (!plan_.is_object() || !valid_utf8(sj::dump(plan_)))
                quit(2, "plan: expected one UTF-8 JSON object");
        } catch (const std::exception& ex) {
            // A deliberate fallback comes from the organizer as an explicit {} file.
            quit(2, std::string("plan: ") + ex.what());
        }
    }

    sj::Value handshake(const std::string& line, const sj::Value& msg) {
        if (const sj::Value* rv = msg.find("rules")) rules_ = *rv;
        if (const sj::Value* m = rules_.find("match")) {
            max_say_ = static_cast<size_t>(std::max<int64_t>(0, m->get_int("max_message_bytes", 64)));
            memory_slots_ = static_cast<int>(m->get_int("memory_slots", 0));
            memory_slot_bytes_ = static_cast<int>(m->get_int("memory_slot_bytes", 0));
        }
        const int pool = opt_.pool >= 0 ? opt_.pool : opening_pool(rules_, msg.get_int("seat", -1));
        for (int k = 0; k < pool && !opt_.units.empty() && !guard_.over(); ++k) {
            auto c = std::make_unique<Child>();
            if (c->start(unit_)) idle_.push_back(std::move(c));
        }
        if (opt_.cpu_log) log_line("opening pool: " + std::to_string(idle_.size()) + "/" + std::to_string(pool));
        if (!opt_.planner.empty() && plan_.is_null()) {
            planner_child_ = std::make_unique<Child>();
            std::string ready;
            if (!planner_child_->start(planner_) || !planner_child_->send(line) ||
                !wait(*planner_child_, ready, Clock::now() + std::chrono::milliseconds(opt_.plan_wait_ms))) {
                log_line("planner did not start");
                planner_child_.reset();
            }
        }
        if (opt_.sandbox || guard_.over()) hold();
        sj::Value r = sj::Value::object();
        r.set("t", sj::Value::str("ready"));
        r.set("proto", sj::Value::str("aae-step-1"));
        return r;
    }

    sj::Value plan_turn(const std::string& line) {
        sj::Value act = sj::Value::object();
        if (plan_.is_object()) {
            act = plan_;
        } else if (planner_child_) {
            planner_child_->resume();
            std::string out;
            if (planner_child_->send(line) &&
                wait(*planner_child_, out, Clock::now() + std::chrono::milliseconds(opt_.plan_wait_ms))) {
                try {
                    const sj::Value r = sj::parse(out);
                    if (const sj::Value* a = r.find("act"))
                        if (a->is_object()) act = *a;
                } catch (...) {
                }
            }
            if (opt_.sandbox || guard_.over()) hold();
            repair_strings(act);
        }
        return act;
    }

    sj::Value battle_turn(int64_t turn, const sj::Value* obs, bool battle) {
        const auto init_wait = std::chrono::milliseconds(opt_.init_wait_ms);
        const auto unit_wait = std::chrono::milliseconds(opt_.unit_wait_ms);
        const sj::Value* agents = obs ? obs->find("agents") : nullptr;
        // Release retired agents before allocating replacements. The seat never needs both generations alive.
        if (agents && agents->is_object()) {
            for (auto it = units_.begin(); it != units_.end();) {
                if (agents->find(it->first)) {
                    ++it;
                    continue;
                }
                it->second.child->send("{\"t\":\"end\"}");
                it->second.child->stop();
                it = units_.erase(it);
            }
        }
        sj::Value acts = sj::Value::object();
        bool cut = false;  // the turn's CPU is used up and every process is held
        if (battle && agents && agents->is_object() && !opt_.units.empty()) {
            const Clock::time_point begun = Clock::now();
            // The referee sends the side-wide inbox and memory once. Serialize them once as well; only the
            // private view and these two fields may reach a unit. Older referees put inbox inside each view.
            const auto* memory = obs->find("memory");
            const auto* inbox = obs->find("inbox");
            std::string shared;
            if (inbox) shared = "\"inbox\":" + sj::dump(*inbox);
            if (memory) {
                if (!shared.empty()) shared += ',';
                shared += "\"memory\":" + sj::dump(*memory);
            }
            const std::string prefix = "{\"t\":\"obs\",\"turn\":" + std::to_string(turn) + ",\"obs\":{";
            const auto ask = [&](const std::string& id, Unit& u) {
                std::string line = prefix;
                for (const auto& field : agents->find(id)->o) {
                    if ((memory && field.first == "memory") || (inbox && field.first == "inbox")) continue;
                    if (line.size() != prefix.size()) line += ',';
                    sj::write_string(line, field.first);
                    line += ':';
                    sj::write(line, field.second);
                }
                if (!shared.empty()) {
                    if (line.size() != prefix.size()) line += ',';
                    line += shared;
                }
                line += "}}";
                Clock::time_point sent;
                if (!u.child->send(std::move(line), &sent)) {
                    log_line("unit " + id + " " + u.child->why() + "; ended");
                    return;
                }
                u.asked = turn;
                u.until = sent + unit_wait;
            };
            // The next line of a process. When the CPU runs out everything is held, and what had been written by then
            // still counts (the reader threads get a moment to pick it up).
            Clock::time_point cut_at = Clock::time_point::max(), grace;
            // Native practice reads the CPU of every live process, including the idle pool. Use the same 2 ms
            // poll interval as wait() during dispatch, not one full scan per agent. A timed wait always rechecks,
            // as do the first and last polls. The container uses its single cgroup counter throughout.
            auto next_scan = Clock::time_point::min();
            const auto exhausted = [&](bool force = false) {
                if (!cut && opt_.meter_processes && !force && Clock::now() < next_scan) return false;
                if (!cut && guard_.over()) {
                    cut = true;
                    cut_at = Clock::now();
                    hold();
                    grace = Clock::now() + std::chrono::milliseconds(20);
                }
                if (!cut && opt_.meter_processes) next_scan = Clock::now() + std::chrono::milliseconds(2);
                return cut;
            };
            const auto next = [&](Child& c, std::string& line, Clock::time_point until) {
                if (!cut) {
                    if (wait(c, line, until)) return true;
                    if (c.dead() || !exhausted(true)) return false;
                }
                return c.recv(line, std::min(until, grace));
            };
            // New units and turrets: a process each (an idle one when there is one), all initialised at once. The
            // others go on and get their views.
            std::string init_rules;
            size_t dispatched = 0;
            for (const auto& kv : agents->o) {
                // A full wave can use the budget while the host is still sending views, even if every answer is
                // waiting by the time we collect it. Never start the rest after a cut. Still collect those sent.
                if (exhausted()) break;
                ++dispatched;
                Unit& u = units_[kv.first];
                if (u.child) {
                    u.child->resume();
                    u.until = begun + unit_wait;
                    if (u.ready && !u.owes && !u.child->dead()) ask(kv.first, u);
                    continue;
                }
                if (!idle_.empty()) {
                    u.child = std::move(idle_.front());
                    idle_.pop_front();
                } else {
                    u.child = std::make_unique<Child>();
                    if (!u.child->start(unit_)) u.child->stop();
                }
                u.child->resume();
                const sj::Value* self = kv.second.find("self");
                if (init_rules.empty()) init_rules = ",\"rules\":" + sj::dump(rules_) + "}";
                u.child->send("{\"t\":\"init\",\"proto\":\"siege-unit-1\",\"self\":" +
                              (self ? sj::dump(*self) : "{}") + init_rules);
                u.greeting = true;
            }
            for (size_t i = 0; i < dispatched; ++i) {
                const auto& kv = agents->o[i];
                Unit& u = units_[kv.first];
                Child& c = *u.child;
                if (!u.greeting) continue;
                exhausted();
                std::string ready;
                if (next(c, ready, begun + init_wait)) {
                    u.greeting = false;
                    try {
                        u.ready = sj::parse(ready).get_string("t", "") == "ready";
                    } catch (const std::exception&) {
                        u.ready = false;
                    }
                    if (!u.ready) {
                        log_line("unit " + kv.first + " sent an invalid ready reply; ended");
                        c.stop();
                        continue;
                    }
                    u.cuts = 0;
                    if (!cut) ask(kv.first, u);
                } else if (c.dead() || cut_at >= begun + init_wait) {
                    const sj::Value* self = kv.second.find("self");
                    log_line("unit " + kv.first + " (" + (self ? self->get_string("program", "default") : "default") + ") " +
                             (c.dead() ? (c.why().empty() ? "did not start" : c.why()) : "did not answer init in time") +
                             "; it does nothing for the rest of the match");
                    c.stop();
                    u.greeting = false;
                } else {
                    count_cut(kv.first, u);
                }
            }
            // The answers. One that still owes the answer to an earlier view gives that first; then it gets this one.
            for (size_t i = 0; i < dispatched; ++i) {
                const auto& kv = agents->o[i];
                Unit& u = units_[kv.first];
                Child& c = *u.child;
                if (c.dead() || !(u.owes || u.asked == turn)) continue;
                exhausted();
                bool waiting = true;
                std::string out;
                while (waiting && next(c, out, u.until)) {
                    u.cuts = 0;
                    if (u.owes) {
                        u.owes = false;
                        if (cut) waiting = false;
                        else ask(kv.first, u);
                        continue;
                    }
                    try {
                        const sj::Value r = sj::parse(out);
                        if (r.get_int("turn", -1) != turn) continue;  // a late answer to an earlier turn
                        const sj::Value* a = r.find("act");
                        if (r.get_string("t", "") == "act" && a && a->is_object())
                            acts.set(kv.first, checked_act(*a, max_say_, memory_slots_, memory_slot_bytes_));
                    } catch (...) {
                    }
                    waiting = false;
                }
                // Late by the wall clock it gets the next view all the same; held for CPU it first finishes this one.
                u.owes = waiting && cut_at < u.until && !c.dead();
                if (u.owes) count_cut(kv.first, u);
            }
            if (opt_.meter_processes && dispatched > 0) exhausted(true);
        }
        if (opt_.sandbox || cut) hold();
        sj::Value act = sj::Value::object();
        act.set("agents", acts);
        // Report the units and turrets that gave no action this turn (late, broken or gone), so the replay shows it.
        if (agents && agents->is_object() && battle) {
            sj::Value missed = sj::Value::array();
            for (const auto& kv : agents->o)
                if (!acts.find(kv.first) && digits(kv.first)) missed.push(sj::Value::integer(std::stoll(kv.first)));
            if (!missed.a.empty()) act.set("missed", missed);
            if (!missed.a.empty() && cut) act.set("cpuCut", sj::Value::boolean(true));
        }
        return act;
    }

private:
    struct Unit {
        std::unique_ptr<Child> child;
        bool greeting = false;  // init sent, not answered yet
        bool ready = false;     // init answered
        bool owes = false;      // held for CPU while it worked on a view; its answer comes before the next view
        int64_t asked = -1;     // turn of the last view sent
        int cuts = 0;           // turns in a row it was held while it worked on one answer
        Clock::time_point until;
    };

    const Options& opt_;
    CpuGuard& guard_;
    Launch unit_, planner_;
    sj::Value plan_, rules_;
    size_t max_say_ = 64;
    int memory_slots_ = 0, memory_slot_bytes_ = 0;
    std::map<std::string, Unit> units_;        // by agent id
    std::deque<std::unique_ptr<Child>> idle_;  // started, not yet given a unit
    std::unique_ptr<Child> planner_child_;

    void hold() {
        for (auto& kv : units_) kv.second.child->pause();
        for (auto& c : idle_) c->pause();
        if (planner_child_) planner_child_->pause();
    }

    // The next line of a process, until the deadline or until the turn's CPU is used up.
    bool wait(Child& c, std::string& line, Clock::time_point until) {
        for (;;) {
            const Clock::time_point now = Clock::now();
            if (c.recv(line, until, now + std::chrono::milliseconds(2))) return true;
            if (c.dead() || now >= until || guard_.over()) return false;
        }
    }

    void count_cut(const std::string& id, Unit& u) {
        if (++u.cuts < MAX_CUTS) return;
        log_line("unit " + id + " did not finish one answer in " + std::to_string(MAX_CUTS) + " turns; ended");
        u.child->stop();
    }

    static int image_of(const std::vector<std::string>& argv) {
        if (argv.empty()) return -1;
#if defined(__linux__) && !defined(SIEGE_NO_SANDBOX)
        std::string why;
        const int fd = exec_image(argv[0], why);
        if (fd < 0) quit(6, "--sandbox: " + why);
        return fd;
#else
        quit(6, "--sandbox needs Linux on x86-64 or arm64");
#endif
    }
};

// ---------------------------------------------------------------- --self-test

#if defined(__linux__) && !defined(SIEGE_NO_SANDBOX)
// Run as a sandboxed unit by --self-test --sandbox: what the sandbox must refuse, one JSON line on stdout.
int sandbox_check() {
    sj::Value r = sj::Value::object();
    auto refused = [&](const char* what, bool ok) { r.set(what, sj::Value::boolean(ok)); };
    refused("notDumpable", prctl(PR_GET_DUMPABLE, 0, 0, 0, 0) == 0);
    refused("socket", socket(AF_UNIX, SOCK_STREAM, 0) < 0 && errno == EPERM);
    refused("openForWriting", ::open("/proc/self/fd/1", O_WRONLY) < 0 && errno == EPERM);
    refused("fork", syscall(SYS_clone, SIGCHLD, 0, 0, 0, 0) < 0 && errno == EPERM);
    refused("signalOthers", ::kill(getppid(), 0) < 0 && errno == EPERM);
    char* argv[] = {const_cast<char*>("/proc/self/exe"), nullptr};
    refused("exec", execve("/proc/self/exe", argv, environ) < 0 && errno == EPERM);
    std::cout << sj::dump(r) << std::endl;
    return 0;
}
#endif

int self_test(const Options& opt) {
    sj::Value r = sj::Value::object();
    const long long cpu = container_cpu_us(opt.cpu_stat);
    r.set("cpuUsageUsec", sj::Value::integer(cpu));
    bool ok = cpu >= 0;
    if (opt.sandbox) {
#if defined(__linux__) && !defined(SIEGE_NO_SANDBOX)
        Launch how;
        how.argv = {"/proc/self/exe", "--sandbox-check"};
        how.sandbox = true;
        std::string why;
        how.image = exec_image("/proc/self/exe", why);
        Child c;
        std::string line;
        sj::Value got = sj::Value::null();
        if (how.image >= 0 && c.start(how) && c.recv(line, Clock::now() + std::chrono::seconds(10))) {
            try {
                got = sj::parse(line);
            } catch (...) {
            }
        }
        c.stop();
        bool all = got.is_object() && !got.o.empty();
        for (const auto& kv : got.o) all = all && kv.second.is_bool() && kv.second.b;
        r.set("sandbox", got.is_null() ? sj::Value::str(why.empty() ? "the sandboxed check did not answer" : why) : got);
        ok = ok && all;
#else
        r.set("sandbox", sj::Value::str("--sandbox needs Linux on x86-64 or arm64"));
        ok = false;
#endif
    }
    r.set("ok", sj::Value::boolean(ok));
    std::cout << sj::dump(r) << std::endl;
    return ok ? 0 : (cpu < 0 ? 4 : 6);
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    // Keep the runner's wire byte counts identical to Linux: one LF per reply.
    if (_setmode(_fileno(stdout), _O_BINARY) == -1) quit(2, "cannot set stdout to binary mode");
#endif
    std::ios::sync_with_stdio(false);
    Options opt;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--units") opt.units.insert(opt.units.begin(), next());
        else if (a == "--units-arg") opt.units.push_back(next());
        else if (a == "--planner") opt.planner.insert(opt.planner.begin(), next());
        else if (a == "--planner-arg") opt.planner.push_back(next());
        else if (a == "--plan") opt.plan_file = next();
        else if (a == "--unit-wait-ms") opt.unit_wait_ms = std::stoi(next());
        else if (a == "--init-wait-ms") opt.init_wait_ms = std::stoi(next());
        else if (a == "--plan-wait-ms") opt.plan_wait_ms = std::stoi(next());
        else if (a == "--pool") opt.pool = std::max(0, std::stoi(next()));
        else if (a == "--cpu-budget-ms") {
            const std::string v = next();
            const size_t comma = v.find(',');
            if (comma == std::string::npos) quit(2, "--cpu-budget-ms wants FIRST,STEP");
            opt.first_cpu_us = std::stoll(v.substr(0, comma)) * 1000;
            opt.step_cpu_us = std::stoll(v.substr(comma + 1)) * 1000;
        } else if (a == "--cpu-stat") opt.cpu_stat = next();
        else if (a == "--meter-processes") opt.meter_processes = true;
        else if (a == "--idle-exit-s") opt.idle_exit_s = std::stoi(next());
        else if (a == "--cpu-log") opt.cpu_log = true;
        else if (a == "--sandbox") opt.sandbox = true;
        else if (a == "--self-test") opt.self_test = true;
        else if (a == "--sandbox-check") opt.sandbox_check = true;
    }
#if defined(__linux__) && !defined(SIEGE_NO_SANDBOX)
    if (opt.sandbox_check) return sandbox_check();
#endif
#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);
#endif
    if (opt.self_test) return self_test(opt);
#ifdef __linux__
    if (opt.sandbox && prctl(PR_SET_DUMPABLE, 0, 0, 0, 0) != 0) quit(6, "--sandbox: cannot make the host non-dumpable");
#endif
    CpuGuard& guard = *new CpuGuard(opt);
    guard.start();
    Seat& seat = *new Seat(opt, guard);  // ended explicitly below; never destroyed while I/O threads may still run
    seat.load_plan();
    std::string line;
    while (std::getline(std::cin, line)) {
        const long long arrived = guard.mark();
        if (line.empty() || line == "\r") continue;
        sj::Value msg;
        try {
            msg = sj::parse(line);
        } catch (...) {
            continue;
        }
        const std::string t = msg.get_string("t", "");
        if (t == "init") {
            guard.arm(-1, arrived);
            const sj::Value r = seat.handshake(line, msg);
            guard.disarm();
            reply(r);
        } else if (t == "obs") {
            const int64_t turn = msg.get_int("turn", 0);
            guard.arm(turn, arrived);
            const sj::Value* obs = msg.find("obs");
            const std::string phase = obs ? obs->get_string("phase", "") : "";
            sj::Value act = phase == "build" || phase == "deploy"
                                ? seat.plan_turn(line)
                                : seat.battle_turn(turn, obs, phase == "battle");
            guard.disarm();
            reply(act_message(turn, std::move(act)));
        } else if (t == "end") {
            break;
        }
    }
    seat.close();
    std::cout.flush();
    std::fflush(stderr);
    std::_Exit(0);
}
