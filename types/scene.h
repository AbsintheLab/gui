#pragma once
#ifndef TYPES_SCENE_H
#define TYPES_SCENE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Vertex: position(3) normal(3) uv(2) joints(4) weights(4). Joint 0 is always identity.
#define MODEL_VERTEX_FLOATS 16

enum {
    MODEL_PATH_TRANSLATION = 0,
    MODEL_PATH_ROTATION    = 1,
    MODEL_PATH_SCALE       = 2,
};

enum {
    MODEL_INTERP_LINEAR      = 0,
    MODEL_INTERP_STEP        = 1,
    MODEL_INTERP_CUBICSPLINE = 2,
};

// Nodes are stored parents first, so one pass computes every world matrix.
typedef struct {
    int32_t parent; // -1 = root
    bool    has_matrix;
    float   matrix[16];
    float   translation[3];
    float   rotation[4]; // x y z w
    float   scale[3];
} ModelNode;

typedef struct {
    int32_t  node;
    uint32_t path;
    uint32_t interpolation;
    uint32_t key_count;
    float   *times;
    float   *values; // cubic spline keys hold in-tangent, value, out-tangent
} ModelChannel;

typedef struct {
    float         duration;
    ModelChannel *channels;
    uint32_t      channel_count;
} ModelAnimation;

typedef struct {
    uint32_t first_index;
    uint32_t index_count;
    float    color[4];
    int32_t  texture; // -1 = none
} ModelDraw;

typedef struct {
    uint32_t width;
    uint32_t height;
    uint8_t *rgba; // straight alpha, sRGB
} ModelTexture;

typedef struct {
    float        *vertices;
    uint32_t      vertex_count;
    uint32_t     *indices;
    uint32_t      index_count;
    ModelDraw    *draws;
    uint32_t      draw_count;
    ModelTexture *textures;
    uint32_t      texture_count;
    float        *joints;       // rest pose, column-major 4x4 per joint
    uint32_t      joint_count;
    int32_t      *joint_nodes;  // node driving each joint, -1 = identity
    float        *inverse_bind; // 4x4 per joint: joint matrix = world(node) * inverse_bind
    ModelNode    *nodes;
    uint32_t      node_count;
    ModelAnimation *animations;
    uint32_t      animation_count;
    float         bounds_min[3];
    float         bounds_max[3];
} ModelData;

typedef struct {
    float position[3];
    float intensity; // percent: 100 = normal
} SceneLight;

typedef struct {
    bool  has_position;
    bool  has_target;
    float position[3];
    float target[3];
    float fov; // degrees, 0 = default
} SceneCamera;

// One placed copy of a model. Copies of the same model share its GPU data.
typedef struct {
    uint64_t   id; // engine_instance finds the copy by it
    ModelData *model;
    float      position[3];
    int32_t    animation; // -1 = rest pose
} SceneInstance;

enum {
    INSTANCE_PLACE  = 0,
    INSTANCE_PLAY   = 1,
    INSTANCE_REMOVE = 2,
};

typedef struct {
    uint64_t       view_id;   // engine_view_apply finds the view by it
    SceneCamera    camera;
    uint64_t       camera_id; // 0 = no camera; otherwise engine_set_camera finds the view by it
    uintptr_t      on_frame;  // callback run after each frame of this view, 0 = none
    SceneLight    *lights;
    size_t         lights_len;
    SceneInstance *instances;
    size_t         instances_len;
} Scene;

#endif
