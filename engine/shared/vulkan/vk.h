#pragma once
#ifndef ENGINE_SHARED_VULKAN_VK_H
#define ENGINE_SHARED_VULKAN_VK_H

#include <stdbool.h>
#include <stdint.h>
#include "types/scene.h"

// Offscreen Vulkan renderer. Every call must come from the UI thread.
typedef struct VkView VkView;

// Uploads the scene's models to the GPU; scene may be freed afterwards.
// NULL when Vulkan is not available (no loader, no driver or no suitable GPU).
VkView *vkview_create(const Scene *scene);
void    vkview_destroy(VkView *v);

// Adds a camera, lights and instances if this is the view with view_id; false otherwise.
bool vkview_apply(VkView *v, uint64_t view_id, const Scene *additions);

// Moves, animates or removes the instance with this id, if the view has it.
void vkview_instance(VkView *v, uint64_t id, int32_t op, const float *position, int32_t animation);

// Moves this view's camera if it is the camera with this id.
void vkview_set_camera(VkView *v, uint64_t id, const SceneCamera *camera);

// Renders one frame and writes it as premultiplied BGRA (Cairo ARGB32 / D2D BGRA) into dst.
// clear is the background as 0xRRGGBBAA; 0 leaves it transparent.
bool vkview_render(VkView *v, int width, int height, double seconds, uint32_t clear, uint8_t *dst, int stride);

#endif
