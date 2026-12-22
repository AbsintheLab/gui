#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engine/shared/vulkan/vk.h"
#include "engine/shared/vulkan/shaders/model_vert.h"
#include "engine/shared/vulkan/shaders/model_frag.h"

#ifdef _WIN32
#define VK_LIBRARY "vulkan-1.dll"
#define lib_open(name) ((void *)LoadLibraryA(name))
#define lib_sym(lib, name) ((void *)GetProcAddress((HMODULE)(lib), name))
#define lib_close(lib) FreeLibrary((HMODULE)(lib))
#elif defined(__APPLE__)
#include <dlfcn.h>
// Apple has no Vulkan of its own: MoltenVK runs it on Metal, from the app's bundle on iOS or
// from the Vulkan SDK's loader on macOS.
#define VK_LIBRARY "@executable_path/Frameworks/MoltenVK.framework/MoltenVK"
#define VK_LIBRARY_FALLBACKS "@executable_path/Frameworks/libMoltenVK.dylib", "libvulkan.1.dylib", "libMoltenVK.dylib"
#define lib_open(name) dlopen(name, RTLD_NOW | RTLD_LOCAL)
#define lib_sym(lib, name) dlsym(lib, name)
#define lib_close(lib) dlclose(lib)
#else
#include <dlfcn.h>
#ifdef __ANDROID__
#define VK_LIBRARY "libvulkan.so"
#else
#define VK_LIBRARY "libvulkan.so.1"
#endif
#define lib_open(name) dlopen(name, RTLD_NOW | RTLD_LOCAL)
#define lib_sym(lib, name) dlsym(lib, name)
#define lib_close(lib) dlclose(lib)
#endif

#ifdef __ANDROID__
#define VK_COLOR_FORMAT   VK_FORMAT_R8G8B8A8_UNORM // what a Bitmap holds
#else
#define VK_COLOR_FORMAT   VK_FORMAT_B8G8R8A8_UNORM
#endif
#define VK_TEXTURE_FORMAT VK_FORMAT_R8G8B8A8_SRGB
#define VK_MAX_LIGHTS     4
#define VK_DEFAULT_FOV    45.0f
#define VK_AMBIENT        0.25f
#define VK_DIFFUSE        0.85f

#define VK_INSTANCE_FUNCS(X)                     \
    X(vkDestroyInstance)                         \
    X(vkEnumeratePhysicalDevices)                \
    X(vkGetPhysicalDeviceProperties)             \
    X(vkGetPhysicalDeviceQueueFamilyProperties)  \
    X(vkGetPhysicalDeviceMemoryProperties)       \
    X(vkGetPhysicalDeviceFormatProperties)       \
    X(vkCreateDevice)                            \
    X(vkEnumerateDeviceExtensionProperties)      \
    X(vkGetDeviceProcAddr)

#define VK_DEVICE_FUNCS(X)              \
    X(vkDestroyDevice)                  \
    X(vkGetDeviceQueue)                 \
    X(vkDeviceWaitIdle)                 \
    X(vkCreateCommandPool)              \
    X(vkDestroyCommandPool)             \
    X(vkAllocateCommandBuffers)         \
    X(vkFreeCommandBuffers)             \
    X(vkCreateImage)                    \
    X(vkDestroyImage)                   \
    X(vkGetImageMemoryRequirements)     \
    X(vkBindImageMemory)                \
    X(vkCreateImageView)                \
    X(vkDestroyImageView)               \
    X(vkCreateBuffer)                   \
    X(vkDestroyBuffer)                  \
    X(vkGetBufferMemoryRequirements)    \
    X(vkBindBufferMemory)               \
    X(vkAllocateMemory)                 \
    X(vkFreeMemory)                     \
    X(vkMapMemory)                      \
    X(vkUnmapMemory)                    \
    X(vkInvalidateMappedMemoryRanges)   \
    X(vkCreateRenderPass)               \
    X(vkDestroyRenderPass)              \
    X(vkCreateFramebuffer)              \
    X(vkDestroyFramebuffer)             \
    X(vkCreateShaderModule)             \
    X(vkDestroyShaderModule)            \
    X(vkCreateDescriptorSetLayout)      \
    X(vkDestroyDescriptorSetLayout)     \
    X(vkCreateDescriptorPool)           \
    X(vkDestroyDescriptorPool)          \
    X(vkAllocateDescriptorSets)         \
    X(vkUpdateDescriptorSets)           \
    X(vkCreateSampler)                  \
    X(vkDestroySampler)                 \
    X(vkCreatePipelineLayout)           \
    X(vkDestroyPipelineLayout)          \
    X(vkCreateGraphicsPipelines)        \
    X(vkDestroyPipeline)                \
    X(vkCreateFence)                    \
    X(vkDestroyFence)                   \
    X(vkWaitForFences)                  \
    X(vkResetFences)                    \
    X(vkBeginCommandBuffer)             \
    X(vkEndCommandBuffer)               \
    X(vkCmdBeginRenderPass)             \
    X(vkCmdEndRenderPass)               \
    X(vkCmdBindPipeline)                \
    X(vkCmdBindDescriptorSets)          \
    X(vkCmdBindVertexBuffers)           \
    X(vkCmdBindIndexBuffer)             \
    X(vkCmdSetViewport)                 \
    X(vkCmdSetScissor)                  \
    X(vkCmdPushConstants)               \
    X(vkCmdDrawIndexed)                 \
    X(vkCmdPipelineBarrier)             \
    X(vkCmdCopyImageToBuffer)           \
    X(vkCmdCopyBufferToImage)           \
    X(vkQueueSubmit)

#define VK_DECLARE(name) static PFN_##name name;
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
static PFN_vkCreateInstance      vkCreateInstance;
VK_INSTANCE_FUNCS(VK_DECLARE)
VK_DEVICE_FUNCS(VK_DECLARE)
#undef VK_DECLARE

typedef struct {
    float view_proj[16];
    float color[4];
} PushData;

typedef struct {
    float lights[VK_MAX_LIGHTS][4];
    float eye[4];
    float ambient[4];
} SceneUniform;

typedef struct {
    int                   refs;
    void                 *lib;
    VkInstance            instance;
    VkPhysicalDevice      gpu;
    VkPhysicalDeviceMemoryProperties memory;
    VkDevice              device;
    VkQueue               queue;
    VkCommandPool         pool;
    VkFormat              depth_format;
    VkRenderPass          pass;
    VkDescriptorSetLayout model_layout;
    VkDescriptorSetLayout texture_layout;
    VkPipelineLayout      layout;
    VkPipeline            pipeline;
    VkSampler             sampler;
} VkContext;

typedef struct {
    VkBuffer       buffer;
    VkDeviceMemory memory;
    void          *mapped;
} Buf;

typedef struct {
    VkImage         image;
    VkDeviceMemory  memory;
    VkImageView     view;
    VkDescriptorSet set;
} Tex;

// GPU data of one model, shared by every instance of it in a view.
typedef struct {
    const ModelData *source; // identity only, never dereferenced after creation
    int              refs;   // instances using it
    Buf              vertices;
    Buf              indices;
    ModelDraw       *draws;
    uint32_t         draw_count;
    VkDescriptorPool pool; // texture sets
    Tex             *textures;
    uint32_t         texture_count;
    // Animation data: own copies, since the ModelData may be freed once the view is built.
    ModelNode       *nodes;
    uint32_t         node_count;
    int32_t         *joint_nodes;
    float           *inverse_bind;
    uint32_t         joint_count;
    ModelAnimation  *anims;
    uint32_t         anim_count;
    float            bounds_min[3]; // rest pose
    float            bounds_max[3];
} GpuModel;

// One placed copy of a model, with its own position, animation and joint matrices.
typedef struct {
    uint64_t         id;
    GpuModel        *model;
    float            position[3];
    int32_t          anim;
    double           anim_start;
    bool             pose_dirty;
    ModelNode       *pose;
    float           *world;
    Buf              joints;
    VkDescriptorPool pool;
    VkDescriptorSet  set;
} GpuInstance;

