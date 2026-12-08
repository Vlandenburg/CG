#include "application.hpp"
#include <imgui.h>
#include <glm/gtc/constants.hpp>
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <fstream>
#include <vector>
#include <cstring>
#include <cmath>

namespace {

constexpr uint32_t SHADOW_MAP_SIZE = 1024;
constexpr VkDeviceSize MODEL_UBO_STRIDE = 256;

struct Mesh {
    VkBuffer vBuf = VK_NULL_HANDLE;
    VmaAllocation vAlloc = VK_NULL_HANDLE;
    VkBuffer iBuf = VK_NULL_HANDLE;
    VmaAllocation iAlloc = VK_NULL_HANDLE;
    uint32_t indexCount = 0;
};

struct TextureResource {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation alloc = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

Mesh sphereMesh, floorMesh;

glm::vec3 camPos = glm::vec3(0.0f, 3.0f, 6.5f);
float camYaw = -90.0f;
float camPitch = -22.0f;
float camFov = 45.0f;

glm::vec3 dirLightDir = glm::vec3(-1.0f, -1.5f, -0.8f);
float dirLightIntensity = 1.0f;
float shadowOrthoSize = 6.0f;

glm::vec3 spotLightPos = glm::vec3(2.5f, 4.0f, 2.5f);
glm::vec3 spotLightDir = glm::vec3(-0.6f, -1.0f, -0.6f);
float spotLightIntensity = 2.5f;
float spotInnerAngle = 15.0f;
float spotOuterAngle = 30.0f;

float depthBiasConstant = 1.25f;
float depthBiasSlope = 1.75f;
float animTime = 0.0f;
int useNonTrivial = 0;
int selectedTexture = 0;

glm::mat4 dirLightVP(1.0f);
glm::mat4 spotLightVP(1.0f);

VkBuffer sceneUboBuffer = VK_NULL_HANDLE;
VmaAllocation sceneUboAlloc = VK_NULL_HANDLE;
void* sceneUboMapped = nullptr;

VkBuffer modelUboBuffer = VK_NULL_HANDLE;
VmaAllocation modelUboAlloc = VK_NULL_HANDLE;
void* modelUboMapped = nullptr;

TextureResource albedoTex1, albedoTex2, specTex, emissiveTex, blackDummyTex;
TextureResource dirShadowMap, spotShadowMap;
VkSampler textureSampler = VK_NULL_HANDLE;
VkSampler shadowSampler = VK_NULL_HANDLE;

VkDescriptorSetLayout sceneLayout = VK_NULL_HANDLE;
VkDescriptorSetLayout modelLayout = VK_NULL_HANDLE;
VkDescriptorPool descPool = VK_NULL_HANDLE;
VkDescriptorSet sceneSet = VK_NULL_HANDLE;
VkDescriptorSet matSet1 = VK_NULL_HANDLE;
VkDescriptorSet matSet2 = VK_NULL_HANDLE;

VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
VkPipeline graphicsPipeline = VK_NULL_HANDLE;
VkPipelineLayout shadowPipelineLayout = VK_NULL_HANDLE;
VkPipeline shadowPipeline = VK_NULL_HANDLE;

PFN_vkCmdBeginRendering pfnCmdBeginRendering = nullptr;
PFN_vkCmdEndRendering pfnCmdEndRendering = nullptr;

std::vector<char> readFile(const std::string& filename) {
    std::vector<std::string> paths = { filename, "shaders/" + filename, "../shaders/" + filename, "C:/Users/Vladislav/Desktop/CG/cg-lab1/shaders/" + filename };
    for (const auto& p : paths) {
        std::ifstream file(p, std::ios::ate | std::ios::binary);
        if (file.is_open()) {
            size_t size = (size_t)file.tellg();
            std::vector<char> buf(size);
            file.seekg(0);
            file.read(buf.data(), size);
            return buf;
        }
    }
    return {};
}

void createDeviceLocalBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& dstBuffer, VmaAllocation& dstAlloc) {
    auto& ctx = graphics::internal::context;
    VkBuffer stgBuf; VmaAllocation stgAlloc;
    VkBufferCreateInfo stgInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VmaAllocationCreateInfo stgAllocInfo{}; stgAllocInfo.usage = VMA_MEMORY_USAGE_AUTO; stgAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    vmaCreateBuffer(ctx.allocator, &stgInfo, &stgAllocInfo, &stgBuf, &stgAlloc, nullptr);

    void* mapped; vmaMapMemory(ctx.allocator, stgAlloc, &mapped);
    memcpy(mapped, data, size);
    vmaUnmapMemory(ctx.allocator, stgAlloc);

    VkBufferCreateInfo dstInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VmaAllocationCreateInfo devAllocInfo{}; devAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    vmaCreateBuffer(ctx.allocator, &dstInfo, &devAllocInfo, &dstBuffer, &dstAlloc, nullptr);

    VkCommandPool cp; VkCommandPoolCreateInfo cpInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, ctx.graphics_queue_index};
    vkCreateCommandPool(ctx.device, &cpInfo, nullptr, &cp);
    VkCommandBuffer cmd; VkCommandBufferAllocateInfo cbInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, cp, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    vkAllocateCommandBuffers(ctx.device, &cbInfo, &cmd);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    vkBeginCommandBuffer(cmd, &bi);
    VkBufferCopy region{0, 0, size};
    vkCmdCopyBuffer(cmd, stgBuf, dstBuffer, 1, &region);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &cmd, 0, nullptr};
    vkQueueSubmit(ctx.graphics_queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(ctx.graphics_queue);
    vkDestroyCommandPool(ctx.device, cp, nullptr);
    vmaDestroyBuffer(ctx.allocator, stgBuf, stgAlloc);
}

