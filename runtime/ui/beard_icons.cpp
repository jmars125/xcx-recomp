// The pictures on the Mustache and Beard grids: reads <profile>/facial-hair-icons.bin and puts it on the GPU as one texture
// for the overlay (ui/menu.cpp, beard_labels_draw). See beard_icons.h for the file.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"
#include "backends/imgui_impl_vulkan.h"
#include "ui/beard_icons.h"

// host.h and vk.h pull in cpu.h, which is C only: the functions used from them, as declared there.
extern "C" {
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void vk_queue_lock(void);
void vk_queue_unlock(void);
const char *avatar_beard_icons_path(void);   // runtime/avatar_beard.c
uint8_t *plat_file_read(const char *path, uint64_t *size);   // platform/platform.h: malloc'd bytes, NULL when unreadable
}

static int g_state;          // 0 not tried, 1 texture ready, -1 no file or no texture
static VkDevice g_dev;
static VkImage g_img;
static VkDeviceMemory g_mem;
static VkImageView g_view;
static VkSampler g_smp;
static VkDescriptorSet g_ds;
static uint32_t g_tile, g_cols, g_rows;

static uint32_t mem_type(VkPhysicalDevice pd, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    return 0xffffffffu;
}

static int is_srgb(VkFormat f) {
    return f == VK_FORMAT_B8G8R8A8_SRGB || f == VK_FORMAT_R8G8B8A8_SRGB || f == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
}

extern "C" void beard_icons_release(void) {
    if (g_state != 1 || !g_dev) { g_state = 0; return; }
    if (g_ds) ImGui_ImplVulkan_RemoveTexture(g_ds);
    if (g_smp) vkDestroySampler(g_dev, g_smp, nullptr);
    if (g_view) vkDestroyImageView(g_dev, g_view, nullptr);
    if (g_img) vkDestroyImage(g_dev, g_img, nullptr);
    if (g_mem) vkFreeMemory(g_dev, g_mem, nullptr);
    g_ds = nullptr; g_smp = VK_NULL_HANDLE; g_view = VK_NULL_HANDLE; g_img = VK_NULL_HANDLE; g_mem = VK_NULL_HANDLE;
    g_state = 0;
}

static int upload(const MenuTarget *t, const uint8_t *px, uint32_t w, uint32_t h) {
    VkDevice d = t->device;
    VkDeviceSize bytes = (VkDeviceSize)w * h * 4;
    VkImageCreateInfo ic = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ic.imageType = VK_IMAGE_TYPE_2D;
    ic.format = is_srgb(t->format) ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    ic.extent = {w, h, 1};
    ic.mipLevels = 1; ic.arrayLayers = 1;
    ic.samples = VK_SAMPLE_COUNT_1_BIT;
    ic.tiling = VK_IMAGE_TILING_OPTIMAL;
    ic.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ic.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(d, &ic, nullptr, &g_img) != VK_SUCCESS) return 0;
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(d, g_img, &mr);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = mem_type(t->phys, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == 0xffffffffu || vkAllocateMemory(d, &ai, nullptr, &g_mem) != VK_SUCCESS) return 0;
    vkBindImageMemory(d, g_img, g_mem, 0);

    VkBuffer sb = VK_NULL_HANDLE;
    VkDeviceMemory sm = VK_NULL_HANDLE;
    VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bc.size = bytes; bc.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT; bc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    int ok = 0;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    do {
        if (vkCreateBuffer(d, &bc, nullptr, &sb) != VK_SUCCESS) break;
        vkGetBufferMemoryRequirements(d, sb, &mr);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = mem_type(t->phys, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (ai.memoryTypeIndex == 0xffffffffu || vkAllocateMemory(d, &ai, nullptr, &sm) != VK_SUCCESS) break;
        vkBindBufferMemory(d, sb, sm, 0);
        void *map = nullptr;
        if (vkMapMemory(d, sm, 0, bytes, 0, &map) != VK_SUCCESS) break;
        memcpy(map, px, (size_t)bytes);
        vkUnmapMemory(d, sm);

        VkCommandPoolCreateInfo pc = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.queueFamilyIndex = t->queue_family;
        pc.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        if (vkCreateCommandPool(d, &pc, nullptr, &pool) != VK_SUCCESS) break;
        VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool = pool; ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ca.commandBufferCount = 1;
        VkCommandBuffer cb;
        if (vkAllocateCommandBuffers(d, &ca, &cb) != VK_SUCCESS) break;
        VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cb, &bi);
        VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = g_img;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy bic = {};
        bic.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bic.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(cb, sb, g_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        vkEndCommandBuffer(cb);
        VkFenceCreateInfo fc = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateFence(d, &fc, nullptr, &fence) != VK_SUCCESS) break;
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1; si.pCommandBuffers = &cb;
        vk_queue_lock();
        VkResult r = vkQueueSubmit(t->queue, 1, &si, fence);
        vk_queue_unlock();
        if (r != VK_SUCCESS || vkWaitForFences(d, 1, &fence, VK_TRUE, 5000000000ull) != VK_SUCCESS) break;
        ok = 1;
    } while (0);
    if (fence) vkDestroyFence(d, fence, nullptr);
    if (pool) vkDestroyCommandPool(d, pool, nullptr);
    if (sb) vkDestroyBuffer(d, sb, nullptr);
    if (sm) vkFreeMemory(d, sm, nullptr);
    if (!ok) return 0;

    VkImageViewCreateInfo vc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vc.image = g_img; vc.viewType = VK_IMAGE_VIEW_TYPE_2D; vc.format = ic.format;
    vc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(d, &vc, nullptr, &g_view) != VK_SUCCESS) return 0;
    VkSamplerCreateInfo sc = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sc.magFilter = sc.minFilter = VK_FILTER_LINEAR;
    sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sc.addressModeU = sc.addressModeV = sc.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sc.maxLod = 1.0f;
    if (vkCreateSampler(d, &sc, nullptr, &g_smp) != VK_SUCCESS) return 0;
    g_ds = ImGui_ImplVulkan_AddTexture(g_smp, g_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return g_ds != nullptr;
}

