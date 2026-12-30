// Draws the arcs of Target Lines (the mod target-lines) into the game's own picture, over the scene and under the game's interface,
// so a speech bubble, a damage number or a name covers an arc and not the other way round.
//
// Where: the game draws its whole interface into the window image it presents, after the one draw that brings the
// scene there (vk_exec_draw.c, "the scene's draw into the window image"; the same draw XCX_HIDE_UI keeps). The arcs go
// in as the next draw into that image begins, inside its pass, over the part of it the scene went to. At that point the
// frame's scene is drawn, so its camera (scene_camera.c) is this frame's own; where the fighters are is read from the
// game's memory now, which can be a frame ahead of the picture. A frame without the scene's draw (a movie, a full-screen
// menu) or without any interface (the game hides it) gets no arcs. DLSS, FSR 1 and HDR10 output take the arcs as they
// take the interface.
//
// Off: one test a draw, and one read of the setting a frame.
#include <string.h>

#include "line_frag_spv.h"
#include "line_vert_spv.h"
#include "host.h"
#include "platform/platform.h"
#include "scene_camera.h"
#include "target_arcs.h"
#include "target_lines.h"
#include "vk.h"
#include "vk_exec.h"

int vk_lines_on;   // the setting, read at each present: vk_exec_draw.c asks vk_lines_draw only then

// The thread that prepares the draws keeps all of this; the presents run on it too, in order (vk_backend.c).
enum { WINDOWS = 4 };
static struct {
    struct { VkImage image; uint64_t frame; } win[WINDOWS];   // the images presented last
    uint64_t frame;                                           // presents so far
    int live;                                                 // this frame may have arcs
    int scene, done;                                          // the scene is in the window image; nothing more to do
    VkViewport at;                                            // where in it the scene is
    VkPipelineLayout layout;
    VkPipeline pipe;
    VkFormat color, depth, stencil;                           // pipe's
    int failed;                                               // no pipeline: off for good
} K;

void vk_lines_frame(VkImage presented) {
    K.frame++;
    int k = 0;
    for (int i = 0; i < WINDOWS; i++) {
        if (K.win[i].image == presented) { k = i; break; }
        if (K.win[i].frame < K.win[k].frame) k = i;
    }
    K.win[k].image = presented, K.win[k].frame = K.frame;
    vk_lines_on = rt_target_lines_mode() != 0 && !K.failed;
    K.live = vk_lines_on && (rt_target_lines_live() || target_arcs_fading(plat_now_ns()));
    if (K.live) scene_camera_want_now();   // the capture runs while arcs can show and lapses a second after
    // With the setting on, the first frame with an interface makes the pipeline, before any fight needs it.
    K.scene = 0, K.done = !K.live && K.pipe;
}

// An image of the last few presents. The images take turns, so one not presented for that long is no window image any
// more (its handle may be another image's by now).
static int is_window(VkImage image) {
    for (int i = 0; i < WINDOWS; i++)
        if (K.win[i].image == image && K.win[i].frame && K.frame - K.win[i].frame < 2 * WINDOWS) return 1;
    return 0;
}

