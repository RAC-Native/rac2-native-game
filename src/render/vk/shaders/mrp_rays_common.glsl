// The sun's rays on the MRP's 3D (docs/mrp-sun.md): the four passes' numbers (rac/look/rays.h RaysPass, vk_look.cpp's RaysPush); the
// passes themselves are the engine's bodies (rac/look/glsl.h)
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uDepth;
layout(set = 0, binding = 1) uniform sampler2D uImage;  // the 3D's colour, the mask, the blur, the split by turns
layout(push_constant) uniform Rays {
    vec4 uSunAt;   // the sun's place (0 .. 1 of the 3D), the picture's width over its height, 1
    vec4 uTintIn;  // its tint, the sky's depth at most
    vec4 uParam;   // the blur's
    vec4 uB;       // the picture's width over its height, the open sky's glare (RaysShape)
    vec4 uMore;    // the 3D's share of the target (x, y), the taps, unused
    vec4 uAddIn;   // the add's gain and most
};
#define uSun uSunAt.xy
