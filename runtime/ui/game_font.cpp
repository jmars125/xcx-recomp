// The game's own numeral font and icon sheets for our overlays (game_font.h): the Battle spoils panel, Feats, the mod catalog's tutorials
// and, the numerals, mods' boxes. The files are read from the player's game at run time; the port carries none of their content.
//
// numeric.wifnt ('LAFT'): a header, a hash table from codepoint to glyph, a glyph table of (codepoint u16, left u8,
// advance u8) and one texture: an R8 signed distance field, Tegra block-linear, with the 40-byte LBIM footer at the
// file's end. Glyph i sits in cell i of a grid of floor(sqrt(n)) columns and ceil(n / columns) rows that spans the
// whole texture (so a cell is width / columns by height / rows texels, not whole numbers). Inside its cell a glyph's
// pen position is `left` texels from the cell's left edge, and the pen then moves `advance` texels. The field is 0
// far outside, rises through about 128 at the outline and peaks inside the strokes; the game draws its outline and
// shadow from the lower values.
//
// The icon sheets, such as font_icon.wilay (button glyphs) and icon_item.wilay (item categories) ('LAHD'): the layout header of collect_sheets.c with a cell table
// at 0x1e8 (count, 0, columns, rows, 1/columns, 1/rows, 0x2c) and a 0x1c-byte record per cell from 0x214 (1, 1, uv
// width, uv height, u0, v0, u16 width, height). Its texture section (header word 0x24) has at +4 how many pictures there are and from
// +0x18 an entry of 12 bytes for each: a number, the distance to its data and the data's size, which here takes in the footer's page (the
// BC7 mips end before it).
#include "ui/game_font.h"
#include "bc7_dec.h"
#include <chrono>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "imgui_internal.h"
#include "backends/imgui_impl_vulkan.h"
extern "C" {
#include "nvn_obj.h"
#include "nvn_tex.h"
#include "rom_archive.h"
#include "input_glyphs.h"
int nvn_deswizzle(const nvn_texdesc *d, unsigned level, unsigned layer, const void *src_storage, void *dst_linear,
                  size_t dst_pitch);
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void vk_queue_lock(void);
void vk_queue_unlock(void);
}

static double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
static std::chrono::steady_clock::time_point font_t0;
static double font_add_ms;

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

// ---- the numeral font

// How the field becomes coverage: the edge value (a little under the field's middle, for the game's heavy look), the
// pen's tracking in texels (the advances include the glyphs' padding), and the digits' height as a share of the font
// size (Roboto's own digits are 0.61 of it). TRACK puts the digits' pitch at 0.86 of their height, as the game's HUD
// numbers measure.
static const float EDGE = 110.0f, TRACK = -4.5f, DIGIT_H = 0.64f;
// Roboto's ascent as a share of its ImGui size (hhea 1900 / (1900 + 500)): where the baseline sits in a line.
static const float ASCENT = 0.7917f;

// The large copies (game_font_large) sit at this codepoint + the character's own, in the private use area.
enum { LARGE_AT = 0xE100 };
static const char LARGE_SET[] = "0123456789,.-";
static float large_lead[128];   // per character: where its ink starts, as a share of the size

struct Pending { int rect; float cx, cy; float s; ImWchar large; };
static struct {
    uint8_t *field;        // the distance field, linear, w x h
    uint32_t w, h, cols;
    float cw, ch;
    Pending *g;
    int n;
    ImFont *font;
} F;

static void font_free(void) {
    free(F.field);
    free(F.g);
    memset(&F, 0, sizeof F);
}

// The field at (x, y) in texels, bilinear, clamped to the cell [x0, x1) x [y0, y1) so a neighbor never bleeds in.
static float field_at(float x, float y, float x0, float y0, float x1, float y1) {
    x -= 0.5f, y -= 0.5f;
    float lx = ceilf(x0), ly = ceilf(y0), hx = floorf(x1) - 1, hy = floorf(y1) - 1;
    x = x < lx ? lx : x > hx ? hx : x;
    y = y < ly ? ly : y > hy ? hy : y;
    int ix = (int)x, iy = (int)y;
    float fx = x - ix, fy = y - iy;
    int jx = ix + 1 < (int)F.w ? ix + 1 : ix, jy = iy + 1 < (int)F.h ? iy + 1 : iy;
    const uint8_t *r0 = F.field + (size_t)iy * F.w, *r1 = F.field + (size_t)jy * F.w;
    return (r0[ix] * (1 - fx) + r0[jx] * fx) * (1 - fy) + (r1[ix] * (1 - fx) + r1[jx] * fx) * fy;
}

