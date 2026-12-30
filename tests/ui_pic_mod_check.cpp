// ui_pic_mod of runtime/ui/ui_pieces.cpp for tests/ui_pic_mod_test.py, which writes the PNG files: which pieces are read
// from mods/<mod>/art/, and that a missing or bad one draws nothing. Nothing is uploaded: Vulkan and Dear ImGui are
// stand-ins. argv[1]: the mods folder. Prints "ok" and exits 0.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#define VK(f) static PFN_##f f;
VK(vkGetPhysicalDeviceMemoryProperties) VK(vkDestroyImageView) VK(vkDestroyImage) VK(vkCreateImage) VK(vkGetImageMemoryRequirements)
VK(vkAllocateMemory) VK(vkBindImageMemory) VK(vkCreateBuffer) VK(vkGetBufferMemoryRequirements) VK(vkBindBufferMemory) VK(vkMapMemory)
VK(vkUnmapMemory) VK(vkCreateCommandPool) VK(vkAllocateCommandBuffers) VK(vkBeginCommandBuffer) VK(vkCmdPipelineBarrier)
VK(vkCmdCopyBufferToImage) VK(vkEndCommandBuffer) VK(vkCreateFence) VK(vkQueueSubmit) VK(vkWaitForFences) VK(vkCreateImageView)
VK(vkDestroyFence) VK(vkDestroyCommandPool) VK(vkDestroyBuffer) VK(vkFreeMemory) VK(vkCreateSampler) VK(vkDestroySampler)
VK(vkDestroyPipeline) VK(vkCreateShaderModule) VK(vkCreateGraphicsPipelines) VK(vkDestroyShaderModule) VK(vkCmdBindPipeline)
#include "../runtime/ui/ui_pieces.cpp"
#include <stdarg.h>

static const char *root;
extern "C" {
const char *romfs_mods_dir(void) { return root; }
void rt_log(const char *, ...) {}
void vk_queue_lock(void) {}
void vk_queue_unlock(void) {}
int plat_exe_path(char *, size_t) { return 0; }
void plat_file_mkdir_p(const char *) {}                                    // mod_zip.c links them for zip files it never writes here
int plat_file_write(const char *, const void *, size_t) { return 0; }
}
void ImDrawList::AddImage(ImTextureID, const ImVec2 &, const ImVec2 &, const ImVec2 &, const ImVec2 &, ImU32) {}
void ImDrawList::AddCallback(ImDrawCallback, void *, size_t) {}
ImGuiPlatformIO &ImGui::GetPlatformIO() { abort(); }
VkDescriptorSet ImGui_ImplVulkan_AddTexture(VkSampler, VkImageView, VkImageLayout) { return VK_NULL_HANDLE; }
void ImGui_ImplVulkan_RemoveTexture(VkDescriptorSet) {}

static int wrong;
#define WANT(x) do { if (!(x)) printf("line %d: %s\n", __LINE__, #x), wrong++; } while (0)

static int load(const char *mod, const char *name, Pending out[3]) {
    const int pic = ui_pic_mod(mod, name);
    return pic < 0 ? -1 : load_png(pic, out);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    root = argv[1];
    Pending p[3];
    WANT(load("example", "one", p) == 1 && p[0].w == 3 && p[0].h == 2 && !memcmp(p[0].data, "\x01\x02\x03\x04", 4));
    WANT(load("example", "bar", p) == 3 && p[0].w == 1 && p[1].w == 2 && p[2].w == 4);   // left, right, middle
    static const char *const bad[] = {"missing", "half", "end", "big", "deep", "torn", "text", "empty", "headless"};
    for (const char *name : bad) {
        if (load("example", name, p) != 0) printf("%s: ", name), wrong++;
    }
    WANT(load("no-such-mod", "one", p) == 0);
    WANT(load_png(ui_pic_png("shipped"), p) == 1 && load("example", "shipped", p) == 0);   // a piece built into the exe is no mod's
    for (const char *name : {"", "../one", "a/b", "A", "one.png"}) WANT(ui_pic_mod("example", name) == -1);
    for (const char *mod : {"", "..", "a/b", "a\\b", "C:"}) WANT(ui_pic_mod(mod, "one") == -1);
    const char *id64 = "m234567890123456789012345678901234567890123456789012345678901234";   // the longest id, and one more
    WANT(strlen(id64) == 64 && ui_pic_mod(id64, "one") >= 0 && ui_pic_mod("m2345678901234567890123456789012345678901234567890123456789012345", "one") == -1);
    WANT(ui_pic_mod(NULL, "one") == -1 && ui_pic_mod("example", NULL) == -1);
    const int one = ui_pic_mod("example", "one"), gone = ui_pic_mod("example", "missing");
    WANT(one == ui_pic_mod("example", "one") && one != ui_pic_png("one"));
    root = NULL;             // no mods folder
    WANT(load_png(one, p) == 0);
    if (!wrong) puts("ok");
    return wrong != 0;
}
