#include "Core/VulkanRenderer.hpp"
#include "Core/ImageIO.hpp"
#include "Core/Logger.hpp"
#include "Core/Mesh.hpp"
#include "Core/ModelLoader.hpp"

#ifdef PI_HAS_VULKAN

#ifdef _WIN32
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__ANDROID__)
#ifndef VK_USE_PLATFORM_ANDROID_KHR
#define VK_USE_PLATFORM_ANDROID_KHR
#endif
#include <android/native_window.h>
#elif defined(__APPLE__)
#ifndef VK_USE_PLATFORM_METAL_EXT
#define VK_USE_PLATFORM_METAL_EXT
#endif
#elif defined(__linux__)
#ifndef VK_USE_PLATFORM_XLIB_KHR
#define VK_USE_PLATFORM_XLIB_KHR
#endif
#include <X11/Xlib.h>
#endif

#include <vulkan/vulkan.h>
#include "VulkanShadersSpv.hpp"

#include <DirectXMath.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef LoadImage
#undef LoadImage
#endif

namespace Pi {

namespace {

constexpr uint32_t kMaxFramesInFlight = 2;
constexpr uint32_t kMaxLocalLights = 8;
constexpr uint32_t kMaxTexDescriptors = 128;
constexpr uint32_t kVkShadowSize = 2048;
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

struct FrameUBOData {
    float viewProj[16]{};
    float invViewProj[16]{};
    float camPosTime[4]{};
    float sunDirInt[4]{};
    float sunColorAmb[4]{};
    float bgFog[4]{};
    float cloudParams[4]{};
    float lightCount[4]{};
    float lightPosRange[kMaxLocalLights][4]{};
    float lightColInt[kMaxLocalLights][4]{};
    float lightViewProj[16]{};
};

struct ObjPushConstants {
    float model[16]{};
    float baseColorRough[4]{};
    float metalFlags[4]{};
    float emissive[4]{};
};

struct LineUBOData {
    float viewProj[16]{};
};

void StoreColMajor(DirectX::XMMATRIX m, float out[16]) {
    DirectX::XMFLOAT4X4 tmp{};
    DirectX::XMStoreFloat4x4(&tmp, m); // DirectXMath row-major == OpenGL/Vulkan column-major layout!
    std::memcpy(out, &tmp, sizeof(tmp));
}

DirectX::XMMATRIX BuildEntityWorld(const TransformComponent& t) {
    const auto S = DirectX::XMMatrixScaling(t.scale[0], t.scale[1], t.scale[2]);
    const auto R = DirectX::XMMatrixRotationRollPitchYaw(
        t.rotationDeg[0] * kDegToRad, t.rotationDeg[1] * kDegToRad, t.rotationDeg[2] * kDegToRad);
    const auto T = DirectX::XMMatrixTranslation(t.position[0], t.position[1], t.position[2]);
    return S * R * T;
}

void AppendLineBox(std::vector<LineVertex>& out, const std::array<float, 3>& mn, const std::array<float, 3>& mx, const std::array<float, 3>& col) {
    const auto add = [&](float x0, float y0, float z0, float x1, float y1, float z1) {
        out.push_back({{x0, y0, z0}, col});
        out.push_back({{x1, y1, z1}, col});
    };
    add(mn[0], mn[1], mn[2], mx[0], mn[1], mn[2]);
    add(mx[0], mn[1], mn[2], mx[0], mn[1], mx[2]);
    add(mx[0], mn[1], mx[2], mn[0], mn[1], mx[2]);
    add(mn[0], mn[1], mx[2], mn[0], mn[1], mn[2]);
    add(mn[0], mx[1], mn[2], mx[0], mx[1], mn[2]);
    add(mx[0], mx[1], mn[2], mx[0], mx[1], mx[2]);
    add(mx[0], mx[1], mx[2], mn[0], mx[1], mx[2]);
    add(mn[0], mx[1], mx[2], mn[0], mx[1], mn[2]);
    add(mn[0], mn[1], mn[2], mn[0], mx[1], mn[2]);
    add(mx[0], mn[1], mn[2], mx[0], mx[1], mn[2]);
    add(mx[0], mn[1], mx[2], mx[0], mx[1], mx[2]);
    add(mn[0], mn[1], mx[2], mn[0], mx[1], mx[2]);
}

void AppendGizmoLines(std::vector<LineVertex>& out, const std::array<float, 3>& origin, float scale, GizmoAxis hi) {
    auto axisCol = [hi](GizmoAxis a, std::array<float, 3> base) -> std::array<float, 3> {
        return (hi == a) ? std::array<float, 3>{1.0f, 0.92f, 0.25f} : base;
    };
    const float L = std::max(0.4f, scale);
    out.push_back({origin, axisCol(GizmoAxis::X, {0.95f, 0.24f, 0.24f})});
    out.push_back({{origin[0] + L, origin[1], origin[2]}, axisCol(GizmoAxis::X, {0.95f, 0.24f, 0.24f})});
    out.push_back({origin, axisCol(GizmoAxis::Y, {0.25f, 0.92f, 0.35f})});
    out.push_back({{origin[0], origin[1] + L, origin[2]}, axisCol(GizmoAxis::Y, {0.25f, 0.92f, 0.35f})});
    out.push_back({origin, axisCol(GizmoAxis::Z, {0.24f, 0.56f, 0.98f})});
    out.push_back({{origin[0], origin[1], origin[2] + L}, axisCol(GizmoAxis::Z, {0.24f, 0.56f, 0.98f})});
}

struct GpuMeshVk {
    VkBuffer vb = VK_NULL_HANDLE;
    VkDeviceMemory vbMem = VK_NULL_HANDLE;
    VkBuffer ib = VK_NULL_HANDLE;
    VkDeviceMemory ibMem = VK_NULL_HANDLE;
    uint32_t indexCount = 0;
    std::array<float, 3> bmin{-0.5f, -0.5f, -0.5f};
    std::array<float, 3> bmax{0.5f, 0.5f, 0.5f};
};

struct GpuTexVk {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet descSets[kMaxFramesInFlight]{VK_NULL_HANDLE, VK_NULL_HANDLE};
};

} // namespace

struct VulkanRenderer::Impl {
    bool initialized = false;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t currentFrame = 0;
    bool needResize = false;
    std::string pendingScreenshot;
    ImageRGBA* pendingCapture = nullptr;
    bool lastCaptureOk = false;
    RenderStats stats{};

    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physDev = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D swapExtent{0, 0};
    std::vector<VkImage> swapImages;
    std::vector<VkImageView> swapViews;

    VkImage depthImage = VK_NULL_HANDLE;
    VkDeviceMemory depthMem = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;

    VkImage shadowImage = VK_NULL_HANDLE;
    VkDeviceMemory shadowMem = VK_NULL_HANDLE;
    VkImageView shadowView = VK_NULL_HANDLE;
    VkSampler shadowSampler = VK_NULL_HANDLE;
    VkRenderPass shadowRenderPass = VK_NULL_HANDLE;
    VkFramebuffer shadowFramebuffer = VK_NULL_HANDLE;
    VkPipeline shadowPipe = VK_NULL_HANDLE;

    VkRenderPass renderPass = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers;

    VkDescriptorSetLayout pbrDescLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout lineDescLayout = VK_NULL_HANDLE;
    VkDescriptorPool descPool = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;

    VkPipelineLayout skyLayout = VK_NULL_HANDLE;
    VkPipelineLayout pbrLayout = VK_NULL_HANDLE;
    VkPipelineLayout lineLayout = VK_NULL_HANDLE;
    VkPipeline skyPipe = VK_NULL_HANDLE;
    VkPipeline pbrPipe = VK_NULL_HANDLE;
    VkPipeline linePipe = VK_NULL_HANDLE;

    VkCommandPool cmdPool = VK_NULL_HANDLE;
    VkCommandBuffer cmdBufs[kMaxFramesInFlight]{};
    VkSemaphore imgAvailSems[kMaxFramesInFlight]{};
    VkSemaphore renderDoneSems[kMaxFramesInFlight]{};
    VkFence inFlightFences[kMaxFramesInFlight]{};

    VkBuffer frameUbo[kMaxFramesInFlight]{};
    VkDeviceMemory frameUboMem[kMaxFramesInFlight]{};
    void* frameUboMapped[kMaxFramesInFlight]{};

    VkBuffer lineUbo[kMaxFramesInFlight]{};
    VkDeviceMemory lineUboMem[kMaxFramesInFlight]{};
    void* lineUboMapped[kMaxFramesInFlight]{};
    VkDescriptorSet lineDescSets[kMaxFramesInFlight]{};

    VkBuffer lineVb[kMaxFramesInFlight]{};
    VkDeviceMemory lineVbMem[kMaxFramesInFlight]{};
    void* lineVbMapped[kMaxFramesInFlight]{};
    uint32_t lineVbCap[kMaxFramesInFlight]{};

    GpuTexVk whiteTex{};
    VkDescriptorSet whiteDescSets[kMaxFramesInFlight]{};

    std::unordered_map<int, GpuMeshVk> primMeshes;
    std::unordered_map<std::string, GpuMeshVk> customMeshes;
    std::unordered_set<std::string> failedMeshes;
    std::unordered_map<std::string, GpuTexVk> textures;
    std::unordered_set<std::string> failedTextures;

    std::vector<std::array<float, 3>> camPreviewCurve;
    std::vector<std::array<float, 3>> camPreviewKeys;
    std::vector<LineVertex> baseGridLines;

    std::chrono::steady_clock::time_point startTime{};
    std::chrono::steady_clock::time_point lastFrameTime{};
    bool hasLastFrame = false;

    uint32_t FindMemType(uint32_t typeFilter, VkMemoryPropertyFlags props) const {
        VkPhysicalDeviceMemoryProperties mp{};
        vkGetPhysicalDeviceMemoryProperties(physDev, &mp);
        for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
            if ((typeFilter & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) {
                return i;
            }
        }
        return 0;
    }