ImFont *game_font_add(ImFontAtlas *fa, float px, const void *roboto_ttf, int roboto_size, const ImWchar *ranges) {
    font_free();
    font_t0 = std::chrono::steady_clock::now();
    size_t n = 0;
    uint8_t *d = rom_archive_file("ui/font/numeric.wifnt", &n);
    if (!d) {
        rt_log("game font: ui/font/numeric.wifnt not readable, the menu font stays");
        return NULL;
    }
    ImFont *font = NULL;
    do {
        if (n < 0x100 || memcmp(d, "LAFT", 4) || memcmp(d + n - 4, "LBIM", 4)) break;
        uint32_t gtab = rd32(d + 0x0c), count = rd32(d + 0x14), tex = rd32(d + 0x24), tsize = rd32(d + 0x28);
        const uint8_t *ft = d + n - 40;
        uint32_t w = rd32(ft + 8), h = rd32(ft + 12), fmt = rd32(ft + 24);
        if (!count || count > 4096 || (uint64_t)gtab + 4ull * count > tex || (uint64_t)tex + tsize > n || fmt != 1 ||
            !w || !h || w > 4096 || h > 4096)
            break;
        nvn_texdesc td;
        memset(&td, 0, sizeof td);
        td.target = 1, td.format = 1, td.width = w, td.height = h, td.depth = 1, td.levels = 1;   // 2D, R8
        nvn_texlayout L;
        nvn_tex_layout(&td, &L);
        if (L.size > tsize) break;
        F.field = (uint8_t *)malloc((size_t)w * h);
        F.g = (Pending *)calloc(count + sizeof LARGE_SET, sizeof *F.g);   // the large copies too
        if (!F.field || !F.g || nvn_deswizzle(&td, 0, 0, d + tex, F.field, w)) break;
        F.w = w, F.h = h;
        F.cols = (uint32_t)sqrt((double)count);
        while ((F.cols + 1) * (F.cols + 1) <= count) F.cols++;
        while (F.cols * F.cols > count) F.cols--;
        uint32_t rows = (count + F.cols - 1) / F.cols;
        F.cw = (float)w / F.cols, F.ch = (float)h / rows;
        if (F.cw < 2 || F.ch < 2) break;   // a sheet too small for its count (a damaged or changed file)
        // the scale from the digit '0': its ink height (field above the edge) is DIGIT_H of the font size, and its
        // lowest inked row is the baseline
        int zero = -1;
        for (uint32_t i = 0; i < count; i++)
            if (rd16(d + gtab + 4 * i) == '0') zero = (int)i;
        if (zero < 0) break;
        float zx = (zero % F.cols) * F.cw, zy = (zero / F.cols) * F.ch;
        int top = -1, bot = -1;
        for (int y = (int)zy; y < (int)(zy + F.ch); y++)
            for (int x = (int)zx; x < (int)(zx + F.cw); x++)
                if (F.field[(size_t)y * w + x] >= EDGE) {
                    if (top < 0) top = y;
                    bot = y;
                    break;
                }
        if (top < 0 || bot <= top) break;
        const float s = DIGIT_H * px / (float)(bot - top + 1), base = (float)(bot + 1) - zy;   // base: in the cell
        const int gw = (int)ceilf(F.cw * s) + 2, gh = (int)ceilf(F.ch * s) + 2;
        if (gw > 8 * px || gh > 8 * px) break;   // a glyph this big would fail the whole atlas, the menu's with it
        // Roboto underneath for what the game font lacks (the middle dot, Cyrillic); the custom glyphs are added after
        // the TTF's, and ImFont's lookup keeps the last glyph of a codepoint, so the game's win where both have one
        ImFontConfig fc;
        fc.FontDataOwnedByAtlas = false;
        font = fa->AddFontFromMemoryTTF((void *)roboto_ttf, roboto_size, px, &fc, ranges);
        if (!font) break;
        for (uint32_t i = 0; i < count; i++) {
            const uint8_t *e = d + gtab + 4 * i;
            uint16_t cp = rd16(e);
            float left = e[2], adv = e[3];
            Pending &p = F.g[F.n];
            p.cx = (i % F.cols) * F.cw, p.cy = (i / F.cols) * F.ch, p.s = s;
            p.rect = cp == 0x20 ? fa->AddCustomRectFontGlyph(font, cp, 1, 1, (adv + TRACK) * s, ImVec2(0, 0))
                                : fa->AddCustomRectFontGlyph(font, cp, gw, gh, (adv + TRACK) * s,
                                                             ImVec2(-left * s - 1, ASCENT * px - base * s - 1));
            if (cp != 0x20) F.n++;
            if (cp && cp < 0x80 && strchr(LARGE_SET, cp) && F.n < (int)(count + sizeof LARGE_SET)) {   // pen and offset in the font's size; the bake brings the corners to it
                const float k = GAME_FONT_LARGE, ls = s * k;
                Pending &b = F.g[F.n++];
                b.cx = p.cx, b.cy = p.cy, b.s = ls, b.large = (ImWchar)(LARGE_AT + cp);
                b.rect = fa->AddCustomRectFontGlyph(font, b.large, (int)ceilf(F.cw * ls) + 2, (int)ceilf(F.ch * ls) + 2,
                                                    (adv + TRACK) * s, ImVec2(-left * s - 1 / k, ASCENT * px - base * s - 1 / k));
            }
        }
        F.font = font;
        font_add_ms = ms_since(font_t0);
        rt_log("game font: %u glyphs from ui/font/numeric.wifnt (%ux%u field, %u columns), %.1f px, read in %.1f ms",
               count, w, h, F.cols, px, font_add_ms);
    } while (0);
    free(d);
    if (!font) {
        rt_log("game font: ui/font/numeric.wifnt not in the expected format, the menu font stays");
        font_free();
    }
    return font;
}