struct VkView {
    int              width;
    int              height;
    VkImage          image;
    VkDeviceMemory   image_memory;
    VkImageView      view;
    VkImage          depth;
    VkDeviceMemory   depth_memory;
    VkImageView      depth_view;
    VkFramebuffer    framebuffer;
    VkBuffer         readback;
    VkDeviceMemory   readback_memory;
    bool             readback_coherent;
    void            *mapped;
    VkCommandBuffer  cmd;
    VkFence          fence;

    uint64_t         view_id;
    VkDescriptorPool pool; // the white fallback texture
    Buf              scene;
    Tex              white;
    GpuModel       **models;
    uint32_t         models_len;
    uint32_t         models_cap;
    GpuInstance    **instances;
    uint32_t         instances_len;
    uint32_t         instances_cap;

    double           clock;
    uint64_t         camera_id;
    float            center[3];
    float            radius;
    float            eye[3];
    float            target[3];
    float            fov;
    SceneCamera      camera;
    bool             framed; // the defaults were centered on at least one instance
    uint32_t         user_lights;
    SceneUniform     uniform;
};

// One context for all views; it lives while at least one view exists.
static VkContext vk;
static bool      vk_failed;

// Math (column-major, like the shaders)

static void mat_mul(float *out, const float *a, const float *b) {
    float r[16];
    for (int c = 0; c < 4; c++) {
        for (int row = 0; row < 4; row++) {
            float v = 0;
            for (int k = 0; k < 4; k++) {
                v += a[k * 4 + row] * b[c * 4 + k];
            }
            r[c * 4 + row] = v;
        }
    }
    memcpy(out, r, sizeof(r));
}

static void vec_normalize(float *v) {
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0) {
        v[0] /= l;
        v[1] /= l;
        v[2] /= l;
    }
}

static void vec_cross(float *out, const float *a, const float *b) {
    float r[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
    memcpy(out, r, sizeof(r));
}

static float vec_dot(const float *a, const float *b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void look_at(float *m, const float *eye, const float *target) {
    float f[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
    vec_normalize(f);
    float up[3] = { 0, 1, 0 };
    if (fabsf(f[1]) > 0.999f) {
        up[1] = 0;
        up[2] = 1;
    }
    float s[3], u[3];
    vec_cross(s, f, up);
    vec_normalize(s);
    vec_cross(u, s, f);
    float r[16] = {
        s[0], u[0], -f[0], 0,
        s[1], u[1], -f[1], 0,
        s[2], u[2], -f[2], 0,
        -vec_dot(s, eye), -vec_dot(u, eye), vec_dot(f, eye), 1,
    };
    memcpy(m, r, sizeof(r));
}

// Vulkan clip space: y down, depth 0..1.
static void perspective(float *m, float fov_deg, float aspect, float near_plane, float far_plane) {
    float f = 1.0f / tanf(fov_deg * 3.14159265f / 360.0f);
    memset(m, 0, 16 * sizeof(float));
    m[0] = f / aspect;
    m[5] = -f;
    m[10] = far_plane / (near_plane - far_plane);
    m[11] = -1;
    m[14] = near_plane * far_plane / (near_plane - far_plane);
}

// Context

static void context_release(void) {
    if (vk.device) {
        vkDeviceWaitIdle(vk.device);
        if (vk.pipeline) vkDestroyPipeline(vk.device, vk.pipeline, NULL);
        if (vk.layout) vkDestroyPipelineLayout(vk.device, vk.layout, NULL);
        if (vk.model_layout) vkDestroyDescriptorSetLayout(vk.device, vk.model_layout, NULL);
        if (vk.texture_layout) vkDestroyDescriptorSetLayout(vk.device, vk.texture_layout, NULL);
        if (vk.sampler) vkDestroySampler(vk.device, vk.sampler, NULL);
        if (vk.pass) vkDestroyRenderPass(vk.device, vk.pass, NULL);
        if (vk.pool) vkDestroyCommandPool(vk.device, vk.pool, NULL);
        vkDestroyDevice(vk.device, NULL);
    }
    if (vk.instance) {
        vkDestroyInstance(vk.instance, NULL);
    }
    if (vk.lib) {
        lib_close(vk.lib);
    }
    memset(&vk, 0, sizeof(vk));
}

static bool load_instance_funcs(void) {
    bool ok = true;
#define VK_LOAD(name) ok = ok && (name = (PFN_##name)vkGetInstanceProcAddr(vk.instance, #name)) != NULL;
    VK_INSTANCE_FUNCS(VK_LOAD)
#undef VK_LOAD
    return ok;
}

static bool load_device_funcs(void) {
    bool ok = true;
#define VK_LOAD(name) ok = ok && (name = (PFN_##name)vkGetDeviceProcAddr(vk.device, #name)) != NULL;
    VK_DEVICE_FUNCS(VK_LOAD)
#undef VK_LOAD
    return ok;
}

static int gpu_rank(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   return 4;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 3;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    return 2;
    case VK_PHYSICAL_DEVICE_TYPE_CPU:            return 1;
    default:                                     return 0;
    }
}

static bool pick_gpu(uint32_t *queue_family) {
    uint32_t count = 0;
    if (vkEnumeratePhysicalDevices(vk.instance, &count, NULL) != VK_SUCCESS || count == 0) {
        return false;
    }
    VkPhysicalDevice *gpus = calloc(count, sizeof(*gpus));
    if (!gpus || vkEnumeratePhysicalDevices(vk.instance, &count, gpus) < 0) {
        free(gpus);
        return false;
    }

    int best = -1;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t families = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(gpus[i], &families, NULL);
        VkQueueFamilyProperties props[32];
        if (families > 32) {
            families = 32;
        }
        vkGetPhysicalDeviceQueueFamilyProperties(gpus[i], &families, props);
        for (uint32_t f = 0; f < families; f++) {
            if (!(props[f].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
                continue;
            }
            VkPhysicalDeviceProperties p;
            vkGetPhysicalDeviceProperties(gpus[i], &p);
            int rank = gpu_rank(p.deviceType);
            if (rank > best) {
                best = rank;
                vk.gpu = gpus[i];
                *queue_family = f;
            }
            break;
        }
    }
    free(gpus);
    return best >= 0;
}

static VkFormat pick_depth_format(void) {
    VkFormat candidates[] = { VK_FORMAT_D32_SFLOAT, VK_FORMAT_X8_D24_UNORM_PACK32, VK_FORMAT_D16_UNORM };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        VkFormatProperties p;
        vkGetPhysicalDeviceFormatProperties(vk.gpu, candidates[i], &p);
        if (p.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
            return candidates[i];
        }
    }
    return VK_FORMAT_D16_UNORM; // required by the spec
}

static bool create_render_pass(void) {
    VkAttachmentDescription attachments[2] = {
        {
            .format = VK_COLOR_FORMAT,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        },
        {
            .format = vk.depth_format,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        },
    };
    VkAttachmentReference color_ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference depth_ref = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription subpass = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color_ref,
        .pDepthStencilAttachment = &depth_ref,
    };
    VkSubpassDependency deps[2] = {
        {
            .srcSubpass = VK_SUBPASS_EXTERNAL,
            .dstSubpass = 0,
            .srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
            .srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        },
        {
            .srcSubpass = 0,
            .dstSubpass = VK_SUBPASS_EXTERNAL,
            .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
        },
    };
    VkRenderPassCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 2,
        .pAttachments = attachments,
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = 2,
        .pDependencies = deps,
    };
    return vkCreateRenderPass(vk.device, &info, NULL, &vk.pass) == VK_SUCCESS;
}