static VkShaderModule module(const uint32_t *code, size_t size) {
    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
    VkShaderModule m = VK_NULL_HANDLE;
    return vkCreateShaderModule(vk_ctx()->device, &mi, NULL, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

static void pipe_gone(void *p) { vkDestroyPipeline(vk_ctx()->device, (VkPipeline)p, NULL); }

// The pipeline for the open pass: one color target (the window image), with or without a depth buffer beside it.
static int pipeline(VkExec *ex) {
    if (K.pipe && K.color == ex->pass_color[0] && K.depth == ex->pass_depth && K.stencil == ex->pass_stencil) return 1;
    VkDevice dev = vk_ctx()->device;
    if (K.pipe) vk_completion_add(ex->fence, pipe_gone, (void *)K.pipe), K.pipe = VK_NULL_HANDLE;
    if (!K.layout) {
        VkPushConstantRange pr = {VK_SHADER_STAGE_VERTEX_BIT, 0, 8};
        VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                         .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
        if (vkCreatePipelineLayout(dev, &li, NULL, &K.layout) != VK_SUCCESS) K.layout = VK_NULL_HANDLE;
    }
    VkShaderModule vs = module(line_vert_spv, sizeof line_vert_spv), fs = module(line_frag_spv, sizeof line_frag_spv);
    VkPipelineShaderStageCreateInfo st[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs,
         .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs,
         .pName = "main"}};
    VkVertexInputBindingDescription vb = {0, sizeof(TargetArcVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription va[3] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(TargetArcVertex, x)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(TargetArcVertex, across)},
        {2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(TargetArcVertex, rgba)}};
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                               .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &vb,
                                               .vertexAttributeDescriptionCount = 3, .pVertexAttributeDescriptions = va};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                 .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                 .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineDepthStencilStateCreateInfo zs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState ba = {   // the picture's alpha stays as it is
        .blendEnable = VK_TRUE, .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO, .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT};
    VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                              .attachmentCount = 1, .pAttachments = &ba};
    // with count, as the replay's own draws set them: the recorder thread has a packet for these (vk_rec.h)
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT};
    VkPipelineDynamicStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                           .dynamicStateCount = 2, .pDynamicStates = dyn};
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                        .colorAttachmentCount = 1, .pColorAttachmentFormats = &ex->pass_color[0],
                                        .depthAttachmentFormat = ex->pass_depth,
                                        .stencilAttachmentFormat = ex->pass_stencil};
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri,
                                       .stageCount = 2, .pStages = st, .pVertexInputState = &vi,
                                       .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs,
                                       .pMultisampleState = &ms, .pDepthStencilState = &zs, .pColorBlendState = &cb,
                                       .pDynamicState = &ds, .layout = K.layout};
    VkResult r = vs && fs && K.layout ? vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gi, NULL, &K.pipe)
                                      : VK_ERROR_UNKNOWN;
    if (vs) vkDestroyShaderModule(dev, vs, NULL);
    if (fs) vkDestroyShaderModule(dev, fs, NULL);
    if (r != VK_SUCCESS) {
        K.pipe = VK_NULL_HANDLE, K.failed = 1;
        rt_log("target lines: their pipeline could not be created (%d): no lines are drawn", (int)r);
        return 0;
    }
    K.color = ex->pass_color[0], K.depth = ex->pass_depth, K.stencil = ex->pass_stencil;
    rt_log("target lines: ready to draw into the game's picture (%ux%u, format %d, depth %d)", ex->pass_w, ex->pass_h,
           (int)K.color, (int)K.depth);
    return 1;
}

// Before a draw that is about to be recorded in the open pass, none of it recorded yet.
void vk_lines_draw(VkExec *ex) {
    if (K.done || !ex->color[0].image || !is_window(ex->color[0].image)) return;
    if (!K.scene) {   // the frame's first draw there: the scene's, or a frame without one
        if (!vk_exec_scene_draw(ex)) { K.done = 1; return; }
        K.scene = 1, K.at = (VkViewport){0, 0, (float)ex->pass_w, (float)ex->pass_h, 0, 1};
        if (ex->has_vp && ex->vp[0][2] >= 1 && ex->vp[0][3] >= 1)
            K.at.x = ex->vp[0][0], K.at.y = ex->vp[0][1], K.at.width = ex->vp[0][2], K.at.height = ex->vp[0][3];
        return;
    }
    K.done = 1;
    if (ex->pass_ncolor != 1 || ex->pass_samples != 1 || !pipeline(ex)) return;
    float m[24];
    if (!K.live || !scene_camera_now(m)) return;
    const uint64_t now = plat_now_ns();
    static RtTargetLine L[TARGET_ARCS_MAX];
    static TargetArcVertex v[TARGET_ARCS_VERTICES];
    const int n = rt_target_lines(rt_target_lines_mode(), L, TARGET_ARCS_MAX);
    static int told;
    if (n == TARGET_ARCS_MAX && !told)
        told = 1, rt_log("target lines: %d arcs at once, the most it draws; any more are not drawn", TARGET_ARCS_MAX);
    const int nv = target_arcs(L, n, m, K.at.width, K.at.height, now, v);
    if (!nv) return;
    VkBuffer b;
    VkDeviceSize o;
    memcpy(vk_exec_scratch(ex, (uint64_t)nv * sizeof v[0], &b, &o), v, (size_t)nv * sizeof v[0]);
    VkCommandBuffer cb = ex->cb;
    const VkRect2D sc = {{0, 0}, {ex->pass_w, ex->pass_h}};
    const float px[2] = {2.0f / K.at.width, 2.0f / K.at.height};
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, K.pipe);
    vkCmdSetViewportWithCount(cb, 1, &K.at);
    vkCmdSetScissorWithCount(cb, 1, &sc);
    vkCmdPushConstants(cb, K.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof px, px);
    vkCmdBindVertexBuffers2(cb, 0, 1, &b, &o, NULL, NULL);
    vkCmdDraw(cb, (uint32_t)nv, 1, 0, 0);
    ex->recorded += 6;
    vk_exec_draw_new_cb();   // the game's draw binds everything again
    ex->dirty = VK_EXEC_DIRTY_ALL;
}