void game_font_bake(ImFontAtlas *fa) {
    if (!F.n) { font_free(); return; }
    const auto t0 = std::chrono::steady_clock::now();
    const int glyphs = F.n;
    unsigned char *px = NULL;
    int tw = 0, th = 0;
    fa->GetTexDataAsAlpha8(&px, &tw, &th);
    for (int k = 0; k < F.n; k++) {
        const Pending &p = F.g[k];
        const ImFontAtlasCustomRect *r = fa->GetCustomRectByIndex(p.rect);
        if (!r || !r->IsPacked()) continue;
        if (p.large) {
            ImFontGlyph *g = F.font->FindGlyphNoFallback(p.large);
            if (g) g->X1 = g->X0 + r->Width / GAME_FONT_LARGE, g->Y1 = g->Y0 + r->Height / GAME_FONT_LARGE;
        }
        int ink = r->Width;
        const float x1 = p.cx + F.cw, y1 = p.cy + F.ch;
        for (int y = 0; y < r->Height; y++)
            for (int x = 0; x < r->Width; x++) {
                // the rect's pixel (x, y) is the cell's texel ((x - 1 + 0.5) / s, ...): one pixel of margin all round
                float u = p.cx + (x - 0.5f) / p.s, v = p.cy + (y - 0.5f) / p.s, a = 0;
                if (u >= p.cx - 1 && v >= p.cy - 1 && u <= x1 + 1 && v <= y1 + 1) {
                    float c = field_at(u, v, p.cx, p.cy, x1, y1);
                    float gx = field_at(u + 0.5f, v, p.cx, p.cy, x1, y1) - field_at(u - 0.5f, v, p.cx, p.cy, x1, y1);
                    float gy = field_at(u, v + 0.5f, p.cx, p.cy, x1, y1) - field_at(u, v - 0.5f, p.cx, p.cy, x1, y1);
                    float per_px = sqrtf(gx * gx + gy * gy) / p.s;   // the field's change across one output pixel
                    if (per_px < 1) per_px = 1;
                    a = 0.5f + (c - EDGE) / per_px;
                    a = a < 0 ? 0 : a > 1 ? 1 : a;
                }
                px[(size_t)(r->Y + y) * tw + r->X + x] = (unsigned char)(a * 255 + 0.5f);
                if (a > 0.5f && x < ink) ink = x;
            }
        if (p.large && F.font->FindGlyphNoFallback(p.large))
            large_lead[p.large - LARGE_AT] = (F.font->FindGlyphNoFallback(p.large)->X0 + ink / GAME_FONT_LARGE) / F.font->FontSize;
    }
    rt_log("game font: %d glyphs drawn into the atlas in %.1f ms (the atlas build and this: %.1f ms after the read)",
           glyphs, ms_since(t0), ms_since(font_t0) - font_add_ms);
    font_free();
}

const char *game_font_large(ImFont *font, const char *s, char *out, size_t n) {
    size_t o = 0;
    for (; *s && o + 4 <= n; s++) {
        const unsigned cp = LARGE_AT + (unsigned char)*s;
        if ((unsigned char)*s < 0x80 && strchr(LARGE_SET, *s) && font->FindGlyphNoFallback((ImWchar)cp)) {
            out[o++] = (char)(0xE0 | cp >> 12), out[o++] = (char)(0x80 | (cp >> 6 & 0x3F)), out[o++] = (char)(0x80 | (cp & 0x3F));
        } else {
            out[o++] = *s;
        }
    }
    if (n) out[o] = 0;
    return out;
}

