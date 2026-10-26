// A sampling profiler for one thread (see sample_prof.cpp): RAC2_SAMPLE_PROF=<file>, RAC2_SAMPLE_THREAD=<name>,
// RAC2_SAMPLE_FROM=<vsync>.
#pragma once

namespace rac2::prof {

// (prof::thread_name's) a thread named: sampled when it is the one asked for
void sample_thread_named(const char* name);

}  // namespace rac2::prof
