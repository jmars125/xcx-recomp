#version 450
// The strokes runtime/vk_lines.c draws into the game's picture: a vertex in pixels of it (runtime/target_arcs.h
// TargetArcVertex), its distance from the stroke's middle line and half the stroke's width, for line_frag.frag.
layout(location = 0) in vec2 at;
layout(location = 1) in vec2 stroke;
layout(location = 2) in vec4 color;
layout(location = 0) noperspective out vec2 s;
layout(location = 1) noperspective out vec4 c;
layout(push_constant) uniform P { vec2 px; } pc;   // 2 over the picture's size

void main() {
    gl_Position = vec4(at * pc.px - 1.0, 0.0, 1.0);
    s = stroke;
    c = color;
}