static bool create_layouts(void) {
    VkDescriptorSetLayoutBinding model_bindings[2] = {
        { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL },
    };
    VkDescriptorSetLayoutBinding texture_binding = {
        0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL,
    };
    VkDescriptorSetLayoutCreateInfo model_info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2,
        .pBindings = model_bindings,
    };
    VkDescriptorSetLayoutCreateInfo texture_info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1,
        .pBindings = &texture_binding,
    };
    if (vkCreateDescriptorSetLayout(vk.device, &model_info, NULL, &vk.model_layout) != VK_SUCCESS ||
        vkCreateDescriptorSetLayout(vk.device, &texture_info, NULL, &vk.texture_layout) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorSetLayout sets[2] = { vk.model_layout, vk.texture_layout };
    VkPushConstantRange push = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushData) };
    VkPipelineLayoutCreateInfo layout_info = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 2,
        .pSetLayouts = sets,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push,
    };
    if (vkCreatePipelineLayout(vk.device, &layout_info, NULL, &vk.layout) != VK_SUCCESS) {
        return false;
    }

    VkSamplerCreateInfo sampler_info = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .maxLod = 0,
    };
    return vkCreateSampler(vk.device, &sampler_info, NULL, &vk.sampler) == VK_SUCCESS;
}

static bool create_pipeline(void) {
    VkShaderModule vert = VK_NULL_HANDLE, frag = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo vert_info = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = sizeof(model_vert),
        .pCode = model_vert,
    };
    VkShaderModuleCreateInfo frag_info = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = sizeof(model_frag),
        .pCode = model_frag,
    };
    bool ok = vkCreateShaderModule(vk.device, &vert_info, NULL, &vert) == VK_SUCCESS &&
              vkCreateShaderModule(vk.device, &frag_info, NULL, &frag) == VK_SUCCESS;

    if (ok) {
        VkPipelineShaderStageCreateInfo stages[2] = {
            { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
              .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main" },
            { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
              .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main" },
        };
        VkVertexInputBindingDescription binding = {
            0, MODEL_VERTEX_FLOATS * sizeof(float), VK_VERTEX_INPUT_RATE_VERTEX,
        };
        VkVertexInputAttributeDescription attributes[5] = {
            { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 },
            { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, 3 * sizeof(float) },
            { 2, 0, VK_FORMAT_R32G32_SFLOAT, 6 * sizeof(float) },
            { 3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 8 * sizeof(float) },
            { 4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 12 * sizeof(float) },
        };
        VkPipelineVertexInputStateCreateInfo vertex_input = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount = 1,
            .pVertexBindingDescriptions = &binding,
            .vertexAttributeDescriptionCount = 5,
            .pVertexAttributeDescriptions = attributes,
        };
        VkPipelineInputAssemblyStateCreateInfo assembly = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        };
        VkPipelineViewportStateCreateInfo viewport = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1,
            .scissorCount = 1,
        };
        // No culling: the fragment shader lights both sides, so winding does not matter.
        VkPipelineRasterizationStateCreateInfo raster = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .polygonMode = VK_POLYGON_MODE_FILL,
            .cullMode = VK_CULL_MODE_NONE,
            .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
            .lineWidth = 1.0f,
        };
        VkPipelineMultisampleStateCreateInfo multisample = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
        };
        VkPipelineDepthStencilStateCreateInfo depth = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable = VK_TRUE,
            .depthWriteEnable = VK_TRUE,
            .depthCompareOp = VK_COMPARE_OP_LESS,
        };
        VkPipelineColorBlendAttachmentState blend_attachment = {
            .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                              VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
        };
        VkPipelineColorBlendStateCreateInfo blend = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1,
            .pAttachments = &blend_attachment,
        };
        VkDynamicState dynamic_states[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dynamic = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            .dynamicStateCount = 2,
            .pDynamicStates = dynamic_states,
        };
        VkGraphicsPipelineCreateInfo info = {
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .stageCount = 2,
            .pStages = stages,
            .pVertexInputState = &vertex_input,
            .pInputAssemblyState = &assembly,
            .pViewportState = &viewport,
            .pRasterizationState = &raster,
            .pMultisampleState = &multisample,
            .pDepthStencilState = &depth,
            .pColorBlendState = &blend,
            .pDynamicState = &dynamic,
            .layout = vk.layout,
            .renderPass = vk.pass,
        };
        ok = vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &info, NULL, &vk.pipeline) == VK_SUCCESS;
    }

    if (vert) vkDestroyShaderModule(vk.device, vert, NULL);
    if (frag) vkDestroyShaderModule(vk.device, frag, NULL);
    return ok;
}

#ifdef __APPLE__
static bool has_extension(const VkExtensionProperties *list, uint32_t len, const char *name) {
    for (uint32_t i = 0; i < len; i++) {
        if (strcmp(list[i].extensionName, name) == 0) {
            return true;
        }
    }
    return false;
}

// Through the loader MoltenVK is a portability driver, listed only when asked for.
static uint32_t portability_instance(const char **names) {
    PFN_vkEnumerateInstanceExtensionProperties list_ext =
        (PFN_vkEnumerateInstanceExtensionProperties)vkGetInstanceProcAddr(NULL, "vkEnumerateInstanceExtensionProperties");
    uint32_t len = 0;
    if (!list_ext || list_ext(NULL, &len, NULL) != VK_SUCCESS || len == 0) {
        return 0;
    }
    VkExtensionProperties *ext = calloc(len, sizeof(*ext));
    uint32_t n = 0;
    if (ext && list_ext(NULL, &len, ext) == VK_SUCCESS) {
        if (has_extension(ext, len, "VK_KHR_portability_enumeration")) {
            names[n++] = "VK_KHR_portability_enumeration";
        }
        if (has_extension(ext, len, "VK_KHR_get_physical_device_properties2")) {
            names[n++] = "VK_KHR_get_physical_device_properties2";
        }
    }
    free(ext);
    return n;
}

// A driver that offers VK_KHR_portability_subset must have it enabled.
static uint32_t portability_device(const char **names) {
    uint32_t len = 0;
    if (vkEnumerateDeviceExtensionProperties(vk.gpu, NULL, &len, NULL) != VK_SUCCESS || len == 0) {
        return 0;
    }
    VkExtensionProperties *ext = calloc(len, sizeof(*ext));
    uint32_t n = 0;
    if (ext && vkEnumerateDeviceExtensionProperties(vk.gpu, NULL, &len, ext) == VK_SUCCESS &&
        has_extension(ext, len, "VK_KHR_portability_subset")) {
        names[n++] = "VK_KHR_portability_subset";
    }
    free(ext);
    return n;
}
#endif

static bool context_init(void) {
    vk.lib = lib_open(VK_LIBRARY);
#ifdef VK_LIBRARY_FALLBACKS
    static const char *const fallbacks[] = { VK_LIBRARY_FALLBACKS };
    for (size_t i = 0; !vk.lib && i < sizeof(fallbacks) / sizeof(*fallbacks); i++) {
        vk.lib = lib_open(fallbacks[i]);
    }
#endif
    if (!vk.lib) {
        return false;
    }
    vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)lib_sym(vk.lib, "vkGetInstanceProcAddr");
    if (!vkGetInstanceProcAddr) {
        return false;
    }
    vkCreateInstance = (PFN_vkCreateInstance)vkGetInstanceProcAddr(NULL, "vkCreateInstance");
    if (!vkCreateInstance) {
        return false;
    }

    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pEngineName = "gui",
        .apiVersion = VK_API_VERSION_1_0,
    };
    VkInstanceCreateInfo instance_info = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
    };
#ifdef __APPLE__
    const char *instance_ext[2];
    instance_info.enabledExtensionCount = portability_instance(instance_ext);
    instance_info.ppEnabledExtensionNames = instance_ext;
    if (instance_info.enabledExtensionCount > 0 && strcmp(instance_ext[0], "VK_KHR_portability_enumeration") == 0) {
        instance_info.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
#endif
    if (vkCreateInstance(&instance_info, NULL, &vk.instance) != VK_SUCCESS || !load_instance_funcs()) {
        return false;
    }

    uint32_t family = 0;
    if (!pick_gpu(&family)) {
        return false;
    }
    vkGetPhysicalDeviceMemoryProperties(vk.gpu, &vk.memory);
    vk.depth_format = pick_depth_format();

    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = family,
        .queueCount = 1,
        .pQueuePriorities = &priority,
    };
    VkDeviceCreateInfo device_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &queue_info,
    };
