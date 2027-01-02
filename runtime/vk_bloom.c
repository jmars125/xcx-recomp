// The bloom held steady under a temporal upscaler (DLSS, FSR: vk_upscale.c).
// The upscaler has the scene drawn moved by part of a pixel, another part each frame. The game makes its bloom from
// that picture: the bright pass shrinks the scene to a quarter of its size with four samples per texel, which lie two
// pixels from the texel's center and so never read the two middle rows and columns of its 4x4 pixels, and then
// brightens what is bright more than in proportion. How much of a thin bright bar it catches depends on the row the bar
// falls on, so the glow of distant lamps flickered with the offset. Two steps hold it still, on frames drawn with an
// offset only:
// - vk_exec_draw.c draws the bright pass four times (bright_copy, bright_again), its samples moved by the frame's
//   offset, so they read the same places of the scene, and by another few pixels each time, so that no thin bar lies
//   between them.
// - Here the bright picture is averaged over the offset's cycle (shaders/bloom_steady.comp) as the next pass begins,
//   before the game's blurs read it: the pixels a bar covers still change with the offset, and as the camera moves. The
//   average follows the camera: each texel takes it from where its place in the scene was last frame.
// Without an upscaler nothing here runs and the game's bloom is untouched. All of it runs on the render thread.
#include <string.h>

#include "bloom_steady_spv.h"
#include "cfg.h"
#include "host.h"
#include "vk.h"
#include "vk_exec.h"
#include "vk_upscale.h"

static struct {
    VkExecTarget bright;   // the bright pass's target, from its draw to the next pass
    int pending;
    float j[2];            // the frame's offset, scene pixels
    float share;           // this frame's share of the average
    uint64_t serial, last; // presents so far; the one the average was last updated in
    uint64_t frames, starts;   // frames here, those that started over
    int tried;
    PFN_vkCmdPushDescriptorSetKHR push;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout layout;
    VkPipeline pipe;
    VkSampler samp;
    VkImage img[2];        // the average, written in turn
    VmaAllocation mem[2];
    VkImageView view[2];
    int cur;               // which one holds it
    uint32_t w, h, failed_w, failed_h;
} S;

typedef struct {
    float m[16];    // this frame's clip space to last frame's, rows
    float j[2];     // the frame's offset, scene pixels
    float share;
} Push;

static void full_barrier(VkCommandBuffer cb) {
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                           .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                           .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
                           .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                           .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    vkCmdPipelineBarrier2(cb, &di);
}

static int init(void) {
    if (S.tried) return S.pipe != VK_NULL_HANDLE;
    S.tried = 1;
    VkCtx *c = vk_ctx();
    S.push = vk_pipeline_push_fn();
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(c->phys, VK_FORMAT_B10G11R11_UFLOAT_PACK32, &fp);
    if (!S.push || !(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT)) goto fail;
    VkDescriptorSetLayoutBinding b[4];
    for (uint32_t i = 0; i < 4; i++)
        b[i] = (VkDescriptorSetLayoutBinding){i, i == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                        : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                              1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                           .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
                                           .bindingCount = 4, .pBindings = b};
    if (vkCreateDescriptorSetLayout(c->device, &dci, NULL, &S.dsl) != VK_SUCCESS) goto fail;
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                     .pSetLayouts = &S.dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
    if (vkCreatePipelineLayout(c->device, &li, NULL, &S.layout) != VK_SUCCESS) goto fail;
    VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR,
                              .minFilter = VK_FILTER_LINEAR, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    if (vkCreateSampler(c->device, &si, NULL, &S.samp) != VK_SUCCESS) goto fail;
    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                   .codeSize = sizeof bloom_steady_spv, .pCode = bloom_steady_spv};
    VkShaderModule m = VK_NULL_HANDLE;
    if (vkCreateShaderModule(c->device, &mi, NULL, &m) != VK_SUCCESS) goto fail;
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"},
                                      .layout = S.layout};
    if (vkCreateComputePipelines(c->device, VK_NULL_HANDLE, 1, &ci, NULL, &S.pipe) != VK_SUCCESS)
        S.pipe = VK_NULL_HANDLE;
    vkDestroyShaderModule(c->device, m, NULL);
    if (S.pipe) return 1;
fail:
    rt_log("bloom: the averaging could not be set up: distant lamps may flicker under the upscaler");
    if (S.samp) vkDestroySampler(c->device, S.samp, NULL);
    if (S.layout) vkDestroyPipelineLayout(c->device, S.layout, NULL);
    if (S.dsl) vkDestroyDescriptorSetLayout(c->device, S.dsl, NULL);
    S.samp = VK_NULL_HANDLE, S.layout = VK_NULL_HANDLE, S.dsl = VK_NULL_HANDLE;
    return 0;
}

static void images_free(void) {
    for (int i = 0; i < 2; i++) {
        if (S.view[i]) vk_defer_view(S.view[i]);
        if (S.img[i]) vk_defer_image(S.img[i], S.mem[i]);
        S.view[i] = VK_NULL_HANDLE, S.img[i] = VK_NULL_HANDLE;
    }
    S.w = S.h = 0, S.last = 0;
}

