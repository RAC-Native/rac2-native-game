// tools/ps5/title/gaps.c: C library functions a PS5 title's modules do not give, for link.sh, as a system without them answers.
// getresuid, getresgid: no module has them (SDL asks). The rac2_gap_ ones: in libkernel_sys alone, which a title does not load
// (libc++'s std::filesystem, SDL's processes and the Vulkan driver's tools name them); link.sh binds the C library's names to them.
#include <errno.h>
#include <sys/types.h>
#include <unistd.h>

static int not_there(void) {
    errno = ENOSYS;
    return -1;
}
int getresuid(uid_t* r, uid_t* e, uid_t* s) { return (void)r, (void)e, (void)s, not_there(); }
int getresgid(gid_t* r, gid_t* e, gid_t* s) { return (void)r, (void)e, (void)s, not_there(); }

int rac2_gap_link(const char* a, const char* b) { return (void)a, (void)b, not_there(); }
int rac2_gap_symlink(const char* a, const char* b) { return (void)a, (void)b, not_there(); }
ssize_t rac2_gap_readlink(const char* p, char* b, size_t n) {
    (void)p, (void)b, (void)n;
    errno = EINVAL;  // (not a symbolic link)
    return -1;
}
long rac2_gap_pathconf(const char* p, int name) {
    (void)p;
    if (name == _PC_PATH_MAX) return 1024;
    return not_there();
}
int rac2_gap_isatty(int fd) { return (void)fd, 0; }
pid_t rac2_gap_fork(void) { return not_there(); }  // (a title starts no process)
pid_t rac2_gap_vfork(void) { return not_there(); }
pid_t rac2_gap_setsid(void) { return not_there(); }
int rac2_gap_mkstemp(char* t) { return (void)t, not_there(); }

// What __builtin_cpu_supports reads, compiler-rt's, which the SDK has not: the PS5's CPU (Zen 2) by GCC's feature numbers
// (cmov, mmx, popcnt, sse to sse4.2, avx, avx2, sse4a, fma, bmi, bmi2, aes, pclmul); the vendor and the model are not asked for.
#define BIT(n) (1u << (n))
__attribute__((visibility("hidden"))) struct {
    unsigned vendor, type, subtype, features[1];
} __cpu_model = {2, 0, 0, {0x7ffu | BIT(11) | BIT(14) | BIT(16) | BIT(17) | BIT(18) | BIT(19)}};
__attribute__((visibility("hidden"))) unsigned __cpu_features2[3];
__attribute__((visibility("hidden"))) int __cpu_indicator_init(void) { return 0; }
