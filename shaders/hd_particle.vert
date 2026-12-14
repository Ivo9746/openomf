#version 330 core

// HD renderer particle pass: one instance per particle (video_particle.h), in 320x200 units.
layout (location = 0) in vec4 in_place;   // centre x, y; long axis x, y (half length and direction)
layout (location = 1) in float in_size;   // half width
layout (location = 2) in vec4 in_color;   // premultiplied; alpha 0 adds light
layout (location = 3) in vec2 in_shape;   // shape, variant

uniform mat4 projection;

out vec2 local;            // -1..1 across the quad: x along the long axis, y across it
flat out vec4 color;
flat out vec3 shape;       // shape, variant, how much longer than wide the quad is

const vec2 corners[4] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 1.0), vec2(1.0, 1.0));

void main() {
    float size = max(in_size, 0.05);
    float axis_len = length(in_place.zw);
    vec2 along = axis_len > 0.0001 ? in_place.zw / axis_len : vec2(1.0, 0.0);
    vec2 across = vec2(-along.y, along.x);
    // Streaks are capsules: the line plus round ends; other shapes fill their quad
    float half_len = in_shape.x == 1.0 ? axis_len + size : max(axis_len, size);

    vec2 corner = corners[gl_VertexID];
    vec2 pos = in_place.xy + along * corner.x * half_len + across * corner.y * size;
    local = corner;
    color = in_color;
    shape = vec3(in_shape, half_len / size);
    gl_Position = projection * vec4(pos, 0.0, 1.0);
}