static void load(const MenuTarget *t) {
    g_state = -1;
    const char *path = avatar_beard_icons_path();
    if (!path) return;
    uint64_t size = 0;
    uint8_t *f = plat_file_read(path, &size);
    if (!f) return;
    uint32_t hdr[4];
    if (size >= 16) memcpy(hdr, f, 16);
    uint64_t need = 0;
    if (size >= 16 && !memcmp(f, "XFIC", 4) && hdr[1] >= 8 && hdr[1] <= 1024 && hdr[2] >= 1 && hdr[2] <= 64 && hdr[3] >= 1 && hdr[3] <= 64)
        need = 16 + (uint64_t)hdr[1] * hdr[2] * hdr[1] * hdr[3] * 4;
    if (!need || size < need) {
        rt_log("facial hair icons: %s is not a usable icon file", path);
        free(f);
        return;
    }
    g_dev = t->device;
    g_tile = hdr[1]; g_cols = hdr[2]; g_rows = hdr[3];
    if (upload(t, f + 16, g_cols * g_tile, g_rows * g_tile)) {
        g_state = 1;
        rt_log("facial hair icons: %u x %u pictures of %u px from %s", g_cols, g_rows, g_tile, path);
    } else {
        rt_log("facial hair icons: the picture file could not be put on the GPU");
        g_state = 1;   // release whatever was made, then stay off
        beard_icons_release();
        g_state = -1;
    }
    free(f);
}

extern "C" int beard_icon_get(const MenuTarget *t, int face, int kind, int style, uint64_t *tex, float uv[4]) {
    if (g_state == 0) load(t);
    if (g_state != 1) return 0;
    int col = kind ? 3 + style : style - 1;
    if (face < 0 || (uint32_t)face >= g_rows || style < 1 || col < 0 || (uint32_t)col >= g_cols) return 0;
    float cw = 1.0f / (float)g_cols, ch = 1.0f / (float)g_rows;
    float hx = 0.5f / (float)(g_cols * g_tile), hy = 0.5f / (float)(g_rows * g_tile);   // half a texel in: no bleed from the next picture
    *tex = (uint64_t)(uintptr_t)g_ds;
    uv[0] = cw * (float)col + hx; uv[1] = ch * (float)face + hy;
    uv[2] = cw * (float)(col + 1) - hx; uv[3] = ch * (float)(face + 1) - hy;
    return 1;
}
