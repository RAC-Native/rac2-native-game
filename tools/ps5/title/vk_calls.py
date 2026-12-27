#!/usr/bin/env python3
"""The Vulkan functions a program calls by name, for a title: there is no Vulkan loader there, and the driver linked in gives
its functions by vk_icdGetInstanceProcAddr alone. vk_calls.py < names > calls.c: for each name a jump through a table, filled
with the instance's functions once vkCreateInstance made it (one instance and one device: the driver finds the device's
functions behind the instance's)."""
import re
import sys

names = sorted(set(sys.stdin.read().split()) - {"vkCreateInstance", "vkGetInstanceProcAddr"})
assert all(re.fullmatch(r"vk[A-Z]\w+", n) for n in names), names

print("""// made by tools/ps5/title/vk_calls.py
#include <stdio.h>
typedef void (*Fn)(void);
extern Fn vk_icdGetInstanceProcAddr(void* instance, const char* name);""")
print(f"__attribute__((visibility(\"hidden\"))) Fn rac2_vk_calls[{len(names) + 1}];")
print("static const char* const kNames[] = {" + ", ".join(f'"{n}"' for n in names) + ", 0};")
print("""#if defined(__aarch64__)  // (the computer that plays the console's part: rac-engine's tools/ps5/fake)
#define JUMP(at) " adrp x16, rac2_vk_calls+" #at "\\n ldr x16, [x16, :lo12:rac2_vk_calls+" #at "]\\n br x16\\n"
#else
#define JUMP(at) " jmp *rac2_vk_calls+" #at "(%rip)\\n"
#endif""")
print('__asm__(".text\\n"')
for i, n in enumerate(names):
    print(f'    ".globl {n}\\n.hidden {n}\\n.type {n},@function\\n{n}:\\n" JUMP({8 * i})')
print(");")
print("""static void none(void) { fprintf(stderr, "[vk] a function the driver does not have was called\\n"); __builtin_trap(); }
static void fill(void* instance) {
    for (int i = 0; kNames[i] != 0; ++i) {
        const Fn f = vk_icdGetInstanceProcAddr(instance, kNames[i]);
        if (f != 0) rac2_vk_calls[i] = f;
        else if (instance != 0) {
            fprintf(stderr, "[vk] the driver has no %s\\n", kNames[i]);
            rac2_vk_calls[i] = none;
        }
    }
}
__attribute__((constructor)) static void start(void) { fill(0); }
__attribute__((visibility("hidden"))) Fn vkGetInstanceProcAddr(void* instance, const char* name) { return vk_icdGetInstanceProcAddr(instance, name); }
__attribute__((visibility("hidden"))) int vkCreateInstance(const void* info, const void* allocator, void** instance) {
    int (*create)(const void*, const void*, void**) = (int (*)(const void*, const void*, void**))vk_icdGetInstanceProcAddr(0, "vkCreateInstance");
    const int r = create != 0 ? create(info, allocator, instance) : -3;  // (VK_ERROR_INITIALIZATION_FAILED)
    if (r == 0) fill(*instance);
    return r;
}""")
