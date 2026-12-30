// The init of the small PC: the only program of ours that runs in it. It mounts what there is, waits on the console port `modelkaizo` for what the
// host wants, runs one command at a time as an ordinary user without rights, and gives back its output and the files that it made.
//
// The PC has no network card. Names are answered here, with made-up addresses in 10.64/16; whoever connects to one of them ends up here, too, and
// the host gets the name and the port and decides. So no address of the outer world can be reached that has no name, and the host sees no packets.
//
// Frames, both ways: 1 byte kind, 4 bytes length (little endian), body. A number `id` in front has 4 bytes.
//   host: F path 0 data   a file for the next run, /work/... or /folder/...     f  the same, not to be changed
//         R "seconds MB ms rows columns root net port port ...\n" command       MB: for it, 0 for all; ms: the time of day since 1970; ports besides 80, 443, 22 and 9418
//         I input   C end of input   K stop   T "rows columns" of the terminal
//         Y id 1 or 0: connected or not   B id data   X id: no more data   Z id: closed   W id n (4 bytes): so many bytes of B have been taken
//         N bytes: chance from the host, answered with H. A PC that starts from a kept state would otherwise throw the same dice each time
//   here: H version   O output   E errors   M path 0 data: a file that is new or changed   G path: one that is gone
//         D "code late cut memory ms"   late: its time was over; cut: files beyond the limits; memory: it wanted more than there is
//         U id port (2 bytes) name: a connection is wanted   B X Z W as above
// After D nothing of the run is left: its processes are gone, and /work, /folder, /tmp and the home folder are new.
#include <linux/in.h>
#include <linux/sockios.h>
#include <linux/types.h>

typedef unsigned char u8; typedef unsigned int u32;
struct ifreq { char name[16]; union { struct sockaddr_in at; short flags; char room[24]; }; };
static unsigned short net16(unsigned short v) { return v >> 8 | v << 8; }
static u32 net32(u32 v) { return __builtin_bswap32(v); }
#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define NONBLOCK O_NONBLOCK
#define CLOEXEC 02000000
#define MSG_NOSIGNAL 0x4000
#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#ifndef MNT_DETACH
#define MNT_DETACH 2
#endif
#define EMPTY(v) ((v).to == (v).from)

enum { USER = 1000, CONNECTIONS = 64, NAMES = 1024, WINDOW = 256 << 10, FILES = 2000, ONE = 16 << 20, ALL = 64 << 20, PART = 32 << 10 };

static int port = -1, lost;
static long long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
static void say(const char *what, const char *of) { dprintf(2, "init: %s %s: %d\n", what, of, errno); }
static void halt(const char *why) { say("cannot go on:", why); reboot(LINUX_REBOOT_CMD_POWER_OFF); for (;;) sleep(1000); }

// ---- the port
static void put(const void *data, size_t n) {
    const char *p = data;
    while (n) {
        const ssize_t w = write(port, p, n); if (w > 0) { p += w; n -= w; continue; }
        struct pollfd f = {port, POLLOUT, 0}; poll(&f, 1, 100);
    }
}
static void head(char kind, u32 n) { const u8 h[5] = {(u8)kind, n, n >> 8, n >> 16, n >> 24}; put(h, 5); }
static void frame(char kind, const void *data, u32 n) { head(kind, n); put(data, n); }
static void of_id(char kind, u32 id, const void *data, u32 n) { head(kind, n + 4); put(&id, 4); put(data, n); }

// ---- bytes that wait for a slow reader
struct queue { char *p; size_t from, to, room; };
static void push(struct queue *q, const void *data, size_t n) {
    if (q->to + n > q->room) {
        const size_t have = q->to - q->from; size_t room = q->room ? q->room : 4096; while (room < have + n) room *= 2;
        char *p = room == q->room ? q->p : malloc(room); if (!p) halt("memory"); memmove(p, q->p + q->from, have); if (p != q->p) free(q->p);
        q->p = p; q->room = room; q->from = 0; q->to = have;
    }
    memcpy(q->p + q->to, data, n); q->to += n;
}
static void drop(struct queue *q) { free(q->p); memset(q, 0, sizeof *q); }
// How many bytes went; -1 if the other side is gone.
static ssize_t drain(struct queue *q, int fd) {
    size_t all = 0;
    while (!EMPTY(*q)) {
        const ssize_t w = write(fd, q->p + q->from, q->to - q->from); if (w < 0 && errno == EAGAIN) break;
        if (w <= 0) return -1;
        q->from += w; all += w;
    }
    if (EMPTY(*q)) q->from = q->to = 0;
    return all;
}