Mesh createSphereMesh(float radius, unsigned int rings, unsigned int sectors) {
    std::vector<Vertex> verts;
    std::vector<uint32_t> inds;
    for (unsigned int r = 0; r <= rings; ++r) {
        float v = (float)r / (float)rings;
        float theta = glm::pi<float>() * v;
        for (unsigned int s = 0; s <= sectors; ++s) {
            float u = (float)s / (float)sectors;
            float phi = 2.0f * glm::pi<float>() * u;
            glm::vec3 pos(radius * sin(theta) * cos(phi), radius * cos(theta), radius * sin(theta) * sin(phi));
            verts.push_back({pos, glm::normalize(pos), glm::vec2(u, v)});
        }
    }
    for (unsigned int r = 0; r < rings; ++r) {
        for (unsigned int s = 0; s < sectors; ++s) {
            uint32_t cur = r * (sectors + 1) + s, next = cur + sectors + 1;
            inds.push_back(cur); inds.push_back(next); inds.push_back(cur + 1);
            inds.push_back(cur + 1); inds.push_back(next); inds.push_back(next + 1);
        }
    }
    Mesh m; m.indexCount = (uint32_t)inds.size();
    createDeviceLocalBuffer(verts.data(), sizeof(Vertex) * verts.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m.vBuf, m.vAlloc);
    createDeviceLocalBuffer(inds.data(), sizeof(uint32_t) * inds.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, m.iBuf, m.iAlloc);
    return m;
}

Mesh createFloorMesh(float size, float y) {
    std::vector<Vertex> verts = {
        {{-size, y, -size}, {0, 1, 0}, {0.0f, 0.0f}},
        {{ size, y, -size}, {0, 1, 0}, {4.0f, 0.0f}},
        {{ size, y,  size}, {0, 1, 0}, {4.0f, 4.0f}},
        {{-size, y,  size}, {0, 1, 0}, {0.0f, 4.0f}},
    };
    std::vector<uint32_t> inds = {0, 1, 2, 0, 2, 3};
    Mesh m; m.indexCount = (uint32_t)inds.size();
    createDeviceLocalBuffer(verts.data(), sizeof(Vertex) * verts.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m.vBuf, m.vAlloc);
    createDeviceLocalBuffer(inds.data(), sizeof(uint32_t) * inds.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, m.iBuf, m.iAlloc);
    return m;
}

