// tools/ps5/title/ps5_emutls.c: the threads' own variables (thread_local) on the console, where the compiler asks for them by
// __emutls_get_address. In the place of the payload SDK's, which gives a thread's memory back at its end before the destructors of
// what is in it have run (both are destructors of a pthread key, run in the keys' order, and this memory's key is the older): a
// thread that had a thread_local with a destructor stopped the program when it ended (rac3's display thread, at the game's exit).
// Here the memory is given back two rounds later (POSIX: PTHREAD_DESTRUCTOR_ITERATIONS, 4 at least).
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef RAC_EMUTLS_ROUNDS
#define RAC_EMUTLS_ROUNDS 2
#endif

struct Control {  // (the compiler's, one a variable)
    size_t size, align;
    union {
        uintptr_t index;  // from 1; 0 not given yet
        void *pointer;
    } object;
    const void *value;  // what it holds at first, NULL zeros
};
struct Block {
    size_t rounds, room;
    void *at[];  // by index - 1; the memory's own start is the pointer before each
};

static pthread_key_t g_key;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static uintptr_t g_count;

static void ended(void *p)
{
    struct Block *const b = p;
    if (b->rounds > 0) {
        --b->rounds;
        pthread_setspecific(g_key, b);
        return;
    }
    for (size_t i = 0; i < b->room; ++i)
        if (b->at[i] != NULL) free(((void **)b->at[i])[-1]);
    free(b);
}
static void start(void)
{
    if (pthread_key_create(&g_key, ended) != 0) abort();
}

void *__emutls_get_address(struct Control *c)
{
    uintptr_t index = __atomic_load_n(&c->object.index, __ATOMIC_ACQUIRE);
    if (index == 0) {
        pthread_once(&g_once, start);
        pthread_mutex_lock(&g_lock);
        index = c->object.index;
        if (index == 0) __atomic_store_n(&c->object.index, index = ++g_count, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&g_lock);
    }
    struct Block *b = pthread_getspecific(g_key);
    if (b == NULL || b->room < index) {
        const size_t had = b != NULL ? b->room : 0, room = (index + 31) & ~(size_t)15;
        struct Block *const more = realloc(b, sizeof *b + room * sizeof b->at[0]);
        if (more == NULL) abort();
        if (b == NULL) more->rounds = RAC_EMUTLS_ROUNDS;
        memset(more->at + had, 0, (room - had) * sizeof more->at[0]);
        more->room = room;
        b = more;
        if (pthread_setspecific(g_key, b) != 0) abort();
    }
    void *v = b->at[index - 1];
    if (v == NULL) {
        const size_t align = c->align < sizeof(void *) ? sizeof(void *) : c->align;
        char *const own = malloc(c->size + align - 1 + sizeof(void *));
        if (own == NULL) abort();
        v = (void *)(((uintptr_t)own + sizeof(void *) + align - 1) & ~(uintptr_t)(align - 1));
        ((void **)v)[-1] = own;
        if (c->value != NULL) memcpy(v, c->value, c->size);
        else memset(v, 0, c->size);
        b->at[index - 1] = v;
    }
    return v;
}