// ---- mounts
static void write_to(const char *file, const char *text) { const int f = open(file, O_WRONLY); if (f < 0 || write(f, text, strlen(text)) < 0) say("cannot write", file); if (f >= 0) close(f); }
static int number_in(const char *file, const char *key) {  // after `key` in a file of the kernel
    char b[4096]; const int f = open(file, O_RDONLY); const ssize_t n = f < 0 ? -1 : read(f, b, sizeof b - 1); if (f >= 0) close(f);
    if (n <= 0) return 0;
    b[n] = 0; const char *at = strstr(b, key); if (!at) return 0;
    for (at += strlen(key); *at == ' ' || *at == ':'; at++) {}
    return atoi(at);
}
static const struct { const char *from, *to; int mode; } live[] = {{"/run/work", "/work", 0755}, {"/run/folder", "/folder", 0755}, {"/run/home", "/home/user", 0755}, {"/run/tmp", "/tmp", 01777}, {"/run/vartmp", "/var/tmp", 01777}, {"/run/shm", "/dev/shm", 01777}};
enum { LIVE = sizeof live / sizeof *live };
static void anew(void) {  // everything that can be written to
    for (int i = LIVE; i--;) umount2(live[i].to, MNT_DETACH);
    umount2("/run", MNT_DETACH); if (mount("tmpfs", "/run", "tmpfs", MS_NOSUID | MS_NODEV, "size=70%,nr_inodes=50000,mode=755")) halt("/run");
    for (int i = 0; i < LIVE; i++) {
        mkdir(live[i].from, 0755); chmod(live[i].from, live[i].mode); if (i < 3) chown(live[i].from, USER, USER);
        if (mount(live[i].from, live[i].to, 0, MS_BIND, 0)) say("cannot mount", live[i].to);
    }
}
static long octal(const char *p, int n) { long v = 0; for (; n && (*p == ' ' || *p == '0'); n--) p++; for (; n && *p >= '0' && *p <= '7'; n--) v = v * 8 + *p++ - '0'; return v; }
static void untar(const char *from) {  // into the current folder: the beginning of a new disk
    static char h[512], b[65536]; char name[260], old[104]; const int f = open(from, O_RDONLY); if (f < 0) halt("no disk");
    while (read(f, h, 512) == 512 && !memcmp(h + 257, "ustar", 5)) {
        const long mode = octal(h + 100, 8), size = octal(h + 124, 12); int to = -1; name[0] = 0;
        if (h[345]) { strlcpy(name, h + 345, 156); strlcat(name, "/", sizeof name); } strlcat(name, h, strlen(name) + 101 < sizeof name ? strlen(name) + 101 : sizeof name); strlcpy(old, h + 157, 101);
        if (h[156] == '5') mkdir(name, mode); else if (h[156] == '2') symlink(old, name); else if (h[156] == '1') link(old, name);
        else if (h[156] == '0' || !h[156]) { to = open(name, O_WRONLY | O_CREAT | O_TRUNC, mode); if (to < 0) say("cannot write", name); }
        for (long left = (size + 511) / 512 * 512, of = size; left > 0;) {
            const ssize_t n = read(f, b, left < (long)sizeof b ? left : (long)sizeof b); if (n <= 0) halt("the disk ends too early");
            const long mine = n < of ? n : of; if (to >= 0 && mine > 0 && write(to, b, mine) != mine) halt("no room for the disk");
            left -= n; of -= mine;
        }
        if (to >= 0) { close(to); chmod(name, mode); }
    }
    close(f);
}
static void begin(void) {
    const char *all[] = {"/dev", "/proc", "/sys", "/root", 0}; for (int i = 0; all[i]; i++) mkdir(all[i], 0755);
    mount("dev", "/dev", "devtmpfs", MS_NOSUID, 0); const int c = open("/dev/console", O_RDWR); if (c >= 0) { dup2(c, 0); dup2(c, 1); dup2(c, 2); if (c > 2) close(c); }
    mount("proc", "/proc", "proc", MS_NOSUID, 0); mount("sys", "/sys", "sysfs", MS_NOSUID, 0);
    const int new_one = mount("/dev/vda", "/root", "squashfs", MS_RDONLY | MS_NODEV | MS_NOSUID, 0) != 0; if (new_one && mount("tmpfs", "/root", "tmpfs", 0, "size=90%,mode=755")) halt("/root");
    chdir("/root");
    if (new_one) { untar("/dev/vda"); const char *more[] = {"dev", "proc", "sys", "run", "tmp", "work", "folder", "home", "home/user", "var/tmp", 0}; for (int i = 0; more[i]; i++) mkdir(more[i], 0755); }
    mount("/dev", "dev", 0, MS_MOVE, 0); mount("/proc", "proc", 0, MS_MOVE, 0); mount("/sys", "sys", 0, MS_MOVE, 0); mount(".", "/", 0, MS_MOVE, 0); chroot("."); chdir("/");
    mkdir("/dev/pts", 0755); mkdir("/dev/shm", 0755); mount("pts", "/dev/pts", "devpts", MS_NOSUID | MS_NOEXEC, "mode=620,ptmxmode=666"); symlink("/proc/self/fd", "/dev/fd"); symlink("/proc/self/fd/0", "/dev/stdin"); symlink("/proc/self/fd/1", "/dev/stdout"); symlink("/proc/self/fd/2", "/dev/stderr");
    if (mount("cgroup", "/sys/fs/cgroup", "cgroup2", MS_NOSUID, 0)) say("cannot mount", "cgroup"); else write_to("/sys/fs/cgroup/cgroup.subtree_control", "+memory +pids");
    anew();
}
static void find_port(void) {
    char at[64], name[32];
    for (int tries = 0; tries < 500 && port < 0; tries++, port < 0 ? msleep(10) : 0) for (int d = 0; d < 4 && port < 0; d++) for (int p = 0; p < 4 && port < 0; p++) {
        snprintf(at, sizeof at, "/sys/class/virtio-ports/vport%dp%d/name", d, p); const int f = open(at, O_RDONLY); if (f < 0) continue;
        const ssize_t n = read(f, name, sizeof name - 1); close(f); if (n < 10 || memcmp(name, "modelkaizo", 10)) continue;
        snprintf(at, sizeof at, "/dev/vport%dp%d", d, p); port = open(at, O_RDWR | O_NONBLOCK | CLOEXEC);
    }
    if (port < 0) halt("no port `modelkaizo`");
}

