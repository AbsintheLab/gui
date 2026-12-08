#version 450

layout(location = 0) in vec3 world_pos;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;

layout(set = 0, binding = 1) uniform SceneData {
    vec4 lights[4]; // xyz position, w strength (1 = intensity 100)
    vec4 eye;       // xyz camera position
    vec4 ambient;   // rgb ambient, a light count
} scene;

layout(set = 1, binding = 0) uniform sampler2D base_texture;

layout(push_constant) uniform Push {
    mat4 view_proj;
    vec4 color;
} pc;

layout(location = 0) out vec4 out_color;

void main() {
    vec4 base = pc.color * texture(base_texture, uv);
    vec3 n = normalize(normal);
    // Light both sides: flip normals that face away from the camera.
    if (dot(n, scene.eye.xyz - world_pos) < 0.0) {
        n = -n;
    }
    vec3 light = scene.ambient.rgb;
    int count = int(scene.ambient.a);
    for (int i = 0; i < count; i++) {
        vec3 l = normalize(scene.lights[i].xyz - world_pos);
        light += max(dot(n, l), 0.0) * scene.lights[i].w;
    }
    vec3 c = clamp(base.rgb * light, 0.0, 1.0);
    out_color = vec4(pow(c, vec3(1.0 / 2.2)), 1.0);
}