float game_font_lead(ImFont *font, const char *s) {
    const unsigned char c = (unsigned char)*s;
    return c < 0x80 && font->FindGlyphNoFallback((ImWchar)(LARGE_AT + c)) ? large_lead[c] : 0;
}

// ---- the icon sheets

struct Sheet {
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkSampler smp;
    VkDescriptorSet set;
    int count;
    float uv[256][4];   // u0, v0, u1, v1 per cell
};
static Sheet sheets[GAME_SHEETS];
static const char *const sheet_path[GAME_SHEETS] = {"ui/image/font_icon.wilay", "ui/image/icon_item.wilay", "ui/image/icon_arts_inner.wilay",
                                                    "ui/image/icon_arts_base.wilay", "ui/image/icon_face_pc_diagonal_atlas.wilay",
                                                    "ui/image/icon_face_avatar.wilay", "ui/image/icon_class.wilay"};

static int mem_type(VkPhysicalDevice phys, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
}

static void sheet_down(VkDevice dev, Sheet &I) {
    if (I.set) ImGui_ImplVulkan_RemoveTexture(I.set);
    if (I.smp) vkDestroySampler(dev, I.smp, NULL);
    if (I.view) vkDestroyImageView(dev, I.view, NULL);
    if (I.img) vkDestroyImage(dev, I.img, NULL);
    if (I.mem) vkFreeMemory(dev, I.mem, NULL);
    memset(&I, 0, sizeof I);
}

// The image of a sheet: its levels stand one after another in texels, level m from off[m].
static int image_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family, Sheet &I, VkFormat format, uint32_t w, uint32_t h,
                    uint32_t mips, const uint8_t *texels, const size_t *off, size_t total) {
    int ok = 0;
    VkBuffer sb = VK_NULL_HANDLE;
    VkDeviceMemory sm = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    do {
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = total;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        if (vkCreateBuffer(dev, &bi, NULL, &sb) != VK_SUCCESS) break;
        VkMemoryRequirements mr;
        vkGetBufferMemoryRequirements(dev, sb, &mr);
        int mt = mem_type(phys, mr.memoryTypeBits, 
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = (uint32_t)mt;
        if (mt < 0 || vkAllocateMemory(dev, &ai, NULL, &sm) != VK_SUCCESS || 
            vkBindBufferMemory(dev, sb, sm, 0) != VK_SUCCESS)
            break;
        uint8_t *map = NULL;
        if (vkMapMemory(dev, sm, 0, VK_WHOLE_SIZE, 0, (void **)&map) != VK_SUCCESS) break;
        memcpy(map, texels, total);
        vkUnmapMemory(dev, sm);

        VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = format;
        ii.extent = {w, h, 1};
        ii.mipLevels = mips;
        ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(dev, &ii, NULL, &I.img) != VK_SUCCESS) break;
        vkGetImageMemoryRequirements(dev, I.img, &mr);
        mt = mem_type(phys, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = (uint32_t)mt;
        if (mt < 0 || vkAllocateMemory(dev, &ai, NULL, &I.mem) != VK_SUCCESS || 
            vkBindImageMemory(dev, I.img, I.mem, 0) != VK_SUCCESS)
            break;

        VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = queue_family;
        pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        if (vkCreateCommandPool(dev, &pi, NULL, &pool) != VK_SUCCESS) break;
        VkCommandBufferAllocateInfo ci = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ci.commandPool = pool;
        ci.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ci.commandBufferCount = 1;
        VkCommandBuffer cb;
        if (vkAllocateCommandBuffers(dev, &ci, &cb) != VK_SUCCESS) break;
        VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cb, &cbi);
        VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = I.img;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 1};
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, NULL, 0, NULL, 1, &b);
        VkBufferImageCopy cp[16];
        memset(cp, 0, sizeof cp);
        for (uint32_t m = 0; m < mips; m++) {
            cp[m].bufferOffset = off[m];
            cp[m].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, 0, 1};
            cp[m].imageExtent = {w >> m ? w >> m : 1, h >> m ? h >> m : 1, 1};
        }
        vkCmdCopyBufferToImage(cb, sb, I.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mips, cp);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, NULL, 0, NULL, 1, &b);
        vkEndCommandBuffer(cb);
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cb;
        // its own fence, waited for without the queue's lock: the game's frames go on being submitted meanwhile
        VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkFence done = VK_NULL_HANDLE;
        if (vkCreateFence(dev, &fi, NULL, &done) != VK_SUCCESS) break;
        vk_queue_lock();
        VkResult sr = vkQueueSubmit(q, 1, &si, done);
        vk_queue_unlock();
        if (sr == VK_SUCCESS) sr = vkWaitForFences(dev, 1, &done, VK_TRUE, UINT64_MAX);
        vkDestroyFence(dev, done, NULL);
        if (sr != VK_SUCCESS) break;

        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = I.img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = ii.format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 1};
        if (vkCreateImageView(dev, &vi, NULL, &I.view) != VK_SUCCESS) break;
        VkSamplerCreateInfo smi = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        smi.magFilter = smi.minFilter = VK_FILTER_LINEAR;
        smi.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        smi.addressModeU = smi.addressModeV = smi.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        smi.maxLod = (float)mips;
        if (vkCreateSampler(dev, &smi, NULL, &I.smp) != VK_SUCCESS) break;
        I.set = ImGui_ImplVulkan_AddTexture(I.smp, I.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (!I.set) break;
        ok = 1;
    } while (0);
    if (pool) vkDestroyCommandPool(dev, pool, NULL);
    if (sb) vkDestroyBuffer(dev, sb, NULL);
    if (sm) vkFreeMemory(dev, sm, NULL);
    if (!ok) sheet_down(dev, I);
    return ok;
}