    bool CreateBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBuffer& buf, VkDeviceMemory& mem) {
        VkBufferCreateInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bi.size = size;
        bi.usage = usage;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device, &bi, nullptr, &buf) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        vkGetBufferMemoryRequirements(device, buf, &mr);
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = FindMemType(mr.memoryTypeBits, props);
        if (vkAllocateMemory(device, &ai, nullptr, &mem) != VK_SUCCESS) {
            vkDestroyBuffer(device, buf, nullptr);
            buf = VK_NULL_HANDLE;
            return false;
        }
        vkBindBufferMemory(device, buf, mem, 0);
        return true;
    }

    VkCommandBuffer BeginOneShot() {
        VkCommandBufferAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandPool = cmdPool;
        ai.commandBufferCount = 1;
        VkCommandBuffer cb = VK_NULL_HANDLE;
        vkAllocateCommandBuffers(device, &ai, &cb);
        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cb, &bi);
        return cb;
    }

    void EndOneShot(VkCommandBuffer cb) {
        vkEndCommandBuffer(cb);
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cb;
        vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE);
        vkQueueWaitIdle(queue);
        vkFreeCommandBuffers(device, cmdPool, 1, &cb);
    }

    bool UploadMesh(const MeshData& md, GpuMeshVk& out) {
        if (md.vertices.empty() || md.indices.empty()) return false;
        const VkDeviceSize vbSz = md.vertices.size() * sizeof(MeshVertex);
        const VkDeviceSize ibSz = md.indices.size() * sizeof(uint32_t);

        VkBuffer vStage = VK_NULL_HANDLE, iStage = VK_NULL_HANDLE;
        VkDeviceMemory vStageMem = VK_NULL_HANDLE, iStageMem = VK_NULL_HANDLE;
        if (!CreateBuffer(vbSz, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, vStage, vStageMem) ||
            !CreateBuffer(ibSz, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, iStage, iStageMem)) {
            if (vStage) vkDestroyBuffer(device, vStage, nullptr);
            if (vStageMem) vkFreeMemory(device, vStageMem, nullptr);
            return false;
        }
        void* p = nullptr;
        vkMapMemory(device, vStageMem, 0, vbSz, 0, &p);
        std::memcpy(p, md.vertices.data(), static_cast<size_t>(vbSz));
        vkUnmapMemory(device, vStageMem);
        vkMapMemory(device, iStageMem, 0, ibSz, 0, &p);
        std::memcpy(p, md.indices.data(), static_cast<size_t>(ibSz));
        vkUnmapMemory(device, iStageMem);

        if (!CreateBuffer(vbSz, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, out.vb, out.vbMem) ||
            !CreateBuffer(ibSz, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, out.ib, out.ibMem)) {
            DestroyMesh(out);
            vkDestroyBuffer(device, vStage, nullptr); vkFreeMemory(device, vStageMem, nullptr);
            vkDestroyBuffer(device, iStage, nullptr); vkFreeMemory(device, iStageMem, nullptr);
            return false;
        }

        VkCommandBuffer cb = BeginOneShot();
        VkBufferCopy vc{0, 0, vbSz};
        vkCmdCopyBuffer(cb, vStage, out.vb, 1, &vc);
        VkBufferCopy ic{0, 0, ibSz};
        vkCmdCopyBuffer(cb, iStage, out.ib, 1, &ic);
        EndOneShot(cb);

        vkDestroyBuffer(device, vStage, nullptr); vkFreeMemory(device, vStageMem, nullptr);
        vkDestroyBuffer(device, iStage, nullptr); vkFreeMemory(device, iStageMem, nullptr);

        out.indexCount = static_cast<uint32_t>(md.indices.size());
        out.bmin = md.boundsMin;
        out.bmax = md.boundsMax;
        return true;
    }

    void DestroyMesh(GpuMeshVk& m) {
        if (m.vb) vkDestroyBuffer(device, m.vb, nullptr);
        if (m.vbMem) vkFreeMemory(device, m.vbMem, nullptr);
        if (m.ib) vkDestroyBuffer(device, m.ib, nullptr);
        if (m.ibMem) vkFreeMemory(device, m.ibMem, nullptr);
        m = GpuMeshVk{};
    }

    bool UploadTexture(const uint8_t* rgba, uint32_t w, uint32_t h, GpuTexVk& out) {
        const auto mips = ImageIO::BuildMipChain(rgba, w, h, 4);
        const uint32_t mipCount = static_cast<uint32_t>(std::max<size_t>(1, mips.size()));
        VkDeviceSize totalSz = 0;
        std::vector<VkDeviceSize> mipOffsets(mipCount, 0);
        for (uint32_t m = 0; m < mipCount; ++m) {
            mipOffsets[m] = totalSz;
            totalSz += static_cast<VkDeviceSize>(mips[m].pixels.size());
        }
        VkBuffer stage = VK_NULL_HANDLE;
        VkDeviceMemory stageMem = VK_NULL_HANDLE;
        if (!CreateBuffer(totalSz, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stage, stageMem)) {
            return false;
        }
        void* p = nullptr;
        vkMapMemory(device, stageMem, 0, totalSz, 0, &p);
        for (uint32_t m = 0; m < mipCount; ++m) {
            std::memcpy(static_cast<uint8_t*>(p) + mipOffsets[m], mips[m].pixels.data(), mips[m].pixels.size());
        }
        vkUnmapMemory(device, stageMem);

        VkImageCreateInfo ii{};
        ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.extent = {w, h, 1};
        ii.mipLevels = mipCount;
        ii.arrayLayers = 1;
        ii.format = VK_FORMAT_R8G8B8A8_UNORM;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(device, &ii, nullptr, &out.image) != VK_SUCCESS) {
            vkDestroyBuffer(device, stage, nullptr); vkFreeMemory(device, stageMem, nullptr);
            return false;
        }
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(device, out.image, &mr);
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = FindMemType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(device, &ai, nullptr, &out.mem) != VK_SUCCESS) {
            vkDestroyImage(device, out.image, nullptr);
            vkDestroyBuffer(device, stage, nullptr); vkFreeMemory(device, stageMem, nullptr);
            return false;
        }
        vkBindImageMemory(device, out.image, out.mem, 0);

        VkCommandBuffer cb = BeginOneShot();
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = out.image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipCount, 0, 1};
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);

        std::vector<VkBufferImageCopy> regs(mipCount);
        for (uint32_t m = 0; m < mipCount; ++m) {
            regs[m].bufferOffset = mipOffsets[m];
            regs[m].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, 0, 1};
            regs[m].imageExtent = {mips[m].width, mips[m].height, 1};
        }
        vkCmdCopyBufferToImage(cb, stage, out.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mipCount, regs.data());

        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        EndOneShot(cb);

        vkDestroyBuffer(device, stage, nullptr); vkFreeMemory(device, stageMem, nullptr);

        VkImageViewCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = out.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = VK_FORMAT_R8G8B8A8_UNORM;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipCount, 0, 1};
        if (vkCreateImageView(device, &vi, nullptr, &out.view) != VK_SUCCESS) {
            DestroyTex(out);
            return false;
        }
        return true;
    }

    VkDescriptorSet AllocTexDescSet(VkImageView view, uint32_t frameIdx) {
        VkDescriptorSetAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        ai.descriptorPool = descPool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &pbrDescLayout;
        VkDescriptorSet ds = VK_NULL_HANDLE;
        if (vkAllocateDescriptorSets(device, &ai, &ds) != VK_SUCCESS) return VK_NULL_HANDLE;

        VkDescriptorBufferInfo bi{frameUbo[frameIdx], 0, sizeof(FrameUBOData)};
        VkDescriptorImageInfo ii{sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo si{shadowSampler ? shadowSampler : sampler, shadowView ? shadowView : view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet writes[3]{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = ds;
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].pBufferInfo = &bi;
        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = ds;
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].pImageInfo = &ii;
        writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[2].dstSet = ds;
        writes[2].dstBinding = 2;
        writes[2].descriptorCount = 1;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[2].pImageInfo = &si;
        vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);
        return ds;
    }

    void DestroyTex(GpuTexVk& t) {
        for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
            if (t.descSets[i]) {
                vkFreeDescriptorSets(device, descPool, 1, &t.descSets[i]);
                t.descSets[i] = VK_NULL_HANDLE;
            }
        }
        if (t.view) vkDestroyImageView(device, t.view, nullptr);
        if (t.image) vkDestroyImage(device, t.image, nullptr);
        if (t.mem) vkFreeMemory(device, t.mem, nullptr);
        t = GpuTexVk{};
    }

    VkShaderModule CreateShaderModule(const uint32_t* code, size_t sizeBytes) {
        VkShaderModuleCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        ci.codeSize = sizeBytes;
        ci.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(device, &ci, nullptr, &m);
        return m;
    }

    void CleanupSwapchain() {
        for (auto fb : framebuffers) vkDestroyFramebuffer(device, fb, nullptr);
        framebuffers.clear();
        if (depthView) { vkDestroyImageView(device, depthView, nullptr); depthView = VK_NULL_HANDLE; }
        if (depthImage) { vkDestroyImage(device, depthImage, nullptr); depthImage = VK_NULL_HANDLE; }
        if (depthMem) { vkFreeMemory(device, depthMem, nullptr); depthMem = VK_NULL_HANDLE; }
        for (auto v : swapViews) vkDestroyImageView(device, v, nullptr);
        swapViews.clear();
        if (swapchain) { vkDestroySwapchainKHR(device, swapchain, nullptr); swapchain = VK_NULL_HANDLE; }
    }

    bool CreateSwapchainAndFramebuffers(uint32_t reqW, uint32_t reqH) {
        VkSurfaceCapabilitiesKHR caps{};
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physDev, surface, &caps);
        uint32_t fmtCount = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(physDev, surface, &fmtCount, nullptr);
        std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
        vkGetPhysicalDeviceSurfaceFormatsKHR(physDev, surface, &fmtCount, fmts.data());
        VkSurfaceFormatKHR chosen = fmts[0];
        for (const auto& f : fmts) {
            if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
                f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                chosen = f;
                break;
            }
        }
        swapFormat = chosen.format;
        if (caps.maxImageExtent.width == 0 || caps.maxImageExtent.height == 0) {
            return false;
        }
        swapExtent = caps.currentExtent;
        if (swapExtent.width == UINT32_MAX || swapExtent.width == 0) {
            swapExtent.width = std::clamp(reqW, caps.minImageExtent.width, caps.maxImageExtent.width);
            swapExtent.height = std::clamp(reqH, caps.minImageExtent.height, caps.maxImageExtent.height);
        }
        if (swapExtent.width == 0 || swapExtent.height == 0) {
            return false;
        }

        uint32_t imgCount = std::max(caps.minImageCount, 2u);
        if (caps.maxImageCount > 0 && imgCount > caps.maxImageCount) imgCount = caps.maxImageCount;

        VkSwapchainCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        sci.surface = surface;
        sci.minImageCount = imgCount;
        sci.imageFormat = chosen.format;
        sci.imageColorSpace = chosen.colorSpace;
        sci.imageExtent = swapExtent;
        sci.imageArrayLayers = 1;
        sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sci.preTransform = caps.currentTransform;
        sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        sci.clipped = VK_TRUE;
        if (vkCreateSwapchainKHR(device, &sci, nullptr, &swapchain) != VK_SUCCESS) return false;

        vkGetSwapchainImagesKHR(device, swapchain, &imgCount, nullptr);
        swapImages.resize(imgCount);
        vkGetSwapchainImagesKHR(device, swapchain, &imgCount, swapImages.data());
        swapViews.resize(imgCount);
        for (size_t i = 0; i < imgCount; ++i) {
            VkImageViewCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            vi.image = swapImages[i];
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = swapFormat;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (vkCreateImageView(device, &vi, nullptr, &swapViews[i]) != VK_SUCCESS) return false;
        }

        // Depth buffer
        VkImageCreateInfo di{};
        di.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        di.imageType = VK_IMAGE_TYPE_2D;
        di.extent = {swapExtent.width, swapExtent.height, 1};
        di.mipLevels = 1;
        di.arrayLayers = 1;
        di.format = VK_FORMAT_D32_SFLOAT;
        di.tiling = VK_IMAGE_TILING_OPTIMAL;
        di.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        di.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        di.samples = VK_SAMPLE_COUNT_1_BIT;
        di.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(device, &di, nullptr, &depthImage) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(device, depthImage, &mr);
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = FindMemType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(device, &ai, nullptr, &depthMem) != VK_SUCCESS) return false;
        vkBindImageMemory(device, depthImage, depthMem, 0);
        VkImageViewCreateInfo dvi{};
        dvi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        dvi.image = depthImage;
        dvi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        dvi.format = VK_FORMAT_D32_SFLOAT;
        dvi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(device, &dvi, nullptr, &depthView) != VK_SUCCESS) return false;

        framebuffers.resize(imgCount);
        for (size_t i = 0; i < imgCount; ++i) {
            VkImageView atts[2]{swapViews[i], depthView};
            VkFramebufferCreateInfo fbi{};
            fbi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fbi.renderPass = renderPass;
            fbi.attachmentCount = 2;
            fbi.pAttachments = atts;
            fbi.width = swapExtent.width;
            fbi.height = swapExtent.height;
            fbi.layers = 1;
            if (vkCreateFramebuffer(device, &fbi, nullptr, &framebuffers[i]) != VK_SUCCESS) return false;
        }

        width = swapExtent.width;
        height = swapExtent.height;
        stats.viewportWidth = width;
        stats.viewportHeight = height;
        stats.renderWidth = width;
        stats.renderHeight = height;
        stats.msaaSamples = 1;
        return true;
    }

    bool RecreateSwapchain(uint32_t reqW, uint32_t reqH) {
        VkSurfaceCapabilitiesKHR caps{};
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physDev, surface, &caps);
        if (caps.maxImageExtent.width == 0 || caps.maxImageExtent.height == 0) {
            return false;
        }
        vkDeviceWaitIdle(device);
        CleanupSwapchain();
        return CreateSwapchainAndFramebuffers(std::max(reqW, 4u), std::max(reqH, 4u));
    }

    bool CreatePipelines() {
        // Render pass: color (cleared -> PRESENT_SRC_KHR), depth (D32_SFLOAT)
        VkAttachmentDescription atts[2]{};
        atts[0].format = swapFormat;
        atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[0].finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        atts[1].format = VK_FORMAT_D32_SFLOAT;
        atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference colRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference depRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sp{};
        sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sp.colorAttachmentCount = 1;
        sp.pColorAttachments = &colRef;
        sp.pDepthStencilAttachment = &depRef;

        VkSubpassDependency dep{};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo rpi{};
        rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpi.attachmentCount = 2;
        rpi.pAttachments = atts;
        rpi.subpassCount = 1;
        rpi.pSubpasses = &sp;
        rpi.dependencyCount = 1;
        rpi.pDependencies = &dep;
        if (vkCreateRenderPass(device, &rpi, nullptr, &renderPass) != VK_SUCCESS) return false;

        // Descriptor layouts
        VkDescriptorSetLayoutBinding pbrBinds[3]{};
        pbrBinds[0].binding = 0;
        pbrBinds[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        pbrBinds[0].descriptorCount = 1;
        pbrBinds[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        pbrBinds[1].binding = 1;
        pbrBinds[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        pbrBinds[1].descriptorCount = 1;
        pbrBinds[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        pbrBinds[2].binding = 2;
        pbrBinds[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        pbrBinds[2].descriptorCount = 1;
        pbrBinds[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo dl1{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 3, pbrBinds};
        if (vkCreateDescriptorSetLayout(device, &dl1, nullptr, &pbrDescLayout) != VK_SUCCESS) return false;

        VkDescriptorSetLayoutBinding lineBind{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo dl2{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &lineBind};
        if (vkCreateDescriptorSetLayout(device, &dl2, nullptr, &lineDescLayout) != VK_SUCCESS) return false;

        // Pipeline layouts
        VkPipelineLayoutCreateInfo plSky{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &pbrDescLayout, 0, nullptr};
        VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ObjPushConstants)};
        VkPipelineLayoutCreateInfo plPbr{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &pbrDescLayout, 1, &pcr};
        VkPipelineLayoutCreateInfo plLine{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &lineDescLayout, 0, nullptr};
        if (vkCreatePipelineLayout(device, &plSky, nullptr, &skyLayout) != VK_SUCCESS ||
            vkCreatePipelineLayout(device, &plPbr, nullptr, &pbrLayout) != VK_SUCCESS ||
            vkCreatePipelineLayout(device, &plLine, nullptr, &lineLayout) != VK_SUCCESS) {
            return false;
        }

        auto skyV = CreateShaderModule(VkSpv::k_sky_vert, VkSpv::k_sky_vert_size);
        auto skyF = CreateShaderModule(VkSpv::k_sky_frag, VkSpv::k_sky_frag_size);
        auto pbrV = CreateShaderModule(VkSpv::k_pbr_vert, VkSpv::k_pbr_vert_size);
        auto pbrF = CreateShaderModule(VkSpv::k_pbr_frag, VkSpv::k_pbr_frag_size);
        auto linV = CreateShaderModule(VkSpv::k_line_vert, VkSpv::k_line_vert_size);
        auto linF = CreateShaderModule(VkSpv::k_line_frag, VkSpv::k_line_frag_size);

        VkDynamicState dynStates[2]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 2, dynStates};
        VkPipelineViewportStateCreateInfo vpState{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
        VkPipelineMultisampleStateCreateInfo ms{};
        ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState cba{};
        cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo cb{};
        cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        cb.logicOpEnable = VK_FALSE;
        cb.logicOp = VK_LOGIC_OP_COPY;
        cb.attachmentCount = 1;
        cb.pAttachments = &cba;

        auto makePipe = [&](VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout,
                            VkPrimitiveTopology topo, const VkPipelineVertexInputStateCreateInfo& vi,
                            bool depthTest, bool depthWrite, VkCullModeFlags cull, VkPipeline& out) -> bool {
            VkPipelineShaderStageCreateInfo stages[2]{
                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr},
                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr},
            };
            VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, topo, VK_FALSE};
            VkPipelineRasterizationStateCreateInfo rs{};
            rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = cull;
            rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
            rs.lineWidth = 1.0f;
            VkPipelineDepthStencilStateCreateInfo ds{};
            ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
            ds.depthTestEnable = depthTest ? VK_TRUE : VK_FALSE;
            ds.depthWriteEnable = depthWrite ? VK_TRUE : VK_FALSE;
            ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

            VkGraphicsPipelineCreateInfo gpi{};
            gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gpi.stageCount = 2;
            gpi.pStages = stages;
            gpi.pVertexInputState = &vi;
            gpi.pInputAssemblyState = &ia;
            gpi.pViewportState = &vpState;
            gpi.pRasterizationState = &rs;
            gpi.pMultisampleState = &ms;
            gpi.pDepthStencilState = &ds;
            gpi.pColorBlendState = &cb;
            gpi.pDynamicState = &dyn;
            gpi.layout = layout;
            gpi.renderPass = renderPass;
            return vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpi, nullptr, &out) == VK_SUCCESS;
        };

        VkPipelineVertexInputStateCreateInfo emptyVi{};
        emptyVi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

        VkVertexInputBindingDescription pbrBind{0, sizeof(MeshVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription pbrAttrs[3]{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
            {2, 0, VK_FORMAT_R32G32_SFLOAT,    24},
        };
        VkPipelineVertexInputStateCreateInfo pbrVi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 1, &pbrBind, 3, pbrAttrs};

        VkVertexInputBindingDescription linBind{0, sizeof(LineVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription linAttrs[2]{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
        };
        VkPipelineVertexInputStateCreateInfo linVi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 1, &linBind, 2, linAttrs};

        const bool ok =
            makePipe(skyV, skyF, skyLayout, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, emptyVi, false, false, VK_CULL_MODE_NONE, skyPipe) &&
            makePipe(pbrV, pbrF, pbrLayout, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, pbrVi, true, true, VK_CULL_MODE_NONE, pbrPipe) &&
            makePipe(linV, linF, lineLayout, VK_PRIMITIVE_TOPOLOGY_LINE_LIST, linVi, true, false, VK_CULL_MODE_NONE, linePipe);

        vkDestroyShaderModule(device, skyV, nullptr); vkDestroyShaderModule(device, skyF, nullptr);
        vkDestroyShaderModule(device, pbrV, nullptr); vkDestroyShaderModule(device, pbrF, nullptr);
        vkDestroyShaderModule(device, linV, nullptr); vkDestroyShaderModule(device, linF, nullptr);
        if (!ok) return false;

        // 2048x2048 directional shadow map image, view, sampler, render pass, framebuffer, pipeline
        VkImageCreateInfo si{};
        si.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        si.imageType = VK_IMAGE_TYPE_2D;
        si.extent = {kVkShadowSize, kVkShadowSize, 1};
        si.mipLevels = 1;
        si.arrayLayers = 1;
        si.format = VK_FORMAT_D32_SFLOAT;
        si.tiling = VK_IMAGE_TILING_OPTIMAL;
        si.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        si.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        si.samples = VK_SAMPLE_COUNT_1_BIT;
        si.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(device, &si, nullptr, &shadowImage) != VK_SUCCESS) return false;
        VkMemoryRequirements smr{};
        vkGetImageMemoryRequirements(device, shadowImage, &smr);
        VkMemoryAllocateInfo sai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, smr.size, FindMemType(smr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        if (vkAllocateMemory(device, &sai, nullptr, &shadowMem) != VK_SUCCESS) return false;
        vkBindImageMemory(device, shadowImage, shadowMem, 0);

        VkImageViewCreateInfo svi{};
        svi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        svi.image = shadowImage;
        svi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        svi.format = VK_FORMAT_D32_SFLOAT;
        svi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(device, &svi, nullptr, &shadowView) != VK_SUCCESS) return false;

        VkSamplerCreateInfo ssi{};
        ssi.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        ssi.magFilter = VK_FILTER_NEAREST;
        ssi.minFilter = VK_FILTER_NEAREST;
        ssi.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        ssi.addressModeU = ssi.addressModeV = ssi.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        ssi.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        if (vkCreateSampler(device, &ssi, nullptr, &shadowSampler) != VK_SUCCESS) return false;

        VkAttachmentDescription sAtt{};
        sAtt.format = VK_FORMAT_D32_SFLOAT;
        sAtt.samples = VK_SAMPLE_COUNT_1_BIT;
        sAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        sAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        sAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        sAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        sAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        sAtt.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentReference sDepRef{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sSub{};
        sSub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sSub.pDepthStencilAttachment = &sDepRef;
        VkSubpassDependency sDeps[2]{};
        sDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        sDeps[0].dstSubpass = 0;
        sDeps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        sDeps[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        sDeps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        sDeps[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        sDeps[1].srcSubpass = 0;
        sDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        sDeps[1].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        sDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        sDeps[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        sDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo srpi{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, nullptr, 0, 1, &sAtt, 1, &sSub, 2, sDeps};
        if (vkCreateRenderPass(device, &srpi, nullptr, &shadowRenderPass) != VK_SUCCESS) return false;

        VkFramebufferCreateInfo sfb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, shadowRenderPass, 1, &shadowView, kVkShadowSize, kVkShadowSize, 1};
        if (vkCreateFramebuffer(device, &sfb, nullptr, &shadowFramebuffer) != VK_SUCCESS) return false;

        auto shV = CreateShaderModule(VkSpv::k_shadow_vert, VkSpv::k_shadow_vert_size);
        auto shF = CreateShaderModule(VkSpv::k_shadow_frag, VkSpv::k_shadow_frag_size);
        VkPipelineShaderStageCreateInfo shStages[2]{
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, shV, "main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, shF, "main", nullptr},
        };
        VkPipelineInputAssemblyStateCreateInfo shIa{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
        VkPipelineRasterizationStateCreateInfo shRs{};
        shRs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        shRs.polygonMode = VK_POLYGON_MODE_FILL;
        shRs.cullMode = VK_CULL_MODE_NONE;
        shRs.frontFace = VK_FRONT_FACE_CLOCKWISE;
        shRs.depthBiasEnable = VK_TRUE;
        shRs.depthBiasConstantFactor = 1.25f;
        shRs.depthBiasSlopeFactor = 1.75f;
        shRs.lineWidth = 1.0f;
        VkPipelineDepthStencilStateCreateInfo shDs{};
        shDs.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        shDs.depthTestEnable = VK_TRUE;
        shDs.depthWriteEnable = VK_TRUE;
        shDs.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        VkPipelineColorBlendStateCreateInfo shCb{};
        shCb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        VkGraphicsPipelineCreateInfo sgpi{};
        sgpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        sgpi.stageCount = 2;
        sgpi.pStages = shStages;
        sgpi.pVertexInputState = &pbrVi;
        sgpi.pInputAssemblyState = &shIa;
        sgpi.pViewportState = &vpState;
        sgpi.pRasterizationState = &shRs;
        sgpi.pMultisampleState = &ms;
        sgpi.pDepthStencilState = &shDs;
        sgpi.pColorBlendState = &shCb;
        sgpi.pDynamicState = &dyn;
        sgpi.layout = pbrLayout;
        sgpi.renderPass = shadowRenderPass;
        const bool shOk = (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &sgpi, nullptr, &shadowPipe) == VK_SUCCESS);
        vkDestroyShaderModule(device, shV, nullptr);
        vkDestroyShaderModule(device, shF, nullptr);
        return shOk;
    }

    const GpuMeshVk* ResolveMesh(const Entity& e) {
        if (e.primitive == PrimitiveType::CustomMesh) {
            if (e.meshPath.empty()) return nullptr;
            if (auto it = customMeshes.find(e.meshPath); it != customMeshes.end()) return &it->second;
            if (failedMeshes.count(e.meshPath)) return nullptr;
            std::string err;
            auto md = ModelLoader::LoadCached(e.meshPath, err);
            GpuMeshVk gm;
            if (!md || !UploadMesh(*md, gm)) {
                failedMeshes.insert(e.meshPath);
                return nullptr;
            }
            auto [it, _] = customMeshes.emplace(e.meshPath, gm);
            stats.loadedCustomMeshes = static_cast<uint32_t>(customMeshes.size());
            return &it->second;
        }
        if (auto it = primMeshes.find(static_cast<int>(e.primitive)); it != primMeshes.end()) return &it->second;
        return nullptr;
    }

    VkDescriptorSet ResolveTexDescSet(const std::string& path, uint32_t frameIdx, bool& outHasTex) {
        outHasTex = false;
        if (path.empty()) return whiteDescSets[frameIdx];
        if (auto it = textures.find(path); it != textures.end()) {
            outHasTex = true;
            return it->second.descSets[frameIdx];
        }
        if (failedTextures.count(path) || textures.size() * kMaxFramesInFlight >= kMaxTexDescriptors - 8) return whiteDescSets[frameIdx];
        ImageRGBA img;
        std::string err;
        if (!ImageIO::LoadImage(path, img, err) || img.width == 0 || img.height == 0) {
            failedTextures.insert(path);
            return whiteDescSets[frameIdx];
        }
        GpuTexVk gt;
        if (!UploadTexture(img.pixels.data(), img.width, img.height, gt)) {
            failedTextures.insert(path);
            return whiteDescSets[frameIdx];
        }
        for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
            gt.descSets[i] = AllocTexDescSet(gt.view, i);
            if (!gt.descSets[i]) {
                DestroyTex(gt);
                failedTextures.insert(path);
                return whiteDescSets[frameIdx];
            }
        }
        auto [it, _] = textures.emplace(path, gt);
        stats.loadedTextures = static_cast<uint32_t>(textures.size());
        outHasTex = true;
        return it->second.descSets[frameIdx];
    }

    bool ReadbackSwapImage(VkImage srcImg, ImageRGBA& outImg) {
        const VkDeviceSize sz = static_cast<VkDeviceSize>(width) * height * 4u;
        VkBuffer readBuf = VK_NULL_HANDLE;
        VkDeviceMemory readMem = VK_NULL_HANDLE;
        if (!CreateBuffer(sz, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          readBuf, readMem)) {
            return false;
        }
        VkCommandBuffer cb = BeginOneShot();
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = srcImg;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);

        VkBufferImageCopy reg{};
        reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        reg.imageExtent = {width, height, 1};
        vkCmdCopyImageToBuffer(cb, srcImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readBuf, 1, &reg);

        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        EndOneShot(cb);

        void* ptr = nullptr;
        vkMapMemory(device, readMem, 0, sz, 0, &ptr);
        outImg.width = width;
        outImg.height = height;
        outImg.pixels.resize(static_cast<size_t>(sz));
        std::memcpy(outImg.pixels.data(), ptr, static_cast<size_t>(sz));
        vkUnmapMemory(device, readMem);

        if (swapFormat == VK_FORMAT_B8G8R8A8_UNORM || swapFormat == VK_FORMAT_B8G8R8A8_SRGB) {
            for (size_t i = 0; i + 3 < outImg.pixels.size(); i += 4) {
                std::swap(outImg.pixels[i + 0], outImg.pixels[i + 2]);
                outImg.pixels[i + 3] = 255;
            }
        }
        vkDestroyBuffer(device, readBuf, nullptr);
        vkFreeMemory(device, readMem, nullptr);
        return true;
    }
};

VulkanRenderer::VulkanRenderer() : impl_(std::make_unique<Impl>()) {}
VulkanRenderer::~VulkanRenderer() { Shutdown(); }

bool VulkanRenderer::Initialize(
    void* nativeHwnd, uint32_t width, uint32_t height, std::string& outError,
    const InitProgressCallback& progressCb) {
    Shutdown();
    if (!nativeHwnd) { outError = "VulkanRenderer: null native window/surface handle."; return false; }
    if (progressCb) progressCb(0.1f, "Creating Vulkan instance...");

    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "Pi Engine";
    appInfo.apiVersion = VK_API_VERSION_1_2;

#if defined(_WIN32)
    const char* instExts[]{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
#elif defined(__ANDROID__)
    const char* instExts[]{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
#elif defined(__APPLE__)
    const char* instExts[]{VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_METAL_SURFACE_EXTENSION_NAME};
#elif defined(__linux__)
    const char* instExts[]{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_XLIB_SURFACE_EXTENSION_NAME};
#else
    const char* instExts[]{VK_KHR_SURFACE_EXTENSION_NAME};
#endif
    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &appInfo;
    ici.enabledExtensionCount = static_cast<uint32_t>(sizeof(instExts) / sizeof(instExts[0]));
    ici.ppEnabledExtensionNames = instExts;
    if (vkCreateInstance(&ici, nullptr, &impl_->instance) != VK_SUCCESS) {
        outError = "vkCreateInstance failed (check Vulkan runtime driver).";
        return false;
    }

#if defined(_WIN32)
    HWND hwnd = static_cast<HWND>(nativeHwnd);
    VkWin32SurfaceCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    sci.hinstance = GetModuleHandleW(nullptr);
    sci.hwnd = hwnd;
    if (vkCreateWin32SurfaceKHR(impl_->instance, &sci, nullptr, &impl_->surface) != VK_SUCCESS) {
        outError = "vkCreateWin32SurfaceKHR failed.";
        return false;
    }
#elif defined(__ANDROID__)
    VkAndroidSurfaceCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    sci.window = static_cast<ANativeWindow*>(nativeHwnd);
    if (vkCreateAndroidSurfaceKHR(impl_->instance, &sci, nullptr, &impl_->surface) != VK_SUCCESS) {
        outError = "vkCreateAndroidSurfaceKHR failed.";
        return false;
    }
#elif defined(__APPLE__)
    VkMetalSurfaceCreateInfoEXT sci{};
    sci.sType = VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT;
    sci.pLayer = nativeHwnd;
    if (vkCreateMetalSurfaceEXT(impl_->instance, &sci, nullptr, &impl_->surface) != VK_SUCCESS) {
        outError = "vkCreateMetalSurfaceEXT failed.";
        return false;
    }
#elif defined(__linux__)
    struct XlibHandle { Display* display; Window window; };
    const auto* xh = static_cast<const XlibHandle*>(nativeHwnd);
    VkXlibSurfaceCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
    sci.dpy = xh->display;
    sci.window = xh->window;
    if (vkCreateXlibSurfaceKHR(impl_->instance, &sci, nullptr, &impl_->surface) != VK_SUCCESS) {
        outError = "vkCreateXlibSurfaceKHR failed.";
        return false;
    }
#else
    outError = "Unsupported Vulkan windowing platform.";
    return false;
#endif

    uint32_t devCount = 0;
    vkEnumeratePhysicalDevices(impl_->instance, &devCount, nullptr);
    if (devCount == 0) {
        outError = "No Vulkan-capable GPU found.";
        return false;
    }
    std::vector<VkPhysicalDevice> devs(devCount);
    vkEnumeratePhysicalDevices(impl_->instance, &devCount, devs.data());

    // Prefer discrete GPU supporting graphics + present
    for (VkPhysicalDevice d : devs) {
        uint32_t qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(d, &qCount, nullptr);
        std::vector<VkQueueFamilyProperties> qps(qCount);
        vkGetPhysicalDeviceQueueFamilyProperties(d, &qCount, qps.data());
        for (uint32_t qi = 0; qi < qCount; ++qi) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(d, qi, impl_->surface, &present);
            if ((qps[qi].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(d, &props);
                if (impl_->physDev == VK_NULL_HANDLE || props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
                    impl_->physDev = d;
                    impl_->queueFamily = qi;
                }
                break;
            }
        }
    }
    if (impl_->physDev == VK_NULL_HANDLE) {
        outError = "No Vulkan GPU with graphics+present queue found.";
        return false;
    }

    VkPhysicalDeviceProperties props{};
    VkPhysicalDeviceMemoryProperties mp{};
    VkPhysicalDeviceFeatures supportedFeats{};
    vkGetPhysicalDeviceProperties(impl_->physDev, &props);
    vkGetPhysicalDeviceMemoryProperties(impl_->physDev, &mp);
    vkGetPhysicalDeviceFeatures(impl_->physDev, &supportedFeats);
    const bool useAnisotropy = (supportedFeats.samplerAnisotropy == VK_TRUE) && (props.limits.maxSamplerAnisotropy >= 1.0f);
    VkPhysicalDeviceFeatures enabledFeats{};
    if (useAnisotropy) enabledFeats.samplerAnisotropy = VK_TRUE;
    uint64_t vram = 0;
    for (uint32_t i = 0; i < mp.memoryHeapCount; ++i) {
        if (mp.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) vram += mp.memoryHeaps[i].size;
    }
    impl_->stats.backendName = "Vulkan";
    impl_->stats.adapterName = props.deviceName;
    impl_->stats.dedicatedVramMB = static_cast<uint32_t>(vram / (1024ull * 1024ull));
    char verBuf[32]{};
    std::snprintf(verBuf, sizeof(verBuf), "Vulkan %u.%u", VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion));
    impl_->stats.featureLevel = verBuf;

    float qPrio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, impl_->queueFamily, 1, &qPrio};
    const char* devExts[]{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = devExts;
    dci.pEnabledFeatures = &enabledFeats;
    if (vkCreateDevice(impl_->physDev, &dci, nullptr, &impl_->device) != VK_SUCCESS) {
        outError = "vkCreateDevice failed.";
        return false;
    }
    vkGetDeviceQueue(impl_->device, impl_->queueFamily, 0, &impl_->queue);

    // Command pool & buffers
    VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, impl_->queueFamily};
    if (vkCreateCommandPool(impl_->device, &cpi, nullptr, &impl_->cmdPool) != VK_SUCCESS) {
        outError = "vkCreateCommandPool failed.";
        return false;
    }
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, impl_->cmdPool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, kMaxFramesInFlight};
    vkAllocateCommandBuffers(impl_->device, &cbai, impl_->cmdBufs);

    VkSemaphoreCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        vkCreateSemaphore(impl_->device, &si, nullptr, &impl_->imgAvailSems[i]);
        vkCreateSemaphore(impl_->device, &si, nullptr, &impl_->renderDoneSems[i]);
        vkCreateFence(impl_->device, &fi, nullptr, &impl_->inFlightFences[i]);
    }

    // Descriptor pool & sampler
    VkDescriptorPoolSize poolSizes[2]{
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kMaxTexDescriptors + 16},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, (kMaxTexDescriptors * 2) + 16},
    };
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, kMaxTexDescriptors + 16, 2, poolSizes};
    vkCreateDescriptorPool(impl_->device, &dpci, nullptr, &impl_->descPool);

    VkSamplerCreateInfo sampInfo{};
    sampInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampInfo.magFilter = VK_FILTER_LINEAR;
    sampInfo.minFilter = VK_FILTER_LINEAR;
    sampInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampInfo.addressModeU = sampInfo.addressModeV = sampInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampInfo.maxLod = VK_LOD_CLAMP_NONE;
    if (useAnisotropy) {
        sampInfo.anisotropyEnable = VK_TRUE;
        sampInfo.maxAnisotropy = std::min(16.0f, props.limits.maxSamplerAnisotropy);
    }
    vkCreateSampler(impl_->device, &sampInfo, nullptr, &impl_->sampler);

    // Query swap format via swapchain helper -> create render pass + pipelines + framebuffers
    uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(impl_->physDev, impl_->surface, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(std::max(1u, fmtCount));
    vkGetPhysicalDeviceSurfaceFormatsKHR(impl_->physDev, impl_->surface, &fmtCount, fmts.data());
    impl_->swapFormat = fmts[0].format;
    for (const auto& f : fmts) {
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            impl_->swapFormat = f.format;
            break;
        }
    }

    if (progressCb) progressCb(0.55f, "Creating Vulkan SPIR-V pipelines...");
    if (!impl_->CreatePipelines()) {
        outError = "Failed to create Vulkan SPIR-V graphics pipelines.";
        return false;
    }
    if (!impl_->CreateSwapchainAndFramebuffers(std::max(width, 4u), std::max(height, 4u))) {
        outError = "Failed to create Vulkan swap chain & framebuffers.";
        return false;
    }

    // Per-frame UBOs and line descriptors
    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        impl_->CreateBuffer(sizeof(FrameUBOData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            impl_->frameUbo[i], impl_->frameUboMem[i]);
        vkMapMemory(impl_->device, impl_->frameUboMem[i], 0, sizeof(FrameUBOData), 0, &impl_->frameUboMapped[i]);

        impl_->CreateBuffer(sizeof(LineUBOData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            impl_->lineUbo[i], impl_->lineUboMem[i]);
        vkMapMemory(impl_->device, impl_->lineUboMem[i], 0, sizeof(LineUBOData), 0, &impl_->lineUboMapped[i]);

        VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, impl_->descPool, 1, &impl_->lineDescLayout};
        vkAllocateDescriptorSets(impl_->device, &dsai, &impl_->lineDescSets[i]);
        VkDescriptorBufferInfo bi{impl_->lineUbo[i], 0, sizeof(LineUBOData)};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, impl_->lineDescSets[i], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bi, nullptr};
        vkUpdateDescriptorSets(impl_->device, 1, &w, 0, nullptr);
    }

    // 1x1 white fallback texture + descriptor sets
    const uint32_t whitePx = 0xFFFFFFFFu;
    impl_->UploadTexture(reinterpret_cast<const uint8_t*>(&whitePx), 1, 1, impl_->whiteTex);
    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        impl_->whiteDescSets[i] = impl_->AllocTexDescSet(impl_->whiteTex.view, i);
    }

    // Built-in primitive meshes
    for (PrimitiveType pt : {PrimitiveType::Cube, PrimitiveType::Sphere, PrimitiveType::Pyramid,
                             PrimitiveType::Plane, PrimitiveType::Cylinder, PrimitiveType::Capsule}) {
        GpuMeshVk gm;
        if (impl_->UploadMesh(MeshGenerator::CreatePrimitive(pt), gm)) {
            impl_->primMeshes.emplace(static_cast<int>(pt), gm);
        }
    }
    impl_->baseGridLines = MeshGenerator::CreateWorldGrid(24, 1.0f);

    impl_->startTime = std::chrono::steady_clock::now();
    impl_->initialized = true;
    Logger::Instance().Info("Vulkan renderer initialized: " + impl_->stats.adapterName +
                            " (" + std::to_string(impl_->stats.dedicatedVramMB) + " MB VRAM, " +
                            impl_->stats.featureLevel + ")");
    if (progressCb) progressCb(1.0f, "Vulkan ready.");
    return true;
}