static int images_for(VkCommandBuffer cb, uint32_t w, uint32_t h) {
    if (S.w == w && S.h == h) return 1;
    if (S.failed_w == w && S.failed_h == h) return 0;
    images_free();
    VkCtx *c = vk_ctx();
    VkImageMemoryBarrier2 ib[2];
    for (int i = 0; i < 2; i++) {
        VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                                .format = VK_FORMAT_R16G16B16A16_SFLOAT, .extent = {w, h, 1}, .mipLevels = 1,
                                .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                                .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                                         VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
        VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
        if (vmaCreateImage(c->vma, &ii, &ai, &S.img[i], &S.mem[i], NULL) != VK_SUCCESS) {
            S.img[i] = VK_NULL_HANDLE;
            goto fail;
        }
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = S.img[i],
                                    .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = ii.format,
                                    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        if (vkCreateImageView(c->device, &vi, NULL, &S.view[i]) != VK_SUCCESS) {
            S.view[i] = VK_NULL_HANDLE;
            goto fail;
        }
        ib[i] = (VkImageMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                        .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                        .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                        .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                                        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = S.img[i],
                                        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    }
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 2,
                           .pImageMemoryBarriers = ib};
    vkCmdPipelineBarrier2(cb, &di);
    S.w = w, S.h = h;
    rt_log("bloom: averaged at %ux%u while the upscaler runs", w, h);
    return 1;
fail:
    images_free();
    S.failed_w = w, S.failed_h = h;
    rt_log("bloom: no images of %ux%u for the averaging: distant lamps may flicker under the upscaler", w, h);
    return 0;
}

// The frame's offset in scene pixels for the bright pass's samples; 0: no offset this frame, leave the draw alone.
int vk_bloom_offset(float j[2]) {
    static int off = -1;
    if (off < 0) off = !rt_knob("BLOOM_STEADY", "1");   // XCX_BLOOM_STEADY=0: the game's bloom as it is (test)
    uint32_t phases;
    if (off || !vk_upscale_jitter(j, &phases)) return 0;
    S.share = 2.0f / (float)phases;
    S.j[0] = j[0], S.j[1] = j[1];
    return 1;
}

// The bright pass was drawn with its samples moved: average its target once the pass is over.
void vk_bloom_drawn(VkExec *ex) {
    const VkExecTarget *t = &ex->color[0];
    if (!t->image || t->is3d || t->samples > 1 || t->format != VK_FORMAT_B10G11R11_UFLOAT_PACK32) return;
    S.bright = *t, S.pending = 1;
}

// Each pass begin, before any of the pass is recorded (vk_exec.c vk_exec_pass_begin).
void vk_bloom_pass(VkExec *ex) {
    if (!S.pending) return;
    S.pending = 0;
    const VkExecTarget *t = &S.bright;
    if (S.last && S.last == S.serial) return;   // a second view in the frame: the average is the first one's
    if (!init()) return;
    vk_exec_barrier(ex);
    if (!images_for(ex->cb, t->width, t->height)) return;
    VkImageView tv = vk_exec_target_view(t->img, t->format, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_ASPECT_COLOR_BIT, t->level,
                                         t->base_layer, 1, 0);
    if (!tv) return;
    int to = !S.cur;
    Push pc = {.j = {S.j[0], S.j[1]}, .share = S.share};
    VkImageView zv = VK_NULL_HANDLE;
    // not after a frame without it, nor without both frames' cameras
    int go = S.last && S.serial - S.last <= 1 && vk_upscale_reproject(pc.m, &zv);
    if (!go) pc.share = 1.0f, zv = tv;   // the shader reads no depth then
    VkDescriptorImageInfo ii[4] = {{S.samp, tv, VK_IMAGE_LAYOUT_GENERAL},
                                   {S.samp, S.view[S.cur], VK_IMAGE_LAYOUT_GENERAL},
                                   {VK_NULL_HANDLE, S.view[to], VK_IMAGE_LAYOUT_GENERAL},
                                   {S.samp, zv, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet wr[4];
    for (uint32_t i = 0; i < 4; i++)
        wr[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = i,
                                       .descriptorCount = 1,
                                       .descriptorType = i == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                                : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                       .pImageInfo = &ii[i]};
    vkCmdBindPipeline(ex->cb, VK_PIPELINE_BIND_POINT_COMPUTE, S.pipe);
    rec_push(S.push, ex->cb, VK_PIPELINE_BIND_POINT_COMPUTE, S.layout, 0, 4, wr);
    vkCmdPushConstants(ex->cb, S.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc);
    vkCmdDispatch(ex->cb, (S.w + 7) / 8, (S.h + 7) / 8, 1);
    full_barrier(ex->cb);
    VkImageBlit r = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                     .srcOffsets = {{0, 0, 0}, {(int32_t)S.w, (int32_t)S.h, 1}},
                     .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, t->level, t->base_layer, 1},
                     .dstOffsets = {{0, 0, 0}, {(int32_t)S.w, (int32_t)S.h, 1}}};
    vkCmdBlitImage(ex->cb, S.img[to], VK_IMAGE_LAYOUT_GENERAL, t->image, VK_IMAGE_LAYOUT_GENERAL, 1, &r,
                   VK_FILTER_NEAREST);
    full_barrier(ex->cb);
    ex->recorded += 6;
    vk_exec_draw_new_cb();   // our compute pipeline and descriptors: the next draw binds everything again
    S.cur = to, S.last = S.serial;
    S.starts += !go;
    if (++S.frames == 300 || S.frames % 3600 == 0)
        rt_log("bloom: %llu frames held steady, %llu of them starting over", (unsigned long long)S.frames,
               (unsigned long long)S.starts);
}

void vk_bloom_frame(void) {   // every present, in replay order
    S.serial++;
    S.pending = 0;
    if (S.w && S.serial - S.last > 300) images_free();   // the upscaler is off, or no scene for a while
}