#ifdef __APPLE__
    const char *device_ext[1];
    device_info.enabledExtensionCount = portability_device(device_ext);
    device_info.ppEnabledExtensionNames = device_ext;
#endif
    if (vkCreateDevice(vk.gpu, &device_info, NULL, &vk.device) != VK_SUCCESS || !load_device_funcs()) {
        return false;
    }
    vkGetDeviceQueue(vk.device, family, 0, &vk.queue);

    VkCommandPoolCreateInfo pool_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = family,
    };
    return vkCreateCommandPool(vk.device, &pool_info, NULL, &vk.pool) == VK_SUCCESS &&
           create_render_pass() && create_layouts() && create_pipeline();
}

static bool context_acquire(void) {
    if (vk.refs > 0) {
        vk.refs++;
        return true;
    }
    if (vk_failed) {
        return false;
    }
    if (!context_init()) {
        context_release();
        vk_failed = true;
        fprintf(stderr, "gui: Vulkan is unavailable, Vulkan elements stay empty\n");
        return false;
    }
    vk.refs = 1;
    return true;
}

static void context_unref(void) {
    if (--vk.refs == 0) {
        context_release();
    }
}

// Resources

static int32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < vk.memory.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (vk.memory.memoryTypes[i].propertyFlags & want) == want) {
            return (int32_t)i;
        }
    }
    return -1;
}

static bool alloc_memory(VkMemoryRequirements req, VkMemoryPropertyFlags want, VkMemoryPropertyFlags fallback,
                         VkDeviceMemory *out, int32_t *type_out) {
    int32_t type = memory_type(req.memoryTypeBits, want);
    if (type < 0) {
        type = memory_type(req.memoryTypeBits, fallback);
    }
    if (type < 0) {
        return false;
    }
    VkMemoryAllocateInfo info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = (uint32_t)type,
    };
    if (type_out) {
        *type_out = type;
    }
    return vkAllocateMemory(vk.device, &info, NULL, out) == VK_SUCCESS;
}

// shortcut: geometry lives in host-visible memory (no staging copy); move it to device-local memory if big scenes get slow.
static bool buf_create(Buf *b, VkDeviceSize size, VkBufferUsageFlags usage, const void *data) {
    VkDeviceSize alloc = size > 0 ? size : 16;
    VkBufferCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = alloc,
        .usage = usage,
    };
    if (vkCreateBuffer(vk.device, &info, NULL, &b->buffer) != VK_SUCCESS) {
        return false;
    }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(vk.device, b->buffer, &req);
    VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    if (!alloc_memory(req, host, host, &b->memory, NULL) ||
        vkBindBufferMemory(vk.device, b->buffer, b->memory, 0) != VK_SUCCESS ||
        vkMapMemory(vk.device, b->memory, 0, VK_WHOLE_SIZE, 0, &b->mapped) != VK_SUCCESS) {
        b->mapped = NULL;
        return false;
    }
    if (data && size > 0) {
        memcpy(b->mapped, data, (size_t)size);
    }
    return true;
}

static void buf_release(Buf *b) {
    if (b->mapped) vkUnmapMemory(vk.device, b->memory);
    if (b->buffer) vkDestroyBuffer(vk.device, b->buffer, NULL);
    if (b->memory) vkFreeMemory(vk.device, b->memory, NULL);
    memset(b, 0, sizeof(*b));
}

static void tex_release(Tex *t) {
    if (t->view) vkDestroyImageView(vk.device, t->view, NULL);
    if (t->image) vkDestroyImage(vk.device, t->image, NULL);
    if (t->memory) vkFreeMemory(vk.device, t->memory, NULL);
    memset(t, 0, sizeof(*t));
}

static bool submit_and_wait(VkView *v) {
    VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &v->cmd,
    };
    if (vkQueueSubmit(vk.queue, 1, &submit, v->fence) != VK_SUCCESS) {
        return false;
    }
    VkResult wait = vkWaitForFences(vk.device, 1, &v->fence, VK_TRUE, UINT64_MAX);
    vkResetFences(vk.device, 1, &v->fence);
    return wait == VK_SUCCESS;
}

static void image_barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
                          VkAccessFlags src_access, VkAccessFlags dst_access,
                          VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage) {
    VkImageMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = src_access,
        .dstAccessMask = dst_access,
        .oldLayout = from,
        .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &barrier);
}