void VulkanRenderer::Resize(uint32_t width, uint32_t height) {
    if (!impl_->initialized) return;
    width = std::max(width, 4u);
    height = std::max(height, 4u);
    if (width == impl_->width && height == impl_->height) return;
    impl_->RecreateSwapchain(width, height);
}

bool VulkanRenderer::RenderFrame(
    const Scene& scene, const Camera& camera, uint32_t selectedEntityId, const RenderOptions& options) {
    if (!impl_->initialized) return false;
    if (!impl_->swapchain) {
        if (!impl_->RecreateSwapchain(impl_->width, impl_->height)) return false;
    }

    const auto now = std::chrono::steady_clock::now();
    if (impl_->hasLastFrame) {
        const float ms = std::chrono::duration<float, std::milli>(now - impl_->lastFrameTime).count();
        impl_->stats.frameTimeMs = ms;
        impl_->stats.fps = (ms > 0.01f) ? (1000.0f / ms) : 0.0f;
    }
    impl_->lastFrameTime = now;
    impl_->hasLastFrame = true;
    const float tSec = std::chrono::duration<float>(now - impl_->startTime).count();

    const uint32_t fi = impl_->currentFrame;
    vkWaitForFences(impl_->device, 1, &impl_->inFlightFences[fi], VK_TRUE, UINT64_MAX);

    uint32_t imgIdx = 0;
    VkResult acq = vkAcquireNextImageKHR(impl_->device, impl_->swapchain, UINT64_MAX, impl_->imgAvailSems[fi], VK_NULL_HANDLE, &imgIdx);
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
        impl_->RecreateSwapchain(impl_->width, impl_->height);
        return false;
    }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) return false;

    vkResetFences(impl_->device, 1, &impl_->inFlightFences[fi]);

    // Update FrameUBO
    const LightingSettings& l = scene.Lighting();
    const float az = l.sunAzimuthDeg * kDegToRad;
    const float el = l.sunElevationDeg * kDegToRad;
    const float cosEl = std::cos(el);
    DirectX::XMFLOAT3 sunDir{};
    DirectX::XMStoreFloat3(&sunDir, DirectX::XMVector3Normalize(
        DirectX::XMVectorSet(std::sin(az) * cosEl, std::sin(el), std::cos(az) * cosEl, 0.0f)));

    const auto camPos = camera.GetPosition();
    const auto camTgt = camera.GetTarget();
    const float aspect = static_cast<float>(impl_->width) / static_cast<float>(std::max(1u, impl_->height));
    const auto view = DirectX::XMMatrixLookAtLH(
        DirectX::XMVectorSet(camPos[0], camPos[1], camPos[2], 1.0f),
        DirectX::XMVectorSet(camTgt[0], camTgt[1], camTgt[2], 1.0f),
        DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
    const auto proj = DirectX::XMMatrixPerspectiveFovLH(
        camera.GetFovDeg() * kDegToRad, aspect, camera.GetNearPlane(), std::max(camera.GetFarPlane(), 600.0f));
    const auto vp = view * proj;
    const auto invVp = DirectX::XMMatrixInverse(nullptr, vp);

    FrameUBOData ubo{};
    StoreColMajor(vp, ubo.viewProj);
    StoreColMajor(invVp, ubo.invViewProj);
    const auto shadowUp = (std::fabs(sunDir.y) > 0.99f)
        ? DirectX::XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f)
        : DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    const auto lightEye = DirectX::XMVectorSet(sunDir.x * 65.0f, sunDir.y * 65.0f, sunDir.z * 65.0f, 1.0f);
    const auto lightView = DirectX::XMMatrixLookAtLH(lightEye, DirectX::XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f), shadowUp);
    const auto lightProj = DirectX::XMMatrixOrthographicLH(90.0f, 90.0f, 1.0f, 180.0f);
    StoreColMajor(lightView * lightProj, ubo.lightViewProj);
    ubo.camPosTime[0] = camPos[0]; ubo.camPosTime[1] = camPos[1]; ubo.camPosTime[2] = camPos[2]; ubo.camPosTime[3] = tSec;
    ubo.sunDirInt[0] = sunDir.x; ubo.sunDirInt[1] = sunDir.y; ubo.sunDirInt[2] = sunDir.z; ubo.sunDirInt[3] = l.sunIntensity;
    ubo.sunColorAmb[0] = l.sunColor[0]; ubo.sunColorAmb[1] = l.sunColor[1]; ubo.sunColorAmb[2] = l.sunColor[2]; ubo.sunColorAmb[3] = l.ambientIntensity;
    ubo.bgFog[0] = l.backgroundColor[0]; ubo.bgFog[1] = l.backgroundColor[1]; ubo.bgFog[2] = l.backgroundColor[2]; ubo.bgFog[3] = l.fogDensity;
    ubo.cloudParams[0] = l.cloudCoverage; ubo.cloudParams[1] = l.cloudDensity; ubo.cloudParams[2] = l.cloudWindSpeed; ubo.cloudParams[3] = l.exposure;
    uint32_t lc = 0;
    for (const Entity& e : scene.Entities()) {
        if (!e.visible || !e.light.enabled || lc >= kMaxLocalLights || e.light.type == LightType::Directional) continue;
        const auto wt = scene.ComputeWorldTransform(e.id);
        ubo.lightPosRange[lc][0] = wt.position[0]; ubo.lightPosRange[lc][1] = wt.position[1];
        ubo.lightPosRange[lc][2] = wt.position[2]; ubo.lightPosRange[lc][3] = std::max(0.5f, e.light.range);
        ubo.lightColInt[lc][0] = e.light.color[0]; ubo.lightColInt[lc][1] = e.light.color[1];
        ubo.lightColInt[lc][2] = e.light.color[2]; ubo.lightColInt[lc][3] = e.light.intensity;
        ++lc;
    }
    ubo.lightCount[0] = static_cast<float>(lc);
    std::memcpy(impl_->frameUboMapped[fi], &ubo, sizeof(ubo));

    LineUBOData lubo{};
    StoreColMajor(vp, lubo.viewProj);
    std::memcpy(impl_->lineUboMapped[fi], &lubo, sizeof(lubo));

    // Pre-resolve entities so staging copies happen cleanly outside render pass
    struct DrawItem {
        const Entity* ent;
        const GpuMeshVk* mesh;
        VkDescriptorSet ds;
        bool hasTex;
    };
    std::vector<DrawItem> drawsList;
    const Entity* selectedEnt = nullptr;
    const GpuMeshVk* selectedMesh = nullptr;
    for (const Entity& e : scene.Entities()) {
        if (!e.visible || !scene.IsWorldVisible(e.id) || e.primitive == PrimitiveType::Empty) continue;
        const GpuMeshVk* gm = impl_->ResolveMesh(e);
        if (!gm) continue;
        bool hasTex = false;
        VkDescriptorSet ds = impl_->ResolveTexDescSet(e.material.texturePath, fi, hasTex);
        drawsList.push_back({&e, gm, ds, hasTex});
        if (e.id == selectedEntityId) { selectedEnt = &e; selectedMesh = gm; }
    }

    // Build line vertices
    std::vector<LineVertex> lines;
    if (options.showGrid) lines.insert(lines.end(), impl_->baseGridLines.begin(), impl_->baseGridLines.end());
    if (selectedEnt && options.showSelectionBounds && selectedMesh) {
        const auto wt = scene.ComputeWorldTransform(selectedEnt->id);
        std::array<float, 3> mn{wt.position[0] + selectedMesh->bmin[0] * wt.scale[0], wt.position[1] + selectedMesh->bmin[1] * wt.scale[1], wt.position[2] + selectedMesh->bmin[2] * wt.scale[2]};
        std::array<float, 3> mx{wt.position[0] + selectedMesh->bmax[0] * wt.scale[0], wt.position[1] + selectedMesh->bmax[1] * wt.scale[1], wt.position[2] + selectedMesh->bmax[2] * wt.scale[2]};
        AppendLineBox(lines, mn, mx, {0.98f, 0.78f, 0.22f});
    }
    if (impl_->camPreviewCurve.size() >= 2) {
        for (size_t i = 0; i + 1 < impl_->camPreviewCurve.size(); ++i) {
            lines.push_back({impl_->camPreviewCurve[i], {0.22f, 0.65f, 1.0f}});
            lines.push_back({impl_->camPreviewCurve[i + 1], {0.22f, 0.65f, 1.0f}});
        }
    }
    if (selectedEnt && options.showTransformGizmo) {
        AppendGizmoLines(lines, scene.ComputeWorldTransform(selectedEnt->id).position, 1.4f, options.highlightedAxis);
    }
    if (!lines.empty()) {
        const uint32_t needed = static_cast<uint32_t>(lines.size());
        if (needed > impl_->lineVbCap[fi]) {
            if (impl_->lineVb[fi]) { vkUnmapMemory(impl_->device, impl_->lineVbMem[fi]); vkDestroyBuffer(impl_->device, impl_->lineVb[fi], nullptr); vkFreeMemory(impl_->device, impl_->lineVbMem[fi], nullptr); }
            impl_->lineVbCap[fi] = std::max(needed * 2u, 4096u);
            impl_->CreateBuffer(impl_->lineVbCap[fi] * sizeof(LineVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                impl_->lineVb[fi], impl_->lineVbMem[fi]);
            vkMapMemory(impl_->device, impl_->lineVbMem[fi], 0, impl_->lineVbCap[fi] * sizeof(LineVertex), 0, &impl_->lineVbMapped[fi]);
        }
        std::memcpy(impl_->lineVbMapped[fi], lines.data(), lines.size() * sizeof(LineVertex));
    }

    VkCommandBuffer cb = impl_->cmdBufs[fi];
    vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vkBeginCommandBuffer(cb, &bi);

    // 0. 2048x2048 Directional Shadow Map Pass
    if (impl_->shadowPipe && impl_->shadowRenderPass && impl_->shadowFramebuffer) {
        VkClearValue shClear{};
        shClear.depthStencil = {1.0f, 0};
        VkRenderPassBeginInfo srpbi{};
        srpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        srpbi.renderPass = impl_->shadowRenderPass;
        srpbi.framebuffer = impl_->shadowFramebuffer;
        srpbi.renderArea = {{0, 0}, {kVkShadowSize, kVkShadowSize}};
        srpbi.clearValueCount = 1;
        srpbi.pClearValues = &shClear;
        vkCmdBeginRenderPass(cb, &srpbi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport svp{0.0f, 0.0f, static_cast<float>(kVkShadowSize), static_cast<float>(kVkShadowSize), 0.0f, 1.0f};
        VkRect2D ssc{{0, 0}, {kVkShadowSize, kVkShadowSize}};
        vkCmdSetViewport(cb, 0, 1, &svp);
        vkCmdSetScissor(cb, 0, 1, &ssc);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, impl_->shadowPipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, impl_->pbrLayout, 0, 1, &impl_->whiteDescSets[fi], 0, nullptr);
        for (const auto& d : drawsList) {
            ObjPushConstants pc{};
            StoreColMajor(BuildEntityWorld(scene.ComputeWorldTransform(d.ent->id)), pc.model);
            vkCmdPushConstants(cb, impl_->pbrLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
            VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cb, 0, 1, &d.mesh->vb, &off);
            vkCmdBindIndexBuffer(cb, d.mesh->ib, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cb, d.mesh->indexCount, 1, 0, 0, 0);
        }
        vkCmdEndRenderPass(cb);
    }

    VkClearValue clears[2]{};
    clears[0].color = {{l.backgroundColor[0], l.backgroundColor[1], l.backgroundColor[2], 1.0f}};
    clears[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo rpbi{};
    rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpbi.renderPass = impl_->renderPass;
    rpbi.framebuffer = impl_->framebuffers[imgIdx];
    rpbi.renderArea = {{0, 0}, impl_->swapExtent};
    rpbi.clearValueCount = 2;
    rpbi.pClearValues = clears;
    vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

    // Negative viewport height flips Y to match DirectXMath LH clip-space!
    VkViewport vpState{0.0f, static_cast<float>(impl_->swapExtent.height),
                       static_cast<float>(impl_->swapExtent.width), -static_cast<float>(impl_->swapExtent.height),
                       0.0f, 1.0f};
    VkRect2D sc{{0, 0}, impl_->swapExtent};
    vkCmdSetViewport(cb, 0, 1, &vpState);
    vkCmdSetScissor(cb, 0, 1, &sc);

    // Sky pass
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, impl_->skyPipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, impl_->skyLayout, 0, 1, &impl_->whiteDescSets[fi], 0, nullptr);
    vkCmdDraw(cb, 3, 1, 0, 0);

    // PBR pass with real Gribb-Hartmann view-frustum culling (matches DX12Renderer parity).
    float vpm[16]{};
    StoreColMajor(vp, vpm);
    // Column-major matrix elements: row r, col c is vpm[c * 4 + r]
    auto rowCol = [&](int r, int c) { return vpm[c * 4 + r]; };
    struct FrustumPlane { float a, b, c, d; };
    FrustumPlane planes[6]{
        { rowCol(3,0) + rowCol(0,0), rowCol(3,1) + rowCol(0,1), rowCol(3,2) + rowCol(0,2), rowCol(3,3) + rowCol(0,3) }, // Left
        { rowCol(3,0) - rowCol(0,0), rowCol(3,1) - rowCol(0,1), rowCol(3,2) - rowCol(0,2), rowCol(3,3) - rowCol(0,3) }, // Right
        { rowCol(3,0) + rowCol(1,0), rowCol(3,1) + rowCol(1,1), rowCol(3,2) + rowCol(1,2), rowCol(3,3) + rowCol(1,3) }, // Bottom
        { rowCol(3,0) - rowCol(1,0), rowCol(3,1) - rowCol(1,1), rowCol(3,2) - rowCol(1,2), rowCol(3,3) - rowCol(1,3) }, // Top
        { rowCol(2,0),               rowCol(2,1),               rowCol(2,2),               rowCol(2,3)               }, // Near (0..1 LH depth)
        { rowCol(3,0) - rowCol(2,0), rowCol(3,1) - rowCol(2,1), rowCol(3,2) - rowCol(2,2), rowCol(3,3) - rowCol(2,3) }, // Far
    };
    for (auto& pl : planes) {
        const float len = std::sqrt(pl.a * pl.a + pl.b * pl.b + pl.c * pl.c);
        if (len > 1e-6f) { pl.a /= len; pl.b /= len; pl.c /= len; pl.d /= len; }
    }

    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, impl_->pbrPipe);
    uint32_t draws = 0, tris = 0, culled = 0;
    for (const auto& d : drawsList) {
        const auto wt = scene.ComputeWorldTransform(d.ent->id);
        // World-space bounding sphere test against view frustum (always keep selected entity visible)
        if (d.ent->id != selectedEntityId && d.mesh) {
            const float cx = 0.5f * (d.mesh->bmin[0] + d.mesh->bmax[0]);
            const float cy = 0.5f * (d.mesh->bmin[1] + d.mesh->bmax[1]);
            const float cz = 0.5f * (d.mesh->bmin[2] + d.mesh->bmax[2]);
            const float ex = 0.5f * (d.mesh->bmax[0] - d.mesh->bmin[0]) * std::abs(wt.scale[0]);
            const float ey = 0.5f * (d.mesh->bmax[1] - d.mesh->bmin[1]) * std::abs(wt.scale[1]);
            const float ez = 0.5f * (d.mesh->bmax[2] - d.mesh->bmin[2]) * std::abs(wt.scale[2]);
            const float radius = std::sqrt(ex * ex + ey * ey + ez * ez) + 0.05f;
            const float wx = wt.position[0] + cx * wt.scale[0];
            const float wy = wt.position[1] + cy * wt.scale[1];
            const float wz = wt.position[2] + cz * wt.scale[2];
            bool outside = false;
            for (const auto& pl : planes) {
                if (pl.a * wx + pl.b * wy + pl.c * wz + pl.d < -radius) {
                    outside = true;
                    break;
                }
            }
            if (outside) {
                ++culled;
                continue;
            }
        }
        const auto world = BuildEntityWorld(wt);
        ObjPushConstants pc{};
        StoreColMajor(world, pc.model);
        pc.baseColorRough[0] = d.ent->material.baseColor[0];
        pc.baseColorRough[1] = d.ent->material.baseColor[1];
        pc.baseColorRough[2] = d.ent->material.baseColor[2];
        pc.baseColorRough[3] = d.ent->material.roughness;
        pc.metalFlags[0] = d.ent->material.metallic;
        pc.metalFlags[1] = d.hasTex ? 1.0f : 0.0f;
        pc.metalFlags[2] = (d.ent->id == selectedEntityId && options.showSelectionBounds) ? 1.0f : 0.0f;
        pc.metalFlags[3] = d.ent->material.emissiveIntensity;
        pc.emissive[0] = d.ent->material.emissiveColor[0];
        pc.emissive[1] = d.ent->material.emissiveColor[1];
        pc.emissive[2] = d.ent->material.emissiveColor[2];
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, impl_->pbrLayout, 0, 1, &d.ds, 0, nullptr);
        vkCmdPushConstants(cb, impl_->pbrLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        VkDeviceSize off = 0;
        vkCmdBindVertexBuffers(cb, 0, 1, &d.mesh->vb, &off);
        vkCmdBindIndexBuffer(cb, d.mesh->ib, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cb, d.mesh->indexCount, 1, 0, 0, 0);
        ++draws;
        tris += d.mesh->indexCount / 3u;
    }

    // Line overlay pass
    if (!lines.empty() && impl_->lineVb[fi]) {
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, impl_->linePipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, impl_->lineLayout, 0, 1, &impl_->lineDescSets[fi], 0, nullptr);
        VkDeviceSize off = 0;
        vkCmdBindVertexBuffers(cb, 0, 1, &impl_->lineVb[fi], &off);
        vkCmdDraw(cb, static_cast<uint32_t>(lines.size()), 1, 0, 0);
    }

    vkCmdEndRenderPass(cb);
    vkEndCommandBuffer(cb);

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &impl_->imgAvailSems[fi];
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cb;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &impl_->renderDoneSems[fi];
    vkQueueSubmit(impl_->queue, 1, &submit, impl_->inFlightFences[fi]);

    if (!impl_->pendingScreenshot.empty() || impl_->pendingCapture) {
        vkWaitForFences(impl_->device, 1, &impl_->inFlightFences[fi], VK_TRUE, UINT64_MAX);
        ImageRGBA shot;
        std::string sErr;
        if (impl_->ReadbackSwapImage(impl_->swapImages[imgIdx], shot)) {
            if (!impl_->pendingScreenshot.empty()) {
                ImageIO::SaveAuto(impl_->pendingScreenshot, shot.width, shot.height, shot.pixels.data(), sErr);
            }
            if (impl_->pendingCapture) {
                *impl_->pendingCapture = std::move(shot);
                impl_->lastCaptureOk = true;
            }
        }
        impl_->pendingScreenshot.clear();
    }

    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &impl_->renderDoneSems[fi];
    pi.swapchainCount = 1;
    pi.pSwapchains = &impl_->swapchain;
    pi.pImageIndices = &imgIdx;
    VkResult pres = vkQueuePresentKHR(impl_->queue, &pi);
    if (pres == VK_ERROR_OUT_OF_DATE_KHR || pres == VK_SUBOPTIMAL_KHR) {
        impl_->RecreateSwapchain(impl_->width, impl_->height);
    }

    impl_->currentFrame = (fi + 1) % kMaxFramesInFlight;
    impl_->stats.drawCalls = draws;
    impl_->stats.triangles = tris;
    impl_->stats.visibleEntities = draws;
    impl_->stats.culledEntities = culled;
    return true;
}

