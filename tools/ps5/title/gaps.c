// tools/ps5/title/gaps.c: C library functions a PS5 title's modules do not give, for link.sh, as a system without them answers.
// getresuid, getresgid: no module has them (SDL asks). The rac2_gap_ ones: in libkernel_sys alone, which a title does not load
// (libc++'s std::filesystem names them, and SDL's processes); link.sh binds the C library's names to them.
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
pid_t rac2_gap_vfork(void) { return not_there(); }  // (a title starts no process)
pid_t rac2_gap_setsid(void) { return not_there(); }