TextureResource loadTexture(const unsigned char* pixels, int width, int height) {
    auto& ctx = graphics::internal::context;
    VkDeviceSize imgSize = width * height * 4;
    VkBuffer stgBuf; VmaAllocation stgAlloc;
    VkBufferCreateInfo stgInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, imgSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VmaAllocationCreateInfo stgAllocInfo{}; stgAllocInfo.usage = VMA_MEMORY_USAGE_AUTO; stgAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    vmaCreateBuffer(ctx.allocator, &stgInfo, &stgAllocInfo, &stgBuf, &stgAlloc, nullptr);
    void* mapped; vmaMapMemory(ctx.allocator, stgAlloc, &mapped);
    memcpy(mapped, pixels, imgSize);
    vmaUnmapMemory(ctx.allocator, stgAlloc);

    TextureResource res;
    VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {(uint32_t)width, (uint32_t)height, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT};
    VmaAllocationCreateInfo imgAllocInfo{}; imgAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    vmaCreateImage(ctx.allocator, &imgInfo, &imgAllocInfo, &res.image, &res.alloc, nullptr);

    VkCommandPool cp; VkCommandPoolCreateInfo cpInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, ctx.graphics_queue_index};
    vkCreateCommandPool(ctx.device, &cpInfo, nullptr, &cp);
    VkCommandBuffer cmd; VkCommandBufferAllocateInfo cbInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, cp, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    vkAllocateCommandBuffers(ctx.device, &cbInfo, &cmd);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    vkBeginCommandBuffer(cmd, &bi);

    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, res.image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    VkBufferImageCopy region{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {(uint32_t)width, (uint32_t)height, 1}};
    vkCmdCopyBufferToImage(cmd, stgBuf, res.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &cmd, 0, nullptr};
    vkQueueSubmit(ctx.graphics_queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(ctx.graphics_queue);
    vkDestroyCommandPool(ctx.device, cp, nullptr);
    vmaDestroyBuffer(ctx.allocator, stgBuf, stgAlloc);

    VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, res.image, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCreateImageView(ctx.device, &viewInfo, nullptr, &res.view);
    return res;
}

TextureResource loadOrCreateFileTexture(const std::string& filename, int type) {
    int w, h, ch;
    unsigned char* data = stbi_load(filename.c_str(), &w, &h, &ch, 4);
    if (!data) {
        w = 128; h = 128;
        std::vector<unsigned char> gen(w * h * 4);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int idx = (y * w + x) * 4;
                if (type == 0) {
                    bool c = ((x / 16) + (y / 16)) % 2 == 0;
                    gen[idx] = c ? 220 : 40; gen[idx+1] = c ? 60 : 170; gen[idx+2] = c ? 60 : 220; gen[idx+3] = 255;
                } else if (type == 1) {
                    bool c = ((x / 32) + (y / 32)) % 2 == 0;
                    gen[idx] = c ? 200 : 140; gen[idx+1] = c ? 200 : 145; gen[idx+2] = c ? 210 : 155; gen[idx+3] = 255;
                } else if (type == 2) {
                    unsigned char v = ((x % 32 < 8) || (y % 32 < 8)) ? 255 : 30;
                    gen[idx] = v; gen[idx+1] = v; gen[idx+2] = v; gen[idx+3] = 255;
                } else {
                    bool g = ((x - 64)*(x - 64) + (y - 64)*(y - 64) < 25*25);
                    gen[idx] = g ? 30 : 0; gen[idx+1] = g ? 200 : 0; gen[idx+2] = g ? 255 : 0; gen[idx+3] = 255;
                }
            }
        }
        stbi_write_png(filename.c_str(), w, h, 4, gen.data(), w * 4);
        data = stbi_load(filename.c_str(), &w, &h, &ch, 4);
    }
    TextureResource res = loadTexture(data, w, h);
    stbi_image_free(data);
    return res;
}

// Создание текстуры глубины для карты теней
TextureResource createShadowTexture(uint32_t size) {
    auto& ctx = graphics::internal::context;
    TextureResource res;
    VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_D32_SFLOAT, {size, size, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT};
    VmaAllocationCreateInfo allocInfo{}; allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    vmaCreateImage(ctx.allocator, &imgInfo, &allocInfo, &res.image, &res.alloc, nullptr);

    VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, res.image, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_D32_SFLOAT, {}, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};
    vkCreateImageView(ctx.device, &viewInfo, nullptr, &res.view);
    return res;
}