void VulkanRenderer::RequestScreenshot(const std::string& pngPath) { impl_->pendingScreenshot = pngPath; }

bool VulkanRenderer::CaptureFrameRgba(
    const Scene& scene, const Camera& camera, uint32_t selectedEntityId, const RenderOptions& options, ImageRGBA& outImage) {
    impl_->pendingCapture = &outImage;
    impl_->lastCaptureOk = false;
    const bool ok = RenderFrame(scene, camera, selectedEntityId, options);
    impl_->pendingCapture = nullptr;
    return ok && impl_->lastCaptureOk;
}

void VulkanRenderer::SetCameraPathPreview(
    const std::vector<std::array<float, 3>>& curvePoints,
    const std::vector<std::array<float, 3>>& keyframePoints) {
    impl_->camPreviewCurve = curvePoints;
    impl_->camPreviewKeys = keyframePoints;
}

void VulkanRenderer::InvalidateTexture(const std::string& texturePath) {
    if (!impl_->device) return;
    vkDeviceWaitIdle(impl_->device);
    if (auto it = impl_->textures.find(texturePath); it != impl_->textures.end()) {
        impl_->DestroyTex(it->second);
        impl_->textures.erase(it);
    }
    impl_->failedTextures.erase(texturePath);
    impl_->stats.loadedTextures = static_cast<uint32_t>(impl_->textures.size());
}