// A picture of a sheet's file: its BC7 texels, still block-linear.
struct Texture { const uint8_t *at; nvn_texdesc td; };
static int texture_of(const uint8_t *d, size_t n, uint32_t which, Texture *t) {
    // the layout header, as collect_sheets.c reads it, but looser: collect_sheet_parse refuses these sheets (its checks are for the grid
    // sheets it grows)
    if (n < 0x1200 || memcmp(d, "LAHD", 4)) return 0;
    const uint64_t sec = rd32(d + 0x24), entry = sec + 0x18 + 12ull * which;
    if (entry + 12 > n || which >= rd32(d + sec + 4)) return 0;
    const uint64_t base = sec + rd32(d + entry + 4), size = rd32(d + entry + 8);
    if (size < 40 || base + size > n || memcmp(d + base + size - 4, "LBIM", 4)) return 0;
    const uint8_t *ft = d + base + size - 40;
    const uint32_t w = rd32(ft + 8), h = rd32(ft + 12), mips = rd32(ft + 28);
    if (rd32(ft + 24) != 77 || !w || !h || w > 4096 || h > 4096 || !mips || mips > 13) return 0;
    memset(t, 0, sizeof *t);
    t->at = d + base;
    t->td.target = 1, t->td.format = 77, t->td.width = w, t->td.height = h, t->td.depth = 1, t->td.levels = mips;
    nvn_texlayout L;
    nvn_tex_layout(&t->td, &L);
    return L.size <= size;
}

static int sheet_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family, Sheet &I, const char *path) {
    if (I.set) return 1;
    const auto t0 = std::chrono::steady_clock::now();
    size_t n = 0;
    uint8_t *d = rom_archive_file(path, &n), *texels = NULL;
    if (!d) {
        rt_log("game icons: %s not readable", path);
        return 0;
    }
    int ok = 0;
    do {
        Texture t;
        const uint32_t rec = 0x1c;   // the record size (the table's last word, 0x2c, is something else)
        if (!texture_of(d, n, 0, &t)) break;
        const uint32_t count = rd32(d + 0x1e8), w = (uint32_t)t.td.width, h = (uint32_t)t.td.height, mips = (uint32_t)t.td.levels;
        if (count > 256 || 0x214ull + (uint64_t)count * rec > rd32(d + 0x24)) break;
        for (uint32_t k = 0; k < count; k++) {
            const uint8_t *r = d + 0x214 + (size_t)k * rec;
            float uw = rdf(r + 8), vh = rdf(r + 12), u0 = rdf(r + 16), v0 = rdf(r + 20);
            I.uv[k][0] = u0, I.uv[k][1] = v0, I.uv[k][2] = u0 + uw, I.uv[k][3] = v0 + vh;
        }
        // the mips, linear (one block row per row), one after another
        size_t off[16], total = 0;
        for (uint32_t m = 0; m < mips; m++) {
            uint32_t mw = w >> m ? w >> m : 1, mh = h >> m ? h >> m : 1;
            off[m] = total;
            total += (size_t)((mw + 3) / 4) * 16 * ((mh + 3) / 4);
        }
        int bad = !(texels = (uint8_t *)malloc(total));
        for (uint32_t m = 0; m < mips && !bad; m++)
            bad = nvn_deswizzle(&t.td, m, 0, t.at, texels + off[m], (size_t)(((w >> m ? w >> m : 1) + 3) / 4) * 16);
        if (bad || !image_up(phys, dev, q, queue_family, I, VK_FORMAT_BC7_UNORM_BLOCK, w, h, mips, texels, off, total)) break;
        I.count = (int)count;
        rt_log("game icons: %u cells from %s (%ux%u BC7, %u mips) in %.1f ms", count, path, w, h, mips, ms_since(t0));
        ok = 1;
    } while (0);
    free(texels);
    free(d);
    if (!ok) {
        rt_log("game icons: %s not in the expected format", path);
        sheet_down(dev, I);
    }
    return ok;
}