void recordShadowPass(VkCommandBuffer cmd, const TextureResource& sMap, const glm::mat4& lightVP) {
    VkImageMemoryBarrier toDepth{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, sMap.image, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDepth);

    VkRenderingAttachmentInfo depthAtt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depthAtt.imageView = sMap.view;
    depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAtt.clearValue.depthStencil = {1.0f, 0};

    VkRenderingInfo rInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
    rInfo.renderArea = {{0, 0}, {SHADOW_MAP_SIZE, SHADOW_MAP_SIZE}};
    rInfo.layerCount = 1;
    rInfo.pDepthAttachment = &depthAtt;

    pfnCmdBeginRendering(cmd, &rInfo);

    VkViewport vp{0.0f, 0.0f, (float)SHADOW_MAP_SIZE, (float)SHADOW_MAP_SIZE, 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, {SHADOW_MAP_SIZE, SHADOW_MAP_SIZE}};
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdSetDepthBias(cmd, depthBiasConstant, 0.0f, depthBiasSlope);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline);
    vkCmdPushConstants(cmd, shadowPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4), &lightVP);

    VkDeviceSize offsets[] = {0};
    uint32_t dynOff = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &sphereMesh.vBuf, offsets);
    vkCmdBindIndexBuffer(cmd, sphereMesh.iBuf, 0, VK_INDEX_TYPE_UINT32);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipelineLayout, 1, 1, &matSet1, 1, &dynOff);
    vkCmdDrawIndexed(cmd, sphereMesh.indexCount, 1, 0, 0, 0);

    dynOff = (uint32_t)MODEL_UBO_STRIDE;
    vkCmdBindVertexBuffers(cmd, 0, 1, &floorMesh.vBuf, offsets);
    vkCmdBindIndexBuffer(cmd, floorMesh.iBuf, 0, VK_INDEX_TYPE_UINT32);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipelineLayout, 1, 1, &matSet2, 1, &dynOff);
    vkCmdDrawIndexed(cmd, floorMesh.indexCount, 1, 0, 0, 0);

    pfnCmdEndRendering(cmd);

    VkImageMemoryBarrier toShader{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, sMap.image, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toShader);
}

} // namespace