void VulkanRenderer::InvalidateMesh(const std::string& meshPath) {
    if (!impl_->device) return;
    vkDeviceWaitIdle(impl_->device);
    if (auto it = impl_->customMeshes.find(meshPath); it != impl_->customMeshes.end()) {
        impl_->DestroyMesh(it->second);
        impl_->customMeshes.erase(it);
    }
    impl_->failedMeshes.erase(meshPath);
    impl_->stats.loadedCustomMeshes = static_cast<uint32_t>(impl_->customMeshes.size());
}

void VulkanRenderer::Shutdown() {
    if (!impl_) return;
    if (impl_->device) {
        vkDeviceWaitIdle(impl_->device);
        for (auto& [_, t] : impl_->textures) impl_->DestroyTex(t);
        impl_->textures.clear();
        impl_->failedTextures.clear();
        impl_->DestroyTex(impl_->whiteTex);
        for (auto& [_, m] : impl_->customMeshes) impl_->DestroyMesh(m);
        impl_->customMeshes.clear();
        impl_->failedMeshes.clear();
        for (auto& [_, m] : impl_->primMeshes) impl_->DestroyMesh(m);
        impl_->primMeshes.clear();
        for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
            if (impl_->lineVb[i]) { vkUnmapMemory(impl_->device, impl_->lineVbMem[i]); vkDestroyBuffer(impl_->device, impl_->lineVb[i], nullptr); vkFreeMemory(impl_->device, impl_->lineVbMem[i], nullptr); impl_->lineVb[i] = VK_NULL_HANDLE; }
            impl_->lineVbMem[i] = VK_NULL_HANDLE; impl_->lineVbMapped[i] = nullptr; impl_->lineVbCap[i] = 0;
            if (impl_->lineUbo[i]) { vkUnmapMemory(impl_->device, impl_->lineUboMem[i]); vkDestroyBuffer(impl_->device, impl_->lineUbo[i], nullptr); vkFreeMemory(impl_->device, impl_->lineUboMem[i], nullptr); impl_->lineUbo[i] = VK_NULL_HANDLE; }
            impl_->lineUboMem[i] = VK_NULL_HANDLE; impl_->lineUboMapped[i] = nullptr;
            if (impl_->frameUbo[i]) { vkUnmapMemory(impl_->device, impl_->frameUboMem[i]); vkDestroyBuffer(impl_->device, impl_->frameUbo[i], nullptr); vkFreeMemory(impl_->device, impl_->frameUboMem[i], nullptr); impl_->frameUbo[i] = VK_NULL_HANDLE; }
            impl_->frameUboMem[i] = VK_NULL_HANDLE; impl_->frameUboMapped[i] = nullptr;
            if (impl_->imgAvailSems[i]) { vkDestroySemaphore(impl_->device, impl_->imgAvailSems[i], nullptr); impl_->imgAvailSems[i] = VK_NULL_HANDLE; }
            if (impl_->renderDoneSems[i]) { vkDestroySemaphore(impl_->device, impl_->renderDoneSems[i], nullptr); impl_->renderDoneSems[i] = VK_NULL_HANDLE; }
            if (impl_->inFlightFences[i]) { vkDestroyFence(impl_->device, impl_->inFlightFences[i], nullptr); impl_->inFlightFences[i] = VK_NULL_HANDLE; }
        }
        impl_->CleanupSwapchain();
        if (impl_->shadowPipe) { vkDestroyPipeline(impl_->device, impl_->shadowPipe, nullptr); impl_->shadowPipe = VK_NULL_HANDLE; }
        if (impl_->shadowFramebuffer) { vkDestroyFramebuffer(impl_->device, impl_->shadowFramebuffer, nullptr); impl_->shadowFramebuffer = VK_NULL_HANDLE; }
        if (impl_->shadowRenderPass) { vkDestroyRenderPass(impl_->device, impl_->shadowRenderPass, nullptr); impl_->shadowRenderPass = VK_NULL_HANDLE; }
        if (impl_->shadowSampler) { vkDestroySampler(impl_->device, impl_->shadowSampler, nullptr); impl_->shadowSampler = VK_NULL_HANDLE; }
        if (impl_->shadowView) { vkDestroyImageView(impl_->device, impl_->shadowView, nullptr); impl_->shadowView = VK_NULL_HANDLE; }
        if (impl_->shadowImage) { vkDestroyImage(impl_->device, impl_->shadowImage, nullptr); impl_->shadowImage = VK_NULL_HANDLE; }
        if (impl_->shadowMem) { vkFreeMemory(impl_->device, impl_->shadowMem, nullptr); impl_->shadowMem = VK_NULL_HANDLE; }
        if (impl_->sampler) { vkDestroySampler(impl_->device, impl_->sampler, nullptr); impl_->sampler = VK_NULL_HANDLE; }
        if (impl_->descPool) { vkDestroyDescriptorPool(impl_->device, impl_->descPool, nullptr); impl_->descPool = VK_NULL_HANDLE; }
        if (impl_->linePipe) { vkDestroyPipeline(impl_->device, impl_->linePipe, nullptr); impl_->linePipe = VK_NULL_HANDLE; }
        if (impl_->pbrPipe) { vkDestroyPipeline(impl_->device, impl_->pbrPipe, nullptr); impl_->pbrPipe = VK_NULL_HANDLE; }
        if (impl_->skyPipe) { vkDestroyPipeline(impl_->device, impl_->skyPipe, nullptr); impl_->skyPipe = VK_NULL_HANDLE; }
        if (impl_->lineLayout) { vkDestroyPipelineLayout(impl_->device, impl_->lineLayout, nullptr); impl_->lineLayout = VK_NULL_HANDLE; }
        if (impl_->pbrLayout) { vkDestroyPipelineLayout(impl_->device, impl_->pbrLayout, nullptr); impl_->pbrLayout = VK_NULL_HANDLE; }
        if (impl_->skyLayout) { vkDestroyPipelineLayout(impl_->device, impl_->skyLayout, nullptr); impl_->skyLayout = VK_NULL_HANDLE; }
        if (impl_->lineDescLayout) { vkDestroyDescriptorSetLayout(impl_->device, impl_->lineDescLayout, nullptr); impl_->lineDescLayout = VK_NULL_HANDLE; }
        if (impl_->pbrDescLayout) { vkDestroyDescriptorSetLayout(impl_->device, impl_->pbrDescLayout, nullptr); impl_->pbrDescLayout = VK_NULL_HANDLE; }
        if (impl_->renderPass) { vkDestroyRenderPass(impl_->device, impl_->renderPass, nullptr); impl_->renderPass = VK_NULL_HANDLE; }
        if (impl_->cmdPool) { vkDestroyCommandPool(impl_->device, impl_->cmdPool, nullptr); impl_->cmdPool = VK_NULL_HANDLE; }
        vkDestroyDevice(impl_->device, nullptr);
        impl_->device = VK_NULL_HANDLE;
    }
    if (impl_->surface) { vkDestroySurfaceKHR(impl_->instance, impl_->surface, nullptr); impl_->surface = VK_NULL_HANDLE; }
    if (impl_->instance) { vkDestroyInstance(impl_->instance, nullptr); impl_->instance = VK_NULL_HANDLE; }
    impl_->physDev = VK_NULL_HANDLE;
    impl_->initialized = false;
}

