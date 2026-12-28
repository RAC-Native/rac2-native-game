// (testing) RAC2_MEM_STATS=<vsyncs>: every so many vsyncs what the process holds, and what of it the port's caches do ("[mem] ...").
// Each thread tells the sizes of its own caches at its vsync; the game's thread prints them, a vsync or more later.
// RAC2_MEM_TRIM=1 too: before each print the C library gives its free memory back to the system (glibc), so that what is left is in use.
#ifndef RAC2_RUNTIME_MEM_STATS_H
#define RAC2_RUNTIME_MEM_STATS_H

#include <cstddef>
#include <cstdint>

namespace rac2 {

// the vsyncs between two prints; 0: off
uint64_t mem_stats_every();
inline bool mem_stats_on() { return mem_stats_every() != 0; }
// one thread's turn to tell: true once every mem_stats_every() calls (`calls` the thread's own count, a call a vsync)
inline bool mem_stats_due(uint64_t& calls) { return mem_stats_on() && ++calls % mem_stats_every() == 0; }
// `what` (a literal) holds `n` things of `bytes` in all
void mem_stats_tell(const char* what, std::size_t n, std::size_t bytes);
// a part of another line's, told apart: not in the sum
void mem_stats_part(const char* what, std::size_t n, std::size_t bytes);
// `tell` called on the game's thread before each print: the caches that thread owns
void mem_stats_caches(void (*tell)());
// (the game's thread, a vsync) the print, when due
void mem_stats_vsync(uint64_t vsync);

// a vector's storage
template <class V>
std::size_t mem_of(const V& v) {
    return v.capacity() * sizeof(typename V::value_type);
}
// a map's nodes, about (a node: the pair, a link, a hash; its place in the table)
template <class M>
std::size_t mem_of_nodes(const M& m) {
    return m.size() * (sizeof(typename M::value_type) + 32);
}

}  // namespace rac2

#endif