// ---- the hair of the player's portrait. The game paints it in the player's color; the sheet has it gray, and in a second picture where hair is.
// Here it is a small picture of its own to lay over the head, for the one hairstyle that is worn.

enum { FACE = 112, FACE_MIPS = 5 };   // a cell's texels, a multiple of a block's 4, and down to 7
struct Hair { Sheet s; int cell; };
static Hair hairs[2];     // one is drawn; the other was last drawn before the hairstyle changed, so no frame uses it when it is made again
static int hair_now, hair_wanted = -1, hair_none = -1;   // hair_none: a cell that can't be made

// How much of a texel is hair (the mask's red: hair is about 215, skin about 120), and its gray about 4 times as bright, for a color to dye.
static void hair_texel(const uint8_t *base, const uint8_t *mask, uint8_t *out) {
    int hair = (mask[0] - 160) * 255 / 40;
    hair = hair < 0 ? 0 : hair > 255 ? 255 : hair;
    const int v = ((base[0] * 77 + base[1] * 151 + base[2] * 28) >> 8) * 4;
    out[0] = out[1] = out[2] = (uint8_t)(v > 255 ? 255 : v);
    out[3] = (uint8_t)(hair * mask[3] * base[3] / (255 * 255));
}

static int hair_texels(int cell, uint8_t *out) {   // FACE x FACE, RGBA8
    size_t n = 0;
    uint8_t *d = rom_archive_file(sheet_path[GAME_SHEET_AVATAR], &n);
    Texture t[2];
    uint8_t *layer[2] = {};
    int ok = d && texture_of(d, n, 0, &t[0]) && texture_of(d, n, 1, &t[1]) && t[0].td.width == t[1].td.width && t[0].td.height == t[1].td.height;
    const uint32_t w = ok ? (uint32_t)t[0].td.width : 0, h = ok ? (uint32_t)t[0].td.height : 0, columns = w / FACE, wide = (w + 3) / 4;
    ok = ok && columns && (uint32_t)cell < columns * (h / FACE);
    for (int k = 0; k < 2 && ok; k++)
        ok = (layer[k] = (uint8_t *)malloc((size_t)wide * 16 * ((h + 3) / 4))) && !nvn_deswizzle(&t[k].td, 0, 0, t[k].at, layer[k], (size_t)wide * 16);
    for (uint32_t by = 0; ok && by < FACE / 4; by++)
        for (uint32_t bx = 0; bx < FACE / 4; bx++) {
            const size_t at = (((uint32_t)cell / columns * (FACE / 4) + by) * (size_t)wide + (uint32_t)cell % columns * (FACE / 4) + bx) * 16;
            uint8_t base[64], mask[64];
            bc7_block_rgba(layer[0] + at, base), bc7_block_rgba(layer[1] + at, mask);
            for (uint32_t i = 0; i < 16; i++) hair_texel(base + 4 * i, mask + 4 * i, out + ((by * 4 + i / 4) * FACE + bx * 4 + i % 4) * 4);
        }
    free(layer[0]), free(layer[1]), free(d);
    return ok;
}