static bool tex_create(VkView *v, VkDescriptorPool pool, Tex *t, uint32_t width, uint32_t height, const uint8_t *rgba) {
    VkImageCreateInfo image_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_TEXTURE_FORMAT,
        .extent = { width, height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vkCreateImage(vk.device, &image_info, NULL, &t->image) != VK_SUCCESS) {
        return false;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, t->image, &req);
    if (!alloc_memory(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, &t->memory, NULL) ||
        vkBindImageMemory(vk.device, t->image, t->memory, 0) != VK_SUCCESS) {
        return false;
    }

    // shortcut: one blocking upload per texture and no mipmaps; batch uploads and add mips if loading gets slow or textures shimmer.
    Buf staging = { 0 };
    bool ok = buf_create(&staging, (VkDeviceSize)width * height * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, rgba);
    VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    if (ok && vkBeginCommandBuffer(v->cmd, &begin) == VK_SUCCESS) {
        image_barrier(v->cmd, t->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      0, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy region = {
            .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .imageExtent = { width, height, 1 },
        };
        vkCmdCopyBufferToImage(v->cmd, staging.buffer, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        image_barrier(v->cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        ok = vkEndCommandBuffer(v->cmd) == VK_SUCCESS && submit_and_wait(v);
    } else {
        ok = false;
    }
    buf_release(&staging);
    if (!ok) {
        return false;
    }

    VkImageViewCreateInfo view_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = t->image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = VK_TEXTURE_FORMAT,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    if (vkCreateImageView(vk.device, &view_info, NULL, &t->view) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorSetAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &vk.texture_layout,
    };
    if (vkAllocateDescriptorSets(vk.device, &alloc, &t->set) != VK_SUCCESS) {
        return false;
    }
    VkDescriptorImageInfo image = { vk.sampler, t->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet write = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = t->set,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &image,
    };
    vkUpdateDescriptorSets(vk.device, 1, &write, 0, NULL);
    return true;
}

static void *copy_array(const void *src, size_t count, size_t size) {
    if (!src || count == 0) {
        return NULL;
    }
    void *out = malloc(count * size);
    if (out) {
        memcpy(out, src, count * size);
    }
    return out;
}

static void anims_free(ModelAnimation *anims, uint32_t count) {
    for (uint32_t i = 0; anims && i < count; i++) {
        for (uint32_t c = 0; c < anims[i].channel_count; c++) {
            free(anims[i].channels[c].times);
            free(anims[i].channels[c].values);
        }
        free(anims[i].channels);
    }
    free(anims);
}

static uint32_t path_comps(uint32_t path) {
    return path == MODEL_PATH_ROTATION ? 4 : 3;
}

static VkDescriptorPool pool_create(uint32_t sets, VkDescriptorType type, uint32_t count,
                                    VkDescriptorType type2, uint32_t count2) {
    VkDescriptorPoolSize sizes[2] = { { type, count }, { type2, count2 } };
    VkDescriptorPoolCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = sets,
        .poolSizeCount = count2 > 0 ? 2 : 1,
        .pPoolSizes = sizes,
    };
    VkDescriptorPool pool = VK_NULL_HANDLE;
    if (vkCreateDescriptorPool(vk.device, &info, NULL, &pool) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return pool;
}

// Copies what animation needs and drops anything pointing outside the model.
static bool model_copy_animation(GpuModel *g, const ModelData *m) {
    g->node_count = m->node_count;
    g->joint_count = m->joint_count;
    if (m->node_count > 0) {
        g->nodes = copy_array(m->nodes, m->node_count, sizeof(ModelNode));
        if (!g->nodes) {
            return false;
        }
        for (uint32_t i = 0; i < m->node_count; i++) {
            if (g->nodes[i].parent >= (int32_t)i) {
                g->nodes[i].parent = -1;
            }
        }
    }
    g->joint_nodes = copy_array(m->joint_nodes, m->joint_count, sizeof(int32_t));
    g->inverse_bind = copy_array(m->inverse_bind, m->joint_count, 16 * sizeof(float));
    if (m->joint_count > 0 && (!g->joint_nodes || !g->inverse_bind)) {
        return false;
    }
    for (uint32_t k = 0; k < m->joint_count; k++) {
        if (g->joint_nodes[k] >= (int32_t)m->node_count) {
            g->joint_nodes[k] = -1;
        }
    }

    if (m->animation_count == 0) {
        return true;
    }
    g->anims = calloc(m->animation_count, sizeof(*g->anims));
    if (!g->anims) {
        return false;
    }
    g->anim_count = m->animation_count;
    for (uint32_t i = 0; i < m->animation_count; i++) {
        const ModelAnimation *src = &m->animations[i];
        ModelAnimation *dst = &g->anims[i];
        dst->duration = src->duration;
        if (src->channel_count == 0) {
            continue;
        }
        dst->channels = calloc(src->channel_count, sizeof(ModelChannel));
        if (!dst->channels) {
            return false;
        }
        for (uint32_t c = 0; c < src->channel_count; c++) {
            const ModelChannel *sc = &src->channels[c];
            uint32_t keys = sc->interpolation == MODEL_INTERP_CUBICSPLINE ? 3 : 1;
            if (sc->node < 0 || (uint32_t)sc->node >= m->node_count || sc->path > MODEL_PATH_SCALE ||
                sc->key_count == 0) {
                continue;
            }
            ModelChannel *dc = &dst->channels[dst->channel_count];
            *dc = *sc;
            dc->times = copy_array(sc->times, sc->key_count, sizeof(float));
            dc->values = copy_array(sc->values, (size_t)sc->key_count * path_comps(sc->path) * keys, sizeof(float));
            dst->channel_count++;
            if (!dc->times || !dc->values) {
                return false;
            }
        }
    }
    return true;
}

static void model_free(GpuModel *g) {
    if (!g) {
        return;
    }
    for (uint32_t i = 0; i < g->texture_count; i++) {
        tex_release(&g->textures[i]);
    }
    free(g->textures);
    if (g->pool) vkDestroyDescriptorPool(vk.device, g->pool, NULL);
    free(g->draws);
    free(g->nodes);
    free(g->joint_nodes);
    free(g->inverse_bind);
    anims_free(g->anims, g->anim_count);
    buf_release(&g->vertices);
    buf_release(&g->indices);
    free(g);
}

static GpuModel *model_create(VkView *v, const ModelData *m) {
    GpuModel *g = calloc(1, sizeof(*g));
    if (!g) {
        return NULL;
    }
    g->source = m;
    memcpy(g->bounds_min, m->bounds_min, sizeof(g->bounds_min));
    memcpy(g->bounds_max, m->bounds_max, sizeof(g->bounds_max));
    VkDeviceSize vsize = (VkDeviceSize)m->vertex_count * MODEL_VERTEX_FLOATS * sizeof(float);
    VkDeviceSize isize = (VkDeviceSize)m->index_count * sizeof(uint32_t);
    bool ok = model_copy_animation(g, m) &&
              buf_create(&g->vertices, vsize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m->vertices) &&
              buf_create(&g->indices, isize, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, m->indices);
    if (ok && m->draw_count > 0) {
        g->draws = copy_array(m->draws, m->draw_count, sizeof(*g->draws));
        g->draw_count = g->draws ? m->draw_count : 0;
        ok = g->draws != NULL;
    }
    if (ok && m->texture_count > 0) {
        g->pool = pool_create(m->texture_count, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, m->texture_count,
                              VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 0);
        g->textures = calloc(m->texture_count, sizeof(*g->textures));
        ok = g->pool && g->textures;
        for (uint32_t i = 0; ok && i < m->texture_count; i++) {
            const ModelTexture *t = &m->textures[i];
            g->texture_count = i + 1;
            ok = t->width > 0 && t->height > 0 && tex_create(v, g->pool, &g->textures[i], t->width, t->height, t->rgba);
        }
    }
    if (!ok) {
        model_free(g);
        return NULL;
    }
    return g;
}

// Returns the view's GPU copy of a model, uploading it on first use.
static GpuModel *model_acquire(VkView *v, const ModelData *m) {
    for (uint32_t i = 0; i < v->models_len; i++) {
        if (v->models[i]->source == m) {
            v->models[i]->refs++;
            return v->models[i];
        }
    }
    if (v->models_len == v->models_cap) {
        uint32_t cap = v->models_cap ? v->models_cap * 2 : 4;
        GpuModel **models = realloc(v->models, cap * sizeof(*models));
        if (!models) {
            return NULL;
        }
        v->models = models;
        v->models_cap = cap;
    }
    GpuModel *g = model_create(v, m);
    if (!g) {
        return NULL;
    }
    g->refs = 1;
    v->models[v->models_len++] = g;
    return g;
}

// Frees a model's GPU data once no instance in the view uses it.
static void model_unref(VkView *v, GpuModel *g) {
    if (--g->refs > 0) {
        return;
    }
    for (uint32_t i = 0; i < v->models_len; i++) {
        if (v->models[i] == g) {
            v->models[i] = v->models[--v->models_len];
            break;
        }
    }
    model_free(g);
}

static void instance_free(VkView *v, GpuInstance *inst) {
    if (!inst) {
        return;
    }
    if (inst->pool) vkDestroyDescriptorPool(vk.device, inst->pool, NULL);
    buf_release(&inst->joints);
    free(inst->pose);
    free(inst->world);
    if (inst->model) {
        model_unref(v, inst->model);
    }
    free(inst);
}

static GpuInstance *instance_find(VkView *v, uint64_t id) {
    for (uint32_t i = 0; i < v->instances_len; i++) {
        if (v->instances[i]->id == id) {
            return v->instances[i];
        }
    }
    return NULL;
}

static void instance_set(VkView *v, GpuInstance *inst, const float *position, int32_t anim) {
    if (position) {
        memcpy(inst->position, position, sizeof(inst->position));
    }
    if (anim != inst->anim) {
        inst->anim = anim >= 0 && (uint32_t)anim < inst->model->anim_count ? anim : -1;
        inst->anim_start = v->clock;
    }
    inst->pose_dirty = true;
}

// Adds an instance, or updates it if the view already has one with that id.
static bool instance_add(VkView *v, const SceneInstance *si) {
    if (!si->model || si->model->vertex_count == 0) {
        return true;
    }
    GpuInstance *existing = instance_find(v, si->id);
    if (existing) {
        instance_set(v, existing, si->position, si->animation);
        return true;
    }
    if (v->instances_len == v->instances_cap) {
        uint32_t cap = v->instances_cap ? v->instances_cap * 2 : 4;
        GpuInstance **instances = realloc(v->instances, cap * sizeof(*instances));
        if (!instances) {
            return false;
        }
        v->instances = instances;
        v->instances_cap = cap;
    }
    GpuInstance *inst = calloc(1, sizeof(*inst));
    if (!inst) {
        return false;
    }
    inst->id = si->id;
    inst->anim = -1;
    inst->model = model_acquire(v, si->model);
    GpuModel *g = inst->model;
    bool ok = g != NULL;
    if (ok && g->node_count > 0) {
        inst->pose = malloc(g->node_count * sizeof(ModelNode));
        inst->world = malloc(g->node_count * 16 * sizeof(float));
        ok = inst->pose && inst->world;
    }
    ok = ok && buf_create(&inst->joints, (VkDeviceSize)g->joint_count * 16 * sizeof(float),
                          VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, si->model->joints);
    if (ok) {
        inst->pool = pool_create(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1);
        VkDescriptorSetAllocateInfo alloc = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = inst->pool,
            .descriptorSetCount = 1,
            .pSetLayouts = &vk.model_layout,
        };
        ok = inst->pool && vkAllocateDescriptorSets(vk.device, &alloc, &inst->set) == VK_SUCCESS;
    }
    if (!ok) {
        instance_free(v, inst);
        return false;
    }
    VkDescriptorBufferInfo joints = { inst->joints.buffer, 0, VK_WHOLE_SIZE };
    VkDescriptorBufferInfo scene = { v->scene.buffer, 0, sizeof(SceneUniform) };
    VkWriteDescriptorSet writes[2] = {
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = inst->set,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .pBufferInfo = &joints,
        },
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = inst->set,
            .dstBinding = 1,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .pBufferInfo = &scene,
        },
    };
    vkUpdateDescriptorSets(vk.device, 2, writes, 0, NULL);
    instance_set(v, inst, si->position, si->animation);
    v->instances[v->instances_len++] = inst;
    return true;
}