// ---- names and connections
struct connection { int fd, open, name, taken; struct queue out; char ended, closing; };  // out: from the host. taken: not told to it yet. open: 1 asked for, 2 connected
static struct connection line[CONNECTIONS]; static int sent[CONNECTIONS];  // sent: bytes on their way to the host that it has not taken yet
static char *names[NAMES]; static int known, dns = -1, door[32], doors; static u32 serial, id_of[CONNECTIONS];
static u32 address(int name) { return 0x0a400000u + 256 + name; }  // 10.64.1.0 and on
static int listener(int type, u32 at, int number) {
    struct sockaddr_in a = {0}; a.sin_family = AF_INET; a.sin_port = net16((unsigned short)number); a.sin_addr.s_addr = net32(at); const int s = syscall(__NR_socket, AF_INET, type | NONBLOCK | CLOEXEC, 0); const int one = 1;
    syscall(__NR_setsockopt, s, 1, 2, &one, sizeof one); if (syscall(__NR_bind, s, &a, sizeof a) || (type == SOCK_STREAM && syscall(__NR_listen, s, 64))) { close(s); return -1; }
    return s;
}
static void network(void) {
    struct ifreq r = {0}; struct sockaddr_in *a = &r.at; const int s = syscall(__NR_socket, AF_INET, SOCK_DGRAM | CLOEXEC, 0);
    strcpy(r.name, "lo"); r.flags = 1 | 8 /* up, loopback */; ioctl(s, SIOCSIFFLAGS, &r);
    strcpy(r.name, "lo:1"); memset(a, 0, sizeof *a); a->sin_family = AF_INET; a->sin_addr.s_addr = net32(0x0a400001); if (ioctl(s, SIOCSIFADDR, &r)) say("no address", "");
    a->sin_addr.s_addr = net32(0xffff0000); if (ioctl(s, SIOCSIFNETMASK, &r)) say("no mask", ""); close(s);
}
static void close_net(void) {
    if (dns >= 0) close(dns);
    dns = -1; while (doors) close(door[--doors]); while (known) free(names[--known]);
    for (int i = 0; i < CONNECTIONS; i++) if (line[i].open) { of_id('Z', id_of[i], 0, 0); close(line[i].fd); drop(&line[i].out); memset(&line[i], 0, sizeof line[i]); sent[i] = 0; }
}
static void open_net(const char *more, int all) {  // all: 0: names are answered with "there is none", which is faster than no answer
    const int usual[] = {80, 443, 22, 9418}; dns = listener(SOCK_DGRAM, 0x7f000001, 53); if (!all) return;
    for (int i = 0; i < 4; i++) if ((door[doors] = listener(SOCK_STREAM, 0, usual[i])) >= 0) doors++;
    while (*more == ' ' && doors < 32) { const int p = atoi(++more); if (p > 0 && p < 65536 && (door[doors] = listener(SOCK_STREAM, 0, p)) >= 0) doors++; while (*more && *more != ' ') more++; }
}
static void answer_name(void) {
    u8 q[512], r[600]; struct sockaddr_in a; int size = sizeof a, at = 12, n = syscall(__NR_recvfrom, dns, q, sizeof q, 0, &a, &size), o = 0; char name[256]; if (n < 17) return;
    while (at < n && q[at]) { const int l = q[at++]; if (l > 63 || at + l >= n || o + l > 250) return; if (o) name[o++] = '.'; while (l > 0 && at < n) { int k = l; while (k--) name[o++] = tolower(q[at++]); break; } }
    name[o] = 0; if (++at + 4 > n) return;
    const int a_kind = q[at] == 0 && q[at + 1] == 1; at += 4; int i = 0; while (i < known && strcmp(names[i], name)) i++;
    if (doors && i == known && known < NAMES && strchr(name, '.')) names[known++] = strdup(name);
    memcpy(r, q, at); r[2] = 0x81; r[3] = i < known ? 0x80 : 0x83; r[4] = 0; r[5] = 1; memset(r + 6, 0, 6); n = at;
    if (a_kind && i < known) { const u32 is = address(i); const u8 x[] = {0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, is >> 24, is >> 16, is >> 8, is}; memcpy(r + n, x, sizeof x); n += sizeof x; r[7] = 1; }
    syscall(__NR_sendto, dns, r, n, MSG_NOSIGNAL, &a, sizeof a);
}
static void come_in(int from) {
    struct sockaddr_in a; int size = sizeof a, i = 0; const int s = syscall(__NR_accept4, from, 0, 0, NONBLOCK | CLOEXEC); if (s < 0) return;
    syscall(__NR_getsockname, s, &a, &size); const int name = (int)(net32(a.sin_addr.s_addr) - address(0)); while (i < CONNECTIONS && line[i].open) i++;
    if (i == CONNECTIONS || name < 0 || name >= known) { close(s); return; }
    memset(&line[i], 0, sizeof line[i]); line[i].fd = s; line[i].open = 1; line[i].name = name; sent[i] = 0; id_of[i] = ++serial;
    char b[260]; const int p = net16(a.sin_port), n = strlen(names[name]); b[0] = p; b[1] = p >> 8; memcpy(b + 2, names[name], n); of_id('U', id_of[i], b, n + 2);
}
static struct connection *with(u32 id) { for (int i = 0; i < CONNECTIONS; i++) if (line[i].open && id_of[i] == id) return &line[i]; return 0; }
static void part_from(struct connection *c, int tell) { if (tell) of_id('Z', id_of[c - line], 0, 0); close(c->fd); drop(&c->out); memset(c, 0, sizeof *c); }
static void move(struct connection *c, int can) {
    static char b[PART]; const int i = c - line; const ssize_t w = drain(&c->out, c->fd); if (w < 0) { part_from(c, 1); return; }
    if ((c->taken += w) >= WINDOW / 4 || (c->taken && EMPTY(c->out))) { const u32 n = c->taken; of_id('W', id_of[i], &n, 4); c->taken = 0; }
    if (c->closing && EMPTY(c->out)) { if (c->closing == 2) { part_from(c, 1); return; } if (c->closing == 1) syscall(__NR_shutdown, c->fd, 1); c->closing = 3; }
    if ((can & POLLERR) || (c->ended && c->closing == 3)) { part_from(c, 1); return; }
    if (!(can & (POLLIN | POLLHUP | POLLERR)) || c->ended || sent[i] >= WINDOW) return;
    const ssize_t n = read(c->fd, b, sizeof b); if (n > 0) { of_id('B', id_of[i], b, n); sent[i] += n; } else if (!n) { of_id('X', id_of[i], 0, 0); c->ended = 1; } else if (errno != EAGAIN) { part_from(c, 1); return; }
}