static int hair_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family, int cell) {
    const auto t0 = std::chrono::steady_clock::now();
    static uint8_t texels[FACE * FACE * 4 * 2];   // each level is a quarter of the one before
    if (!hair_texels(cell, texels)) return 0;
    size_t off[FACE_MIPS] = {}, total = FACE * FACE * 4;
    for (int m = 1; m < FACE_MIPS; m++) {
        const int from = FACE >> (m - 1), to = FACE >> m;
        const uint8_t *s = texels + off[m - 1];
        off[m] = total;
        for (int i = 0; i < to * to; i++)
            for (int c = 0; c < 4; c++) {
                const uint8_t *p = s + ((i / to * 2) * from + i % to * 2) * 4 + c;
                texels[total++] = (uint8_t)((p[0] + p[4] + p[from * 4] + p[from * 4 + 4] + 2) / 4);
            }
    }
    Hair &H = hairs[1 - hair_now];
    sheet_down(dev, H.s);
    if (!image_up(phys, dev, q, queue_family, H.s, VK_FORMAT_R8G8B8A8_UNORM, FACE, FACE, FACE_MIPS, texels, off, total)) return 0;
    H.cell = cell, H.s.count = 1, hair_now = 1 - hair_now;
    rt_log("game icons: the hair of the player's portrait in %.1f ms", ms_since(t0));
    return 1;
}

static bool wanted[GAME_SHEETS], tried[GAME_SHEETS];

static VkPhysicalDevice gl_phys;
static VkDevice gl_dev;
static VkQueue gl_queue;
static uint32_t gl_family;

int game_icons_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family) {
    gl_phys = phys, gl_dev = dev, gl_queue = q, gl_family = queue_family;
    int ok = 0;
    for (int k = 0; k < GAME_SHEETS; k++) {
        if (wanted[k] && !tried[k]) tried[k] = true, sheet_up(phys, dev, q, queue_family, sheets[k], sheet_path[k]);
        ok += sheets[k].count > 0;
    }
    if (hair_wanted >= 0 && hair_wanted != hair_none && !hair_up(phys, dev, q, queue_family, hair_wanted)) {
        hair_none = hair_wanted;
        rt_log("game icons: no hair for the player's portrait");
    }
    hair_wanted = -1;
    return ok;
}

// ---- controller glyph tiles: 64 x 64 RGBA8, one image each, made when first drawn
struct GlyphTex {
    int art = -1;
    Sheet s;   // a one-cell sheet: its uv is the whole tile
};
static GlyphTex glyph_tex[GAME_GLYPH_TILES];