// A camera without position frames every model; without target it looks at their center.
static void camera_apply(VkView *v, const SceneCamera *c) {
    v->camera = *c;
    v->fov = c->fov > 0 && c->fov < 179 ? c->fov : VK_DEFAULT_FOV;
    memcpy(v->target, c->has_target ? c->target : v->center, sizeof(v->target));
    if (c->has_position) {
        memcpy(v->eye, c->position, sizeof(v->eye));
    } else {
        float dist = v->radius / sinf(v->fov * 3.14159265f / 360.0f) * 1.05f;
        float dir[3] = { 0.6f, 0.35f, 1 }; // three-quarter view from the front
        vec_normalize(dir);
        for (int k = 0; k < 3; k++) {
            v->eye[k] = v->target[k] + dir[k] * dist;
        }
    }
    memcpy(v->uniform.eye, v->eye, sizeof(v->eye));
}

// Near and far planes around the instances as they are now. The margin leaves room for
// animations that move past the rest pose.
static void depth_range(const VkView *v, float *near_plane, float *far_plane) {
    float forward[3] = { v->target[0] - v->eye[0], v->target[1] - v->eye[1], v->target[2] - v->eye[2] };
    vec_normalize(forward);

    float nearest = INFINITY, farthest = 0;
    for (uint32_t i = 0; i < v->instances_len; i++) {
        const GpuInstance *inst = v->instances[i];
        const GpuModel *g = inst->model;
        float half[3], to[3];
        for (int k = 0; k < 3; k++) {
            half[k] = (g->bounds_max[k] - g->bounds_min[k]) / 2;
            to[k] = inst->position[k] + g->bounds_min[k] + half[k] - v->eye[k];
        }
        float depth = vec_dot(to, forward);
        float radius = sqrtf(vec_dot(half, half));
        if (depth + radius > 0) {
            nearest = fminf(nearest, depth - radius);
            farthest = fmaxf(farthest, depth + radius);
        }
    }

    *far_plane = farthest > 0 ? farthest * 2 : 100;
    float closest = fminf(*far_plane * 0.001f, 0.1f);
    *near_plane = farthest > 0 ? fmaxf(nearest * 0.5f, closest) : closest;
}

void vkview_set_camera(VkView *v, uint64_t id, const SceneCamera *camera) {
    if (id != 0 && v->camera_id == id) {
        camera_apply(v, camera);
    }
}

// User lights replace the default one; at most VK_MAX_LIGHTS are kept.
static void lights_add(VkView *v, const SceneLight *lights, size_t len) {
    for (size_t i = 0; i < len && v->user_lights < VK_MAX_LIGHTS; i++) {
        float *dst = v->uniform.lights[v->user_lights++];
        memcpy(dst, lights[i].position, 3 * sizeof(float));
        dst[3] = lights[i].intensity / 100.0f * VK_DIFFUSE;
    }
    v->uniform.ambient[3] = (float)(v->user_lights > 0 ? v->user_lights : 1);
}

// Centers the default camera and light on the instances the view holds now.
static void frame_scene(VkView *v) {
    float lo[3] = { 0, 0, 0 }, hi[3] = { 0, 0, 0 };
    for (uint32_t i = 0; i < v->instances_len; i++) {
        const GpuInstance *inst = v->instances[i];
        for (int k = 0; k < 3; k++) {
            float a = inst->model->bounds_min[k] + inst->position[k];
            float b = inst->model->bounds_max[k] + inst->position[k];
            lo[k] = i > 0 ? fminf(lo[k], a) : a;
            hi[k] = i > 0 ? fmaxf(hi[k], b) : b;
        }
    }
    float half[3] = { (hi[0] - lo[0]) / 2, (hi[1] - lo[1]) / 2, (hi[2] - lo[2]) / 2 };
    for (int k = 0; k < 3; k++) {
        v->center[k] = (lo[k] + hi[k]) / 2;
    }
    v->framed = v->instances_len > 0;
    v->radius = v->framed ? fmaxf(sqrtf(vec_dot(half, half)), 1e-3f) : 1;

    if (v->user_lights == 0) {
        float *light = v->uniform.lights[0];
        light[0] = v->center[0] + v->radius * 2;
        light[1] = v->center[1] + v->radius * 4;
        light[2] = v->center[2] + v->radius * 3;
        light[3] = VK_DIFFUSE;
    }
    camera_apply(v, &v->camera);
}

// Lights default to one above and in front of the models.
static void setup_scene(VkView *v, const Scene *s) {
    SceneUniform *u = &v->uniform;
    memset(u, 0, sizeof(*u));
    u->ambient[0] = u->ambient[1] = u->ambient[2] = VK_AMBIENT;
    lights_add(v, s->lights, s->lights_len);
    v->camera_id = s->camera_id;
    v->camera = s->camera;
}