bool VulkanRenderer::IsInitialized() const { return impl_->initialized; }
const RenderStats& VulkanRenderer::Stats() const { return impl_->stats; }

} // namespace Pi

#else // !PI_HAS_VULKAN

namespace Pi {
struct VulkanRenderer::Impl { RenderStats stats{}; };
VulkanRenderer::VulkanRenderer() : impl_(std::make_unique<Impl>()) {}
VulkanRenderer::~VulkanRenderer() = default;
bool VulkanRenderer::Initialize(void*, uint32_t, uint32_t, std::string& outError, const InitProgressCallback&) {
    outError = "Vulkan backend was compiled without Vulkan SDK (PI_HAS_VULKAN=0).";
    return false;
}
void VulkanRenderer::Resize(uint32_t, uint32_t) {}
bool VulkanRenderer::RenderFrame(const Scene&, const Camera&, uint32_t, const RenderOptions&) { return false; }
void VulkanRenderer::RequestScreenshot(const std::string&) {}
bool VulkanRenderer::CaptureFrameRgba(const Scene&, const Camera&, uint32_t, const RenderOptions&, ImageRGBA&) { return false; }
void VulkanRenderer::SetCameraPathPreview(const std::vector<std::array<float, 3>>&, const std::vector<std::array<float, 3>>&) {}
void VulkanRenderer::InvalidateTexture(const std::string&) {}
void VulkanRenderer::InvalidateMesh(const std::string&) {}
void VulkanRenderer::Shutdown() {}
bool VulkanRenderer::IsInitialized() const { return false; }
const RenderStats& VulkanRenderer::Stats() const { return impl_->stats; }
} // namespace Pi

#endif