// ---- the files of a run
struct seen { char *path; unsigned long ino; long long size, sec, nsec; char still; };
static struct seen *before; static int seen_n; static int cut; static long total; static int counted;
typedef void each(const char *path, const struct stat *s);
static void walk(const char *folder, each *f, int deep) {
    char at[1024]; DIR *d = opendir(folder); struct dirent e, *r; if (!d) return;
    while (!readdir_r(d, &e, &r) && r) {
        if (!strcmp(e.d_name, ".") || !strcmp(e.d_name, "..")) continue;
        if (snprintf(at, sizeof at, "%s/%s", folder, e.d_name) >= (int)sizeof at) { cut = 1; continue; }
        struct stat s; if (lstat(at, &s)) continue;
        if (S_ISDIR(s.st_mode)) { if (deep < 32) walk(at, f, deep + 1); else cut = 1; } else if (S_ISREG(s.st_mode)) f(at, &s);
    }
    closedir(d);
}
static void remember(const char *path, const struct stat *s) {
    if (seen_n % 256 == 0) { before = realloc(before, (seen_n + 256) * sizeof *before); if (!before) halt("memory"); }
    before[seen_n++] = (struct seen){strdup(path), s->st_ino, s->st_size, s->st_ctim.tv_sec, s->st_ctim.tv_nsec, 0};
}
static void bring(const char *path, const struct stat *s) {
    static char b[PART]; for (int i = 0; i < seen_n; i++) if (!strcmp(before[i].path, path)) { struct seen *x = &before[i]; x->still = 1; if (x->ino == s->st_ino && x->size == s->st_size && x->sec == s->st_ctim.tv_sec && x->nsec == s->st_ctim.tv_nsec) return; break; }
    if (s->st_size > ONE || total + s->st_size > ALL || counted >= FILES) { cut = 1; return; }
    const int f = open(path, O_RDONLY | O_NOFOLLOW); if (f < 0) return;
    total += s->st_size; counted++; const u32 n = strlen(path) + 1; long left = s->st_size; head('M', n + left); put(path, n);
    while (left > 0) { ssize_t k = read(f, b, left < (long)sizeof b ? left : (long)sizeof b); if (k <= 0) { memset(b, 0, sizeof b); k = left < (long)sizeof b ? left : (long)sizeof b; } put(b, k); left -= k; }
    close(f);
}
static int allowed(const char *p) {
    if (strncmp(p, "/work/", 6) && strncmp(p, "/folder/", 8)) return 0;
    for (const char *q = p; (q = strchr(q, '/')); q++) if (!q[1] || q[1] == '/' || (q[1] == '.' && (!q[2] || q[2] == '/' || (q[2] == '.' && (!q[3] || q[3] == '/'))))) return 0;
    return 1;
}
static int make_file(char *path, int kept) {  // nobody else is there yet, and the folders are new
    if (!allowed(path)) { say("not a path:", path); return -1; }
    char *q = strchr(path + 1, '/'); if (kept) { *q = 0; chown(path, 0, 0); *q = '/'; }
    while ((q = strchr(q + 1, '/'))) { *q = 0; if (!mkdir(path, 0755) && !kept) chown(path, USER, USER); *q = '/'; }
    const int f = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | CLOEXEC, 0644); if (f >= 0 && !kept) syscall(__NR_fchown, f, USER, USER);
    return f;
}