static bool view_upload(VkView *v, const Scene *s) {
    v->view_id = s->view_id;
    v->pool = pool_create(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 0);
    uint8_t white[4] = { 255, 255, 255, 255 };
    if (!v->pool || !buf_create(&v->scene, sizeof(SceneUniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, NULL) ||
        !tex_create(v, v->pool, &v->white, 1, 1, white)) {
        return false;
    }
    setup_scene(v, s);
    for (size_t i = 0; i < s->instances_len; i++) {
        if (!instance_add(v, &s->instances[i])) {
            return false;
        }
    }
    frame_scene(v);
    return true;
}

bool vkview_apply(VkView *v, uint64_t view_id, const Scene *s) {
    if (view_id == 0 || v->view_id != view_id) {
        return false;
    }
    if (s->camera_id != 0) {
        v->camera_id = s->camera_id;
        camera_apply(v, &s->camera);
    }
    lights_add(v, s->lights, s->lights_len);
    for (size_t i = 0; i < s->instances_len; i++) {
        if (!instance_add(v, &s->instances[i])) {
            fprintf(stderr, "gui: falha ao enviar um modelo para a GPU\n");
        }
    }
    if (!v->framed && v->instances_len > 0) {
        frame_scene(v);
    }
    return true;
}

// Animation

static void quat_slerp(float *out, const float *a, const float *b, float u) {
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    float sign = d < 0 ? -1.0f : 1.0f;
    d *= sign;
    float wa = 1 - u, wb = u * sign;
    if (d < 0.9995f) {
        float theta = acosf(d);
        float s = sinf(theta);
        wa = sinf((1 - u) * theta) / s;
        wb = sinf(u * theta) / s * sign;
    }
    float len = 0;
    for (int k = 0; k < 4; k++) {
        out[k] = wa * a[k] + wb * b[k];
        len += out[k] * out[k];
    }
    len = sqrtf(len);
    for (int k = 0; len > 0 && k < 4; k++) {
        out[k] /= len;
    }
}

static void sample_channel(const ModelChannel *c, float t, float *out) {
    uint32_t comps = path_comps(c->path);
    bool cubic = c->interpolation == MODEL_INTERP_CUBICSPLINE;
    uint32_t stride = cubic ? comps * 3 : comps;
    uint32_t value = cubic ? comps : 0; // offset of the value inside a key
    const float *times = c->times;
    uint32_t n = c->key_count;

    if (n == 1 || t <= times[0]) {
        memcpy(out, c->values + value, comps * sizeof(float));
        return;
    }
    if (t >= times[n - 1]) {
        memcpy(out, c->values + (size_t)(n - 1) * stride + value, comps * sizeof(float));
        return;
    }
    uint32_t lo = 0, hi = n - 1;
    while (hi - lo > 1) {
        uint32_t mid = (lo + hi) / 2;
        if (times[mid] <= t) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    const float *k0 = c->values + (size_t)lo * stride;
    const float *k1 = c->values + (size_t)hi * stride;
    float dt = times[hi] - times[lo];
    float u = dt > 0 ? (t - times[lo]) / dt : 0;

    if (c->interpolation == MODEL_INTERP_STEP) {
        memcpy(out, k0 + value, comps * sizeof(float));
    } else if (cubic) {
        float u2 = u * u, u3 = u2 * u;
        float h00 = 2 * u3 - 3 * u2 + 1, h10 = u3 - 2 * u2 + u, h01 = -2 * u3 + 3 * u2, h11 = u3 - u2;
        for (uint32_t k = 0; k < comps; k++) {
            out[k] = h00 * k0[comps + k] + h10 * dt * k0[2 * comps + k] + h01 * k1[comps + k] + h11 * dt * k1[k];
        }
        if (c->path == MODEL_PATH_ROTATION) {
            float len = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
            for (uint32_t k = 0; len > 0 && k < 4; k++) {
                out[k] /= len;
            }
        }
    } else if (c->path == MODEL_PATH_ROTATION) {
        quat_slerp(out, k0, k1, u);
    } else {
        for (uint32_t k = 0; k < comps; k++) {
            out[k] = k0[k] + (k1[k] - k0[k]) * u;
        }
    }
}

static void compose_trs(float *m, const ModelNode *n) {
    if (n->has_matrix) {
        memcpy(m, n->matrix, 16 * sizeof(float));
        return;
    }
    float x = n->rotation[0], y = n->rotation[1], z = n->rotation[2], w = n->rotation[3];
    const float *s = n->scale, *t = n->translation;
    float r[16] = {
        (1 - 2 * (y * y + z * z)) * s[0], (2 * (x * y + z * w)) * s[0], (2 * (x * z - y * w)) * s[0], 0,
        (2 * (x * y - z * w)) * s[1], (1 - 2 * (x * x + z * z)) * s[1], (2 * (y * z + x * w)) * s[1], 0,
        (2 * (x * z + y * w)) * s[2], (2 * (y * z - x * w)) * s[2], (1 - 2 * (x * x + y * y)) * s[2], 0,
        t[0], t[1], t[2], 1,
    };
    memcpy(m, r, sizeof(r));
}

// Poses an instance at the given time and writes its joint matrices for the vertex shader.
// The instance position is applied to every root, so lighting sees the real world position.
static void instance_animate(GpuInstance *inst, double seconds) {
    GpuModel *g = inst->model;
    if (inst->anim < 0 && !inst->pose_dirty) {
        return;
    }
    if (g->node_count > 0) {
        memcpy(inst->pose, g->nodes, g->node_count * sizeof(ModelNode));
    }
    if (inst->anim >= 0) {
        const ModelAnimation *a = &g->anims[inst->anim];
        float t = 0;
        if (a->duration > 0) {
            t = (float)fmod(seconds - inst->anim_start, a->duration);
            if (t < 0) {
                t += a->duration;
            }
        }
        for (uint32_t c = 0; c < a->channel_count; c++) {
            const ModelChannel *ch = &a->channels[c];
            ModelNode *n = &inst->pose[ch->node];
            float value[4];
            sample_channel(ch, t, value);
            n->has_matrix = false; // animated nodes always use TRS
            switch (ch->path) {
            case MODEL_PATH_TRANSLATION: memcpy(n->translation, value, 3 * sizeof(float)); break;
            case MODEL_PATH_ROTATION:    memcpy(n->rotation, value, 4 * sizeof(float)); break;
            case MODEL_PATH_SCALE:       memcpy(n->scale, value, 3 * sizeof(float)); break;
            }
        }
    }
    float place[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0,
                        inst->position[0], inst->position[1], inst->position[2], 1 };
    for (uint32_t i = 0; i < g->node_count; i++) {
        float *world = inst->world + (size_t)i * 16;
        compose_trs(world, &inst->pose[i]);
        int32_t parent = inst->pose[i].parent;
        mat_mul(world, parent >= 0 ? inst->world + (size_t)parent * 16 : place, world);
    }
    float *joints = inst->joints.mapped;
    for (uint32_t k = 0; k < g->joint_count; k++) {
        int32_t node = g->joint_nodes[k];
        if (node < 0) {
            memcpy(joints + (size_t)k * 16, place, sizeof(place));
        } else {
            mat_mul(joints + (size_t)k * 16, inst->world + (size_t)node * 16, g->inverse_bind + (size_t)k * 16);
        }
    }
    inst->pose_dirty = false;
}

void vkview_instance(VkView *v, uint64_t id, int32_t op, const float *position, int32_t animation) {
    GpuInstance *inst = instance_find(v, id);
    if (!inst) {
        return;
    }
    switch (op) {
    case INSTANCE_PLACE:
        instance_set(v, inst, position, inst->anim);
        break;
    case INSTANCE_PLAY:
        inst->anim = -2; // force a restart even when the same animation plays again
        instance_set(v, inst, NULL, animation);
        break;
    case INSTANCE_REMOVE:
        for (uint32_t i = 0; i < v->instances_len; i++) {
            if (v->instances[i] == inst) {
                v->instances[i] = v->instances[--v->instances_len];
                break;
            }
        }
        instance_free(v, inst);
        break;
    }
}

// Render target

static void target_release(VkView *v) {
    if (v->mapped) vkUnmapMemory(vk.device, v->readback_memory);
    if (v->readback) vkDestroyBuffer(vk.device, v->readback, NULL);
    if (v->readback_memory) vkFreeMemory(vk.device, v->readback_memory, NULL);
    if (v->framebuffer) vkDestroyFramebuffer(vk.device, v->framebuffer, NULL);
    if (v->depth_view) vkDestroyImageView(vk.device, v->depth_view, NULL);
    if (v->depth) vkDestroyImage(vk.device, v->depth, NULL);
    if (v->depth_memory) vkFreeMemory(vk.device, v->depth_memory, NULL);
    if (v->view) vkDestroyImageView(vk.device, v->view, NULL);
    if (v->image) vkDestroyImage(vk.device, v->image, NULL);
    if (v->image_memory) vkFreeMemory(vk.device, v->image_memory, NULL);
    v->mapped = NULL;
    v->readback = VK_NULL_HANDLE;
    v->readback_memory = VK_NULL_HANDLE;
    v->framebuffer = VK_NULL_HANDLE;
    v->depth_view = VK_NULL_HANDLE;
    v->depth = VK_NULL_HANDLE;
    v->depth_memory = VK_NULL_HANDLE;
    v->view = VK_NULL_HANDLE;
    v->image = VK_NULL_HANDLE;
    v->image_memory = VK_NULL_HANDLE;
    v->width = 0;
    v->height = 0;
}

static bool attachment_create(int width, int height, VkFormat format, VkImageUsageFlags usage,
                              VkImageAspectFlags aspect, VkImage *image, VkDeviceMemory *memory, VkImageView *view) {
    VkImageCreateInfo image_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = { (uint32_t)width, (uint32_t)height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vkCreateImage(vk.device, &image_info, NULL, image) != VK_SUCCESS) {
        return false;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, *image, &req);
    if (!alloc_memory(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, memory, NULL) ||
        vkBindImageMemory(vk.device, *image, *memory, 0) != VK_SUCCESS) {
        return false;
    }
    VkImageViewCreateInfo view_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = *image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        .subresourceRange = { aspect, 0, 1, 0, 1 },
    };
    return vkCreateImageView(vk.device, &view_info, NULL, view) == VK_SUCCESS;
}

static bool target_create(VkView *v, int width, int height) {
    if (!attachment_create(width, height, VK_COLOR_FORMAT,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &v->image, &v->image_memory, &v->view) ||
        !attachment_create(width, height, vk.depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                           VK_IMAGE_ASPECT_DEPTH_BIT, &v->depth, &v->depth_memory, &v->depth_view)) {
        return false;
    }

    VkImageView attachments[2] = { v->view, v->depth_view };
    VkFramebufferCreateInfo fb_info = {
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .renderPass = vk.pass,
        .attachmentCount = 2,
        .pAttachments = attachments,
        .width = (uint32_t)width,
        .height = (uint32_t)height,
        .layers = 1,
    };
    if (vkCreateFramebuffer(vk.device, &fb_info, NULL, &v->framebuffer) != VK_SUCCESS) {
        return false;
    }

    VkBufferCreateInfo buffer_info = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = (VkDeviceSize)width * (VkDeviceSize)height * 4,
        .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
    };
    if (vkCreateBuffer(vk.device, &buffer_info, NULL, &v->readback) != VK_SUCCESS) {
        return false;
    }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(vk.device, v->readback, &req);
    // Cached memory makes CPU reads fast; it may not be coherent, which render() handles.
    int32_t type = -1;
    if (!alloc_memory(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      &v->readback_memory, &type) ||
        vkBindBufferMemory(vk.device, v->readback, v->readback_memory, 0) != VK_SUCCESS ||
        vkMapMemory(vk.device, v->readback_memory, 0, VK_WHOLE_SIZE, 0, &v->mapped) != VK_SUCCESS) {
        v->mapped = NULL;
        return false;
    }
    v->readback_coherent = (vk.memory.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    v->width = width;
    v->height = height;
    return true;
}

// View

VkView *vkview_create(const Scene *scene) {
    if (!context_acquire()) {
        return NULL;
    }
    VkView *v = calloc(1, sizeof(*v));
    if (!v) {
        context_unref();
        return NULL;
    }
    VkCommandBufferAllocateInfo cmd_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = vk.pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    VkFenceCreateInfo fence_info = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (vkAllocateCommandBuffers(vk.device, &cmd_info, &v->cmd) != VK_SUCCESS ||
        vkCreateFence(vk.device, &fence_info, NULL, &v->fence) != VK_SUCCESS ||
        !view_upload(v, scene)) {
        fprintf(stderr, "gui: falha ao enviar a cena para a GPU\n");
        vkview_destroy(v);
        return NULL;
    }
    return v;
}

void vkview_destroy(VkView *v) {
    if (!v) {
        return;
    }
    // Every submit waits on its fence, so nothing of this view is still on the GPU.
    target_release(v);
    while (v->instances_len > 0) {
        instance_free(v, v->instances[--v->instances_len]); // frees each model with its last instance
    }
    free(v->instances);
    free(v->models);
    tex_release(&v->white);
    buf_release(&v->scene);
    if (v->pool) vkDestroyDescriptorPool(vk.device, v->pool, NULL);
    if (v->fence) vkDestroyFence(vk.device, v->fence, NULL);
    if (v->cmd) vkFreeCommandBuffers(vk.device, vk.pool, 1, &v->cmd);
    free(v);
    context_unref();
}

bool vkview_render(VkView *v, int width, int height, double seconds, uint32_t clear, uint8_t *dst, int stride) {
    if (width <= 0 || height <= 0) {
        return false;
    }
    if (v->width != width || v->height != height) {
        target_release(v);
        if (!target_create(v, width, height)) {
            target_release(v);
            return false;
        }
    }

    v->clock = seconds;
    for (uint32_t i = 0; i < v->instances_len; i++) {
        instance_animate(v->instances[i], seconds);
    }
    memcpy(v->scene.mapped, &v->uniform, sizeof(v->uniform));
    PushData push;
    float view[16], proj[16];
    float near_plane, far_plane;
    depth_range(v, &near_plane, &far_plane);
    look_at(view, v->eye, v->target);
    perspective(proj, v->fov, (float)width / (float)height, near_plane, far_plane);
    mat_mul(push.view_proj, proj, view);

    VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    if (vkBeginCommandBuffer(v->cmd, &begin) != VK_SUCCESS) {
        return false;
    }

    // Premultiplied, like the Cairo/D2D surface it lands on.
    float a = (float)(clear & 0xFF) / 255.0f;
    VkClearValue clears[2] = {
        { .color = { {
            (float)((clear >> 24) & 0xFF) / 255.0f * a,
            (float)((clear >> 16) & 0xFF) / 255.0f * a,
            (float)((clear >> 8) & 0xFF) / 255.0f * a,
            a,
        } } },
        { .depthStencil = { 1.0f, 0 } },
    };
    VkRenderPassBeginInfo pass = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = vk.pass,
        .framebuffer = v->framebuffer,
        .renderArea = { { 0, 0 }, { (uint32_t)width, (uint32_t)height } },
        .clearValueCount = 2,
        .pClearValues = clears,
    };
    vkCmdBeginRenderPass(v->cmd, &pass, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(v->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.pipeline);
    VkViewport viewport = { 0, 0, (float)width, (float)height, 0, 1 };
    VkRect2D scissor = { { 0, 0 }, { (uint32_t)width, (uint32_t)height } };
    vkCmdSetViewport(v->cmd, 0, 1, &viewport);
    vkCmdSetScissor(v->cmd, 0, 1, &scissor);

    for (uint32_t i = 0; i < v->instances_len; i++) {
        GpuInstance *inst = v->instances[i];
        GpuModel *g = inst->model;
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(v->cmd, 0, 1, &g->vertices.buffer, &offset);
        vkCmdBindIndexBuffer(v->cmd, g->indices.buffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdBindDescriptorSets(v->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.layout, 0, 1, &inst->set, 0, NULL);
        for (uint32_t d = 0; d < g->draw_count; d++) {
            const ModelDraw *draw = &g->draws[d];
            const Tex *tex = draw->texture >= 0 && (uint32_t)draw->texture < g->texture_count
                ? &g->textures[draw->texture] : &v->white;
            vkCmdBindDescriptorSets(v->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.layout, 1, 1, &tex->set, 0, NULL);
            memcpy(push.color, draw->color, sizeof(push.color));
            vkCmdPushConstants(v->cmd, vk.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(push), &push);
            vkCmdDrawIndexed(v->cmd, draw->index_count, 1, draw->first_index, 0, 0);
        }
    }
    vkCmdEndRenderPass(v->cmd);

    VkBufferImageCopy region = {
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageExtent = { (uint32_t)width, (uint32_t)height, 1 },
    };
    vkCmdCopyImageToBuffer(v->cmd, v->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, v->readback, 1, &region);
    VkBufferMemoryBarrier to_host = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = v->readback,
        .size = VK_WHOLE_SIZE,
    };
    vkCmdPipelineBarrier(v->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                         0, NULL, 1, &to_host, 0, NULL);
    // shortcut: waits for the GPU on the UI thread; move rendering to its own thread if frames get heavy.
    if (vkEndCommandBuffer(v->cmd) != VK_SUCCESS || !submit_and_wait(v)) {
        return false;
    }

    if (!v->readback_coherent) {
        VkMappedMemoryRange range = {
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
            .memory = v->readback_memory,
            .size = VK_WHOLE_SIZE,
        };
        vkInvalidateMappedMemoryRanges(vk.device, 1, &range);
    }
    const uint8_t *src = v->mapped;
    size_t row = (size_t)width * 4;
    for (int y = 0; y < height; y++) {
        memcpy(dst + (size_t)y * (size_t)stride, src + (size_t)y * row, row);
    }
    return true;
}
