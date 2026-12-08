#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_joints;
layout(location = 4) in vec4 in_weights;

// Joint 0 is identity: static geometry is already in world space.
layout(set = 0, binding = 0) readonly buffer Joints {
    mat4 joints[];
};

layout(push_constant) uniform Push {
    mat4 view_proj;
    vec4 color;
} pc;

layout(location = 0) out vec3 world_pos;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec2 uv;

void main() {
    float total = in_weights.x + in_weights.y + in_weights.z + in_weights.w;
    mat4 skin = joints[0];
    if (total > 1e-6) {
        skin = (in_weights.x * joints[int(in_joints.x)] +
                in_weights.y * joints[int(in_joints.y)] +
                in_weights.z * joints[int(in_joints.z)] +
                in_weights.w * joints[int(in_joints.w)]) / total;
    }
    vec4 world = skin * vec4(in_position, 1.0);
    world_pos = world.xyz;
    normal = mat3(skin) * in_normal;
    uv = in_uv;
    gl_Position = pc.view_proj * world;
}