// ---- a run
static int pid, late, in = -1, out = -1, err = -1, screen = -1, child, status; static long long from_ms, until_ms, gone_ms; static struct queue keys; static int no_more_keys;
static void run(char *body) {
    long v[7] = {0}; char *at = body, *text = strchr(body, '\n'); if (!text || pid) return;
    *text++ = 0; for (int i = 0; i < 7; i++) { v[i] = strtol(at, &at, 10); } const int rows = v[3], columns = v[4], root = v[5];
    struct timespec t = {v[2] / 1000, v[2] % 1000 * 1000000}; if (v[2] > 0) clock_settime(CLOCK_REALTIME, &t);
    close_net(); open_net(at, v[6]);
    seen_n = 0; cut = 0; walk("/work", remember, 0); walk("/folder", remember, 0);
    mkdir("/sys/fs/cgroup/run", 0755); char b[64]; if (v[1] > 0) { snprintf(b, sizeof b, "%ld", v[1] << 20); write_to("/sys/fs/cgroup/run/memory.max", b); write_to("/sys/fs/cgroup/run/memory.oom.group", "1"); } if (!root) write_to("/sys/fs/cgroup/run/pids.max", "256");
    int i[2] = {-1, -1}, o[2] = {-1, -1}, e[2] = {-1, -1}, tty = -1; const struct winsize w = {rows, columns, 0, 0};
    if (rows > 0) { const int zero = 0; screen = open("/dev/ptmx", O_RDWR | O_NONBLOCK | CLOEXEC); ioctl(screen, TIOCSPTLCK, &zero); ioctl(screen, TIOCSWINSZ, &w); tty = ioctl(screen, TIOCGPTPEER, O_RDWR); }
    else { pipe2(i, CLOEXEC); pipe2(o, CLOEXEC); pipe2(e, CLOEXEC); }
    late = 0; from_ms = now_ms(); until_ms = from_ms + v[0] * 1000; gone_ms = 0; no_more_keys = 0;
    if (!(pid = fork())) {
        write_to("/sys/fs/cgroup/run/cgroup.procs", "0"); setsid(); unshare(0x08000000 /* System V's shared things */); unsigned long none = ~0ul; syscall(__NR_rt_sigprocmask, SIG_UNBLOCK, &none, 0, 8);
        if (tty >= 0) { ioctl(tty, TIOCSCTTY, 0); syscall(__NR_fchown, tty, USER, USER); dup2(tty, 0); dup2(tty, 1); dup2(tty, 2); if (tty > 2) close(tty); } else { dup2(i[0], 0); dup2(o[1], 1); dup2(e[1], 2); }
        const struct rlimit no_core = {0, 0}, files = {1024, 4096}; setrlimit(RLIMIT_CORE, &no_core); setrlimit(RLIMIT_NOFILE, &files);
        if (!root) { const int none_ = 0; if (syscall(__NR_setgroups, 0, &none_) || syscall(__NR_setgid, USER) || syscall(__NR_setuid, USER) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(126); }
        chdir(root ? "/" : "/work"); char *const run_it[] = {"/bin/sh", "-c", text, 0};
        char *const env[] = {root ? "HOME=/root" : "HOME=/home/user", root ? "USER=root" : "USER=user", "PATH=/home/user/.local/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin", "LANG=C.UTF-8", rows > 0 ? "TERM=xterm-256color" : "TERM=dumb", "PYTHONDONTWRITEBYTECODE=1", "PYTHONUNBUFFERED=1", "MPLBACKEND=Agg", "MPLCONFIGDIR=/tmp/mpl", 0};
        execve("/bin/sh", run_it, env); _exit(127);
    }
    if (tty >= 0) { close(tty); in = out = screen; } else { close(i[0]); close(o[1]); close(e[1]); in = i[1]; out = o[0]; err = e[0]; const int fd[] = {in, out, err}; for (int k = 0; k < 3; k++) syscall(__NR_fcntl, fd[k], F_SETFL, O_NONBLOCK); }
    child = 1;
}
static void kill_all(void) { write_to("/sys/fs/cgroup/run/cgroup.kill", "1"); }
static void hear(int *fd, char kind) {  // some of its output
    static char b[PART]; const ssize_t n = read(*fd, b, sizeof b);
    if (n > 0) frame(kind, b, n); else if (!n || errno != EAGAIN) { if (*fd != screen) close(*fd); *fd = -1; }
}
static void reap(void) { int s, p; while ((p = waitpid(-1, &s, WNOHANG)) > 0) if (p == pid) { child = 0; status = s; gone_ms = now_ms(); } }
static void finish(void) {
    const long long ran = gone_ms - from_ms; kill_all(); while (number_in("/sys/fs/cgroup/run/cgroup.events", "populated")) { reap(); msleep(1); } reap();
    for (int k = 0; k < 2; k++) { int *f = k ? &err : &out; for (long n = 0; *f >= 0 && n < 64; n++) { struct pollfd p = {*f, POLLIN, 0}; if (poll(&p, 1, 0) <= 0) break; hear(f, k ? 'E' : 'O'); } }
    const int starved = number_in("/sys/fs/cgroup/run/memory.events", "oom_kill") > 0; close_net();
    total = counted = 0; walk("/work", bring, 0); walk("/folder", bring, 0); for (int i = 0; i < seen_n; i++) { if (!before[i].still) frame('G', before[i].path, strlen(before[i].path)); free(before[i].path); }
    seen_n = 0; const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    if (screen >= 0) close(screen); else { if (in >= 0) close(in); if (out >= 0) close(out); if (err >= 0) close(err); }
    in = out = err = screen = -1; drop(&keys); pid = 0; rmdir("/sys/fs/cgroup/run"); anew();
    char b[96]; frame('D', b, snprintf(b, sizeof b, "%d %d %d %d %lld", code, late, cut, starved, ran));
}

// ---- what comes from the host
static struct { u8 h[5]; int have; u32 left, size; char *body, *path; int file, known; } come;
static void arrived(char kind, char *b, u32 n) {  // b has a zero after its end
    u32 id = 0; if (n >= 4) memcpy(&id, b, 4);
    struct connection *c = strchr("YBXZW", kind) && n >= 4 ? with(id) : 0;
    if (kind == 'R') run(b);
    else if (kind == 'I') { if (pid && in >= 0 && !no_more_keys) push(&keys, b, n); }
    else if (kind == 'C') { if (screen >= 0) push(&keys, "\4", 1); else no_more_keys = 1; }
    else if (kind == 'N' && n <= 256) { struct { int bits, size; char b[256]; } x = {n * 8, n, {0}}; memcpy(x.b, b, n); const int f = open("/dev/urandom", O_RDWR); if (ioctl(f, 0x40085203 /* RNDADDENTROPY */, &x) || ioctl(f, 0x5207 /* RNDRESEEDCRNG */, 0)) say("no new chance", ""); close(f); frame('H', "1", 1); }
    else if (kind == 'K') { if (pid) kill_all(); }
    else if (kind == 'T') { char *e; const int r = strtol(b, &e, 10); const struct winsize w = {r, strtol(e, 0, 10), 0, 0}; if (screen >= 0) ioctl(screen, TIOCSWINSZ, &w); }
    else if (!c) return;
    else if (kind == 'Y') { if (n > 4 && b[4]) c->open = 2; else part_from(c, 1); }
    else if (kind == 'B') push(&c->out, b + 4, n - 4);
    else if (kind == 'X') { if (!c->closing) c->closing = 1; }
    else if (kind == 'Z') { c->closing = 2; }
    else if (kind == 'W' && n >= 8) { u32 k; memcpy(&k, b + 4, 4); sent[c - line] -= k; }
}
static void host(void) {
    static char b[65536]; const ssize_t n = read(port, b, sizeof b); if (n <= 0) { if (++lost > 1) msleep(10); return; } lost = 0;
    for (ssize_t at = 0; at < n;) {
        if (come.have < 5) {
            come.h[come.have++] = b[at++]; if (come.have < 5) continue;
            come.left = come.size = come.h[1] | come.h[2] << 8 | come.h[3] << 16 | (u32)come.h[4] << 24; come.known = 0; come.file = -1; const int file = come.h[0] == 'F' || come.h[0] == 'f';
            if (come.size > (u32)(file ? ONE + 4096 : 4 << 20)) halt("a frame that is too long");
            if (!file && !(come.body = malloc(come.size + 1))) halt("memory");
            if (file && !come.path) come.path = malloc(4097);
        }
        const u32 k = come.left < (u32)(n - at) ? come.left : (u32)(n - at);
        if (come.h[0] == 'F' || come.h[0] == 'f') {
            u32 i = 0; while (i < k && come.known >= 0) { const char x = b[at + i++]; if (come.known < 4096) come.path[come.known++] = x; if (!x) { come.known = -1; if (!pid) come.file = make_file(come.path, come.h[0] == 'f'); } }
            if (come.file >= 0 && i < k) { if (come.size - come.left + i == strlen(come.path) + 1 && k - i > 1 && ((b[at + i] == '#' && b[at + i + 1] == '!') || (b[at + i] == 0x7f && b[at + i + 1] == 'E'))) syscall(__NR_fchmod, come.file, 0755); if (write(come.file, b + at + i, k - i) != (ssize_t)(k - i)) say("no room for", come.path); }
        } else memcpy(come.body + come.size - come.left, b + at, k);
        at += k; come.left -= k; if (come.left) continue;
        come.have = 0; if (come.h[0] == 'F' || come.h[0] == 'f') { if (come.file >= 0) close(come.file); } else { come.body[come.size] = 0; arrived(come.h[0], come.body, come.size); free(come.body); }
    }
}

int main(void) {
    begin(); find_port(); network(); unsigned long sigs = 1ul << (SIGCHLD - 1) | 1ul << (13 - 1); syscall(__NR_rt_sigprocmask, SIG_BLOCK, &sigs, 0, 8); sigs = 1ul << (SIGCHLD - 1); const int ended = syscall(__NR_signalfd4, -1, &sigs, 8, NONBLOCK | CLOEXEC);
    frame('H', "1", 1);
    for (;;) {
        struct pollfd p[8 + 32 + CONNECTIONS]; int n = 0; const int doors_now = doors;
        p[n++] = (struct pollfd){port, POLLIN, 0}; p[n++] = (struct pollfd){ended, POLLIN, 0}; p[n++] = (struct pollfd){out, POLLIN, 0}; p[n++] = (struct pollfd){err, POLLIN, 0}; p[n++] = (struct pollfd){EMPTY(keys) ? -1 : in, POLLOUT, 0}; p[n++] = (struct pollfd){dns, POLLIN, 0};
        for (int i = 0; i < doors; i++) p[n++] = (struct pollfd){door[i], POLLIN, 0};
        const int lines = n; for (int i = 0; i < CONNECTIONS; i++) { const struct connection *c = &line[i]; p[n++] = (struct pollfd){c->open == 2 ? c->fd : -1, (c->ended || sent[i] >= WINDOW ? 0 : POLLIN) | (EMPTY(c->out) && c->closing != 1 && c->closing != 2 ? 0 : POLLOUT), 0}; }
        // What the command has left behind may keep its output open: a fifth of a second for the rest, then it is over.
        const long long now = now_ms(); int wait = -1; if (pid) { const long long t = child ? until_ms : gone_ms + 200; wait = t > now ? (int)(t - now) : 0; }
        poll(p, n, wait);
        if (p[1].revents) { char b[128]; while (read(ended, b, sizeof b) > 0) {} reap(); }
        if (pid && p[2].revents && out >= 0) hear(&out, 'O');
        if (pid && p[3].revents && err >= 0) hear(&err, 'E');
        if (p[5].revents && dns >= 0) answer_name();
        for (int i = 0; i < doors_now; i++) if (p[6 + i].revents) come_in(door[i]);
        for (int i = 0; i < CONNECTIONS; i++) if (line[i].open == 2 && p[lines + i].fd == line[i].fd) move(&line[i], p[lines + i].revents);
        if (p[0].revents) host();
        if (pid && in >= 0) { if (drain(&keys, in) < 0 || (no_more_keys && EMPTY(keys))) { if (in != screen) close(in); in = -1; drop(&keys); } }
        if (pid && child && now_ms() >= until_ms) { late = 1; kill_all(); until_ms = now_ms() + 1000; }
        if (pid && !child && ((out < 0 && err < 0) || now_ms() >= gone_ms + 200)) finish();
    }
}