namespace application {

bool initialize() {
    auto& ctx = graphics::internal::context;

    pfnCmdBeginRendering = (PFN_vkCmdBeginRendering)vkGetDeviceProcAddr(ctx.device, "vkCmdBeginRendering");
    pfnCmdEndRendering = (PFN_vkCmdEndRendering)vkGetDeviceProcAddr(ctx.device, "vkCmdEndRendering");

    sphereMesh = createSphereMesh(1.0f, 16, 16);
    floorMesh = createFloorMesh(8.0f, -1.2f);

    VkBufferCreateInfo bufInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, sizeof(SceneUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT};
    VmaAllocationCreateInfo aInfo{}; aInfo.usage = VMA_MEMORY_USAGE_AUTO; aInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    vmaCreateBuffer(ctx.allocator, &bufInfo, &aInfo, &sceneUboBuffer, &sceneUboAlloc, nullptr);
    vmaMapMemory(ctx.allocator, sceneUboAlloc, &sceneUboMapped);

    bufInfo.size = MODEL_UBO_STRIDE * 2;
    vmaCreateBuffer(ctx.allocator, &bufInfo, &aInfo, &modelUboBuffer, &modelUboAlloc, nullptr);
    vmaMapMemory(ctx.allocator, modelUboAlloc, &modelUboMapped);

    albedoTex1 = loadOrCreateFileTexture("albedo1.png", 0);
    albedoTex2 = loadOrCreateFileTexture("albedo2.png", 1);
    specTex = loadOrCreateFileTexture("specular.png", 2);
    emissiveTex = loadOrCreateFileTexture("emissive.png", 3);
    uint32_t black = 0xFF000000;
    blackDummyTex = loadTexture((unsigned char*)&black, 1, 1);

    dirShadowMap = createShadowTexture(SHADOW_MAP_SIZE);
    spotShadowMap = createShadowTexture(SHADOW_MAP_SIZE);

    VkSamplerCreateInfo sInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sInfo.magFilter = VK_FILTER_LINEAR; sInfo.minFilter = VK_FILTER_LINEAR;
    sInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT; sInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT; sInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    vkCreateSampler(ctx.device, &sInfo, nullptr, &textureSampler);

    // Сэмплер для карты теней с включенным сравнением глубины (<)
    VkSamplerCreateInfo ssInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    ssInfo.magFilter = VK_FILTER_LINEAR; ssInfo.minFilter = VK_FILTER_LINEAR;
    ssInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    ssInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    ssInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    ssInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    ssInfo.compareEnable = VK_TRUE;
    ssInfo.compareOp = VK_COMPARE_OP_LESS;
    vkCreateSampler(ctx.device, &ssInfo, nullptr, &shadowSampler);

    VkDescriptorSetLayoutBinding sb[3] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
    };
    VkDescriptorSetLayoutCreateInfo slInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 3, sb};
    vkCreateDescriptorSetLayout(ctx.device, &slInfo, nullptr, &sceneLayout);

    VkDescriptorSetLayoutBinding mb[4] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
    };
    VkDescriptorSetLayoutCreateInfo mlInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 4, mb};
    vkCreateDescriptorSetLayout(ctx.device, &mlInfo, nullptr, &modelLayout);

    VkDescriptorPoolSize pSizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 4},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16}
    };
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 4, 3, pSizes};
    vkCreateDescriptorPool(ctx.device, &poolInfo, nullptr, &descPool);

    VkDescriptorSetAllocateInfo saInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, descPool, 1, &sceneLayout};
    vkAllocateDescriptorSets(ctx.device, &saInfo, &sceneSet);
    saInfo.pSetLayouts = &modelLayout;
    vkAllocateDescriptorSets(ctx.device, &saInfo, &matSet1);
    vkAllocateDescriptorSets(ctx.device, &saInfo, &matSet2);

    VkDescriptorBufferInfo bSceneInfo{sceneUboBuffer, 0, sizeof(SceneUBO)};
    VkDescriptorImageInfo iDirShadow{shadowSampler, dirShadowMap.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo iSpotShadow{shadowSampler, spotShadowMap.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet wScene[3] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sceneSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bSceneInfo, nullptr},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sceneSet, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iDirShadow, nullptr, nullptr},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sceneSet, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iSpotShadow, nullptr, nullptr}
    };
    vkUpdateDescriptorSets(ctx.device, 3, wScene, 0, nullptr);

    auto updateMat = [&](VkDescriptorSet set, VkImageView alb, VkImageView spc, VkImageView emi) {
        VkDescriptorBufferInfo bModelInfo{modelUboBuffer, 0, sizeof(ModelUBO)};
        VkDescriptorImageInfo iAlb{textureSampler, alb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo iSpc{textureSampler, spc, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo iEmi{textureSampler, emi, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet wr[4] = {
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, nullptr, &bModelInfo, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iAlb, nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iSpc, nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iEmi, nullptr, nullptr}
        };
        vkUpdateDescriptorSets(ctx.device, 4, wr, 0, nullptr);
    };
    updateMat(matSet1, albedoTex1.view, specTex.view, emissiveTex.view);
    updateMat(matSet2, albedoTex2.view, blackDummyTex.view, blackDummyTex.view);

    VkDescriptorSetLayout layouts[] = {sceneLayout, modelLayout};
    VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstBlock)};
    VkPipelineLayoutCreateInfo plInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 2, layouts, 1, &pcr};
    vkCreatePipelineLayout(ctx.device, &plInfo, nullptr, &pipelineLayout);

    VkPushConstantRange spcr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4)};
    VkPipelineLayoutCreateInfo splInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 2, layouts, 1, &spcr};
    vkCreatePipelineLayout(ctx.device, &splInfo, nullptr, &shadowPipelineLayout);

    auto vert = readFile("vert.spv");
    auto frag = readFile("frag.spv");
    auto svert = readFile("shadow.spv");
    VkShaderModule vMod, fMod, svMod;
    VkShaderModuleCreateInfo smInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, vert.size(), (uint32_t*)vert.data()};
    vkCreateShaderModule(ctx.device, &smInfo, nullptr, &vMod);
    smInfo.codeSize = frag.size(); smInfo.pCode = (uint32_t*)frag.data();
    vkCreateShaderModule(ctx.device, &smInfo, nullptr, &fMod);
    smInfo.codeSize = svert.size(); smInfo.pCode = (uint32_t*)svert.data();
    vkCreateShaderModule(ctx.device, &smInfo, nullptr, &svMod);

    VkPipelineShaderStageCreateInfo stages[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vMod, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fMod, "main", nullptr}
    };
    VkVertexInputBindingDescription bd{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription ad[3] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, pos)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)}
    };
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 1, &bd, 3, ad};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f};
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, nullptr, 0, VK_SAMPLE_COUNT_1_BIT, VK_FALSE, 0, nullptr, VK_FALSE, VK_FALSE};
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, nullptr, 0, VK_TRUE, VK_TRUE, VK_COMPARE_OP_LESS, VK_FALSE, VK_FALSE, {}, {}, 0.0f, 1.0f};
    VkPipelineColorBlendAttachmentState cba{}; cba.colorWriteMask = 0xf;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &cba, {0,0,0,0}};
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dys{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 2, dyn};

    VkGraphicsPipelineCreateInfo pInfo{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, nullptr, 0, 2, stages, &vi, &ia, nullptr, &vp, &rs, &ms, &ds, &cb, &dys, pipelineLayout, ctx.render_pass, 0, VK_NULL_HANDLE, 0};
    vkCreateGraphicsPipelines(ctx.device, VK_NULL_HANDLE, 1, &pInfo, nullptr, &graphicsPipeline);

    // Пайплайн карты теней с Dynamic Rendering (без VkRenderPass)
    VkFormat depthFmt = VK_FORMAT_D32_SFLOAT;
    VkPipelineRenderingCreateInfo rendInfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendInfo.depthAttachmentFormat = depthFmt;

    VkPipelineShaderStageCreateInfo sStage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, svMod, "main", nullptr};
    VkPipelineVertexInputStateCreateInfo svi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 1, &bd, 1, ad};
    VkPipelineRasterizationStateCreateInfo srs = rs;
    srs.depthBiasEnable = VK_TRUE;
    VkDynamicState sdyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS};
    VkPipelineDynamicStateCreateInfo sdys{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 3, sdyn};

    VkGraphicsPipelineCreateInfo spInfo{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rendInfo, 0, 1, &sStage, &svi, &ia, nullptr, &vp, &srs, &ms, &ds, nullptr, &sdys, shadowPipelineLayout, VK_NULL_HANDLE, 0, VK_NULL_HANDLE, 0};
    vkCreateGraphicsPipelines(ctx.device, VK_NULL_HANDLE, 1, &spInfo, nullptr, &shadowPipeline);

    vkDestroyShaderModule(ctx.device, svMod, nullptr);
    vkDestroyShaderModule(ctx.device, fMod, nullptr);
    vkDestroyShaderModule(ctx.device, vMod, nullptr);
    return true;
}