static int glyph_tex_up(GlyphTex &G, int art) {
    uint32_t px[64 * 64];
    if (!gl_dev || !glyph_art_tile((unsigned)art, px)) return 0;
    Sheet &I = G.s;
    VkBuffer sb = VK_NULL_HANDLE;
    VkDeviceMemory sm = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    int ok = 0;
    do {
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = sizeof px;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        if (vkCreateBuffer(gl_dev, &bi, NULL, &sb) != VK_SUCCESS) break;
        VkMemoryRequirements mr;
        vkGetBufferMemoryRequirements(gl_dev, sb, &mr);
        int mt = mem_type(gl_phys, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = (uint32_t)mt;
        if (mt < 0 || vkAllocateMemory(gl_dev, &ai, NULL, &sm) != VK_SUCCESS || vkBindBufferMemory(gl_dev, sb, sm, 0) != VK_SUCCESS) break;
        void *map = NULL;
        if (vkMapMemory(gl_dev, sm, 0, VK_WHOLE_SIZE, 0, &map) != VK_SUCCESS) break;
        memcpy(map, px, sizeof px);
        vkUnmapMemory(gl_dev, sm);
        VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = VK_FORMAT_R8G8B8A8_UNORM;
        ii.extent = {64, 64, 1};
        ii.mipLevels = 1;
        ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(gl_dev, &ii, NULL, &I.img) != VK_SUCCESS) break;
        vkGetImageMemoryRequirements(gl_dev, I.img, &mr);
        mt = mem_type(gl_phys, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = (uint32_t)mt;
        if (mt < 0 || vkAllocateMemory(gl_dev, &ai, NULL, &I.mem) != VK_SUCCESS || vkBindImageMemory(gl_dev, I.img, I.mem, 0) != VK_SUCCESS) break;
        VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = gl_family;
        pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        if (vkCreateCommandPool(gl_dev, &pi, NULL, &pool) != VK_SUCCESS) break;
        VkCommandBufferAllocateInfo ci = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ci.commandPool = pool;
        ci.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ci.commandBufferCount = 1;
        VkCommandBuffer cb;
        if (vkAllocateCommandBuffers(gl_dev, &ci, &cb) != VK_SUCCESS) break;
        VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cb, &cbi);
        VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = I.img;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        VkBufferImageCopy cp = {};
        cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        cp.imageExtent = {64, 64, 1};
        vkCmdCopyBufferToImage(cb, sb, I.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        vkEndCommandBuffer(cb);
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cb;
        // its own fence, as in sheet_up
        VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkFence done = VK_NULL_HANDLE;
        if (vkCreateFence(gl_dev, &fi, NULL, &done) != VK_SUCCESS) break;
        vk_queue_lock();
        VkResult sr = vkQueueSubmit(gl_queue, 1, &si, done);
        vk_queue_unlock();
        if (sr == VK_SUCCESS) sr = vkWaitForFences(gl_dev, 1, &done, VK_TRUE, UINT64_MAX);
        vkDestroyFence(gl_dev, done, NULL);
        if (sr != VK_SUCCESS) break;
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = I.img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = ii.format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(gl_dev, &vi, NULL, &I.view) != VK_SUCCESS) break;
        VkSamplerCreateInfo smi = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        smi.magFilter = smi.minFilter = VK_FILTER_LINEAR;
        smi.addressModeU = smi.addressModeV = smi.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (vkCreateSampler(gl_dev, &smi, NULL, &I.smp) != VK_SUCCESS) break;
        I.set = ImGui_ImplVulkan_AddTexture(I.smp, I.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (!I.set) break;
        I.count = 1, I.uv[0][0] = I.uv[0][1] = 0, I.uv[0][2] = I.uv[0][3] = 1;
        ok = 1;
    } while (0);
    if (pool) vkDestroyCommandPool(gl_dev, pool, NULL);
    if (sb) vkDestroyBuffer(gl_dev, sb, NULL);
    if (sm) vkFreeMemory(gl_dev, sm, NULL);
    if (!ok) sheet_down(gl_dev, I);
    return ok;
}

int game_glyph_draw(ImDrawList *dl, int art, ImVec2 p0, ImVec2 p1, ImU32 col) {
    if (art < 0 || !gl_dev) return 0;   // no device yet: not a tile that failed
    GlyphTex *G = NULL;
    for (GlyphTex &g : glyph_tex)
        if (g.art == art) G = &g;
    if (!G) {
        for (GlyphTex &g : glyph_tex)
            if (g.art < 0) {
                G = &g;
                break;
            }
        if (!G) return 0;
        G->art = art;   // a tile that cannot be made stays marked (no set): not retried every frame
        if (!glyph_tex_up(*G, art)) rt_log("glyph tile %d: texture not made", art);
    }
    if (!G->s.set) return 0;
    if (dl) dl->AddImage((ImTextureID)G->s.set, p0, p1, ImVec2(0, 0), ImVec2(1, 1), col);
    return 1;
}

void game_icons_down(VkDevice dev) {
    for (Sheet &I : sheets) sheet_down(dev, I);
    for (Hair &H : hairs) sheet_down(dev, H.s);
    memset(wanted, 0, sizeof wanted), memset(tried, 0, sizeof tried);
    hair_wanted = hair_none = -1;
    for (GlyphTex &g : glyph_tex) sheet_down(dev, g.s), g.art = -1;
    gl_dev = VK_NULL_HANDLE;
}

void game_icons_want(int sheet) { if (sheet >= 0 && sheet < GAME_SHEETS) wanted[sheet] = true; }
int game_icons_count(int sheet) { return sheet >= 0 && sheet < GAME_SHEETS ? sheets[sheet].count : 0; }

static void image(ImDrawList *dl, const Sheet &I, const float uv[4], ImVec2 p0, ImVec2 p1, ImU32 col, float top, float bottom) {
    const float high = uv[3] - uv[1];
    if (dl) dl->AddImage((ImTextureID)I.set, p0, p1, ImVec2(uv[0], uv[1] + high * top), ImVec2(uv[2], uv[1] + high * bottom), col);
}

int game_icon_draw(ImDrawList *dl, int sheet, int id, ImVec2 p0, ImVec2 p1, ImU32 col, float top, float bottom) {
    if (sheet < 0 || sheet >= GAME_SHEETS) return 0;
    const Sheet &I = sheets[sheet];
    if (!I.set || id < 0 || id >= I.count) return 0;
    image(dl, I, I.uv[id], p0, p1, col, top, bottom);
    return 1;
}

int game_hair_up(int id) {
    const Hair &H = hairs[hair_now];
    if (H.s.set && H.cell == id) return 1;
    if (id == hair_none) return -1;
    return hair_wanted = id, 0;
}

int game_hair_draw(ImDrawList *dl, int id, ImVec2 p0, ImVec2 p1, ImU32 col, float top, float bottom) {
    const Hair &H = hairs[hair_now];
    if (!H.s.set || H.cell != id) return 0;
    static const float in = 0.5f / (float)FACE, uv[4] = {in, in, 1 - in, 1 - in};   // as the sheet's own cells: half a texel in
    image(dl, H.s, uv, p0, p1, col, top, bottom);
    return 1;
}
