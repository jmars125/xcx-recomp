#version 450
// A stroke with a soft edge one pixel wide (runtime/vk_lines.c), blended over the game's picture. The window image holds
// display codes (R8G8B8A8_UNORM), and so do the colors.
layout(location = 0) noperspective in vec2 s;   // pixels from the stroke's middle line, half its width
layout(location = 1) noperspective in vec4 c;
layout(location = 0) out vec4 color;

void main() {
    float a = c.a * clamp(s.y + 0.5 - abs(s.x), 0.0, 1.0);
    if (a <= 0.0) discard;
    color = vec4(c.rgb, a);
}