void shutdown() {
    auto& ctx = graphics::internal::context;
    vkQueueWaitIdle(ctx.graphics_queue);

    auto destroyMesh = [&](Mesh& m) {
        vmaDestroyBuffer(ctx.allocator, m.iBuf, m.iAlloc);
        vmaDestroyBuffer(ctx.allocator, m.vBuf, m.vAlloc);
    };
    destroyMesh(sphereMesh); destroyMesh(floorMesh);

    auto destroyTex = [&](TextureResource& t) {
        if (t.view) vkDestroyImageView(ctx.device, t.view, nullptr);
        if (t.image) vmaDestroyImage(ctx.allocator, t.image, t.alloc);
    };
    destroyTex(albedoTex1); destroyTex(albedoTex2); destroyTex(specTex); destroyTex(emissiveTex); destroyTex(blackDummyTex);
    destroyTex(dirShadowMap); destroyTex(spotShadowMap);
    vkDestroySampler(ctx.device, shadowSampler, nullptr);
    vkDestroySampler(ctx.device, textureSampler, nullptr);

    vmaUnmapMemory(ctx.allocator, modelUboAlloc);
    vmaUnmapMemory(ctx.allocator, sceneUboAlloc);
    vmaDestroyBuffer(ctx.allocator, modelUboBuffer, modelUboAlloc);
    vmaDestroyBuffer(ctx.allocator, sceneUboBuffer, sceneUboAlloc);

    vkDestroyPipeline(ctx.device, shadowPipeline, nullptr);
    vkDestroyPipelineLayout(ctx.device, shadowPipelineLayout, nullptr);
    vkDestroyPipeline(ctx.device, graphicsPipeline, nullptr);
    vkDestroyPipelineLayout(ctx.device, pipelineLayout, nullptr);
    vkDestroyDescriptorPool(ctx.device, descPool, nullptr);
    vkDestroyDescriptorSetLayout(ctx.device, modelLayout, nullptr);
    vkDestroyDescriptorSetLayout(ctx.device, sceneLayout, nullptr);
}

void update(double time) {
    (void)time;
    animTime += ImGui::GetIO().DeltaTime;

    ImGui::Begin("Lab 4: Shadow Mapping");
    if (ImGui::CollapsingHeader("Shadow Settings", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SliderFloat("Ortho Area", &shadowOrthoSize, 2.0f, 15.0f);
        ImGui::SliderFloat("Depth Bias Constant", &depthBiasConstant, 0.0f, 5.0f);
        ImGui::SliderFloat("Depth Bias Slope", &depthBiasSlope, 0.0f, 5.0f);
    }
    if (ImGui::CollapsingHeader("Lights", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::DragFloat3("Sun Dir", &dirLightDir.x, 0.05f);
        ImGui::SliderFloat("Sun Intensity", &dirLightIntensity, 0.0f, 3.0f);
        ImGui::DragFloat3("Spot Pos", &spotLightPos.x, 0.05f);
        ImGui::DragFloat3("Spot Dir", &spotLightDir.x, 0.05f);
        ImGui::SliderFloat("Spot Intensity", &spotLightIntensity, 0.0f, 5.0f);
    }
    if (ImGui::CollapsingHeader("Camera & Material")) {
        ImGui::DragFloat3("Cam Pos", &camPos.x, 0.05f);
        ImGui::SliderFloat("Cam Yaw", &camYaw, -180.0f, 180.0f);
        ImGui::SliderFloat("Cam Pitch", &camPitch, -89.0f, 89.0f);
        ImGui::Combo("Sphere Material", &selectedTexture, "Material 1 (Color+Spec+Emissive)\0Material 2 (Stone)\0");
        ImGui::Checkbox("Non-trivial Sampling", (bool*)&useNonTrivial);
    }
    ImGui::End();

    glm::vec3 front(cos(glm::radians(camYaw)) * cos(glm::radians(camPitch)), sin(glm::radians(camPitch)), sin(glm::radians(camYaw)) * cos(glm::radians(camPitch)));
    glm::mat4 view = glm::lookAt(camPos, camPos + glm::normalize(front), glm::vec3(0.0f, 1.0f, 0.0f));
    auto extent = graphics::internal::context.swapchain_extent;
    float aspect = (extent.height > 0) ? (float)extent.width / (float)extent.height : 1.0f;
    glm::mat4 proj = glm::perspective(glm::radians(camFov), aspect, 0.1f, 100.0f);
    proj[1][1] *= -1.0f;

    glm::vec3 dDir = glm::normalize(dirLightDir);
    glm::vec3 dUp = (std::abs(dDir.y) > 0.99f) ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    glm::mat4 dirProj = glm::ortho(-shadowOrthoSize, shadowOrthoSize, -shadowOrthoSize, shadowOrthoSize, 0.1f, 25.0f);
    dirProj[1][1] *= -1.0f;
    dirLightVP = dirProj * glm::lookAt(-dDir * 8.0f, glm::vec3(0.0f), dUp);

    glm::vec3 sDir = glm::normalize(spotLightDir);
    glm::vec3 sUp = (std::abs(sDir.y) > 0.99f) ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    glm::mat4 spotProj = glm::perspective(glm::radians(spotOuterAngle * 2.0f), 1.0f, 0.5f, 25.0f);
    spotProj[1][1] *= -1.0f;
    spotLightVP = spotProj * glm::lookAt(spotLightPos, spotLightPos + sDir, sUp);

    SceneUBO sUbo{};
    sUbo.view = view; sUbo.proj = proj;
    sUbo.dirLightVP = dirLightVP; sUbo.spotLightVP = spotLightVP;
    sUbo.viewPos = glm::vec4(camPos, 1.0f);
    sUbo.dirLightDir = glm::vec4(dDir, dirLightIntensity);
    sUbo.dirLightColor = glm::vec4(1.0f, 0.98f, 0.9f, 1.0f);
    sUbo.spotLightPos = glm::vec4(spotLightPos, 1.0f);
    sUbo.spotLightDir = glm::vec4(sDir, 1.0f);
    sUbo.spotLightParams = glm::vec4(cos(glm::radians(spotInnerAngle)), cos(glm::radians(spotOuterAngle)), spotLightIntensity, 0.0f);
    memcpy(sceneUboMapped, &sUbo, sizeof(sUbo));

    ModelUBO mSphere{ glm::translate(glm::mat4(1.0f), glm::vec3(sin(animTime) * 1.2f, 0.2f, cos(animTime) * 1.2f)) };
    ModelUBO mFloor{ glm::mat4(1.0f) };
    memcpy((char*)modelUboMapped, &mSphere, sizeof(ModelUBO));
    memcpy((char*)modelUboMapped + MODEL_UBO_STRIDE, &mFloor, sizeof(ModelUBO));
}

void render(const graphics::internal::FrameData& fd) {
    auto& ctx = graphics::internal::context;
    VkCommandBuffer cmd = fd.command_buffer;

    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    vkBeginCommandBuffer(cmd, &bi);

    // Генерация обеих карт теней через Dynamic Rendering
    recordShadowPass(cmd, dirShadowMap, dirLightVP);
    recordShadowPass(cmd, spotShadowMap, spotLightVP);

    VkClearValue cv[2]{};
    cv[0].color = {{0.08f, 0.09f, 0.12f, 1.0f}};
    cv[1].depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo rpi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, ctx.render_pass, fd.framebuffer, {{0, 0}, ctx.swapchain_extent}, 2, cv};
    vkCmdBeginRenderPass(cmd, &rpi, VK_SUBPASS_CONTENTS_INLINE);

    if (graphicsPipeline) {
        VkViewport vp{0.0f, 0.0f, (float)ctx.swapchain_extent.width, (float)ctx.swapchain_extent.height, 0.0f, 1.0f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, ctx.swapchain_extent};
        vkCmdSetScissor(cmd, 0, 1, &sc);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipeline);
        PushConstBlock pc{animTime, useNonTrivial};
        vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstBlock), &pc);

        VkDeviceSize offsets[] = {0};
        uint32_t dynOff = 0;
        VkDescriptorSet setsSphere[] = {sceneSet, (selectedTexture == 0) ? matSet1 : matSet2};
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 2, setsSphere, 1, &dynOff);
        vkCmdBindVertexBuffers(cmd, 0, 1, &sphereMesh.vBuf, offsets);
        vkCmdBindIndexBuffer(cmd, sphereMesh.iBuf, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, sphereMesh.indexCount, 1, 0, 0, 0);

        dynOff = (uint32_t)MODEL_UBO_STRIDE;
        VkDescriptorSet setsFloor[] = {sceneSet, matSet2};
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 2, setsFloor, 1, &dynOff);
        vkCmdBindVertexBuffers(cmd, 0, 1, &floorMesh.vBuf, offsets);
        vkCmdBindIndexBuffer(cmd, floorMesh.iBuf, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, floorMesh.indexCount, 1, 0, 0, 0);
    }

    vkCmdEndRenderPass(cmd);
    vkEndCommandBuffer(cmd);
}

} // namespace application