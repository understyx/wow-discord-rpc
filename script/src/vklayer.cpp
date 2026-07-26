#include "vkroots.h"
#include <cstdio>
#include <vector>
#include <chrono>
#include <thread>
#include <atomic>
#include <string>
#include <cstring>
#include <mutex>

namespace WoWDiscordRPCLayer {

struct Pixel {
    uint8_t r, g, b;
};

struct LayerContext {
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    const vkroots::VkDeviceDispatch* dispatch = nullptr;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent = {};
    std::vector<VkImage> images;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily = 0;

    VkPhysicalDeviceMemoryProperties memProperties = {};
    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;

    bool resourcesInitialized = false;
    std::chrono::steady_clock::time_point lastCaptureTime = std::chrono::steady_clock::now();
};

LayerContext gContext;

// Thread-safe payload storage
std::string gLatestPayload;
std::mutex gPayloadMutex;

void UpdateLatestPayload(const std::string& p) {
    std::lock_guard<std::mutex> lock(gPayloadMutex);
    gLatestPayload = p;
}

std::string GetLatestPayload() {
    std::lock_guard<std::mutex> lock(gPayloadMutex);
    return gLatestPayload;
}

// Forward declarations
void DecodeAndSendPresence();

Pixel GetPixelAt(const uint8_t* rawData, uint32_t x) {
    const uint8_t* p = rawData + x * 4;
    Pixel pix{};
    if (gContext.format == VK_FORMAT_B8G8R8A8_UNORM ||
        gContext.format == VK_FORMAT_B8G8R8A8_SRGB ||
        gContext.format == VK_FORMAT_B8G8R8A8_SNORM ||
        gContext.format == VK_FORMAT_B8G8R8A8_UINT ||
        gContext.format == VK_FORMAT_B8G8R8A8_SINT)
    {
        pix.b = p[0];
        pix.g = p[1];
        pix.r = p[2];
    } else {
        pix.r = p[0];
        pix.g = p[1];
        pix.b = p[2];
    }
    return pix;
}

std::string DecodePixels(const uint8_t* rawData, uint32_t width) {
    uint32_t offset = 0;
    Pixel p1 = GetPixelAt(rawData, 1);
    Pixel p2 = GetPixelAt(rawData, 2);

    if (p1.r == 0 && p1.g == 0 && p1.b == 0) {
        // Starts at 0
    } else if (p1.r == 36 && p1.g == 36 && p1.b == 36 &&
               ((p2.r == 0 && p2.g == 0 && p2.b == 0) || (p2.r == 36 && p2.g == 36 && p2.b == 36))) {
        offset = 1;
    } else {
        return "";
    }

    std::vector<uint8_t> readBytes;
    uint32_t skipped_pixels_counter = 0;

    for (uint32_t pixel_idx = offset; pixel_idx < width - 1; ++pixel_idx) {
        Pixel current = GetPixelAt(rawData, pixel_idx);
        if (current.r == 255 || current.g == 255 || current.b == 255) {
            break;
        }

        if (skipped_pixels_counter > 0 && skipped_pixels_counter < 3) {
            skipped_pixels_counter++;
            continue;
        }

        Pixel nextPix = GetPixelAt(rawData, pixel_idx + 1);
        if (current.r != nextPix.r || current.g != nextPix.g || current.b != nextPix.b) {
            readBytes.push_back(current.r);
            readBytes.push_back(current.g);
            readBytes.push_back(current.b);
            skipped_pixels_counter = 1;
        }
    }

    if (readBytes.empty()) return "";
    return std::string(readBytes.begin(), readBytes.end());
}

void DecodeAndSendPresence() {
    void* mapped = nullptr;
    if (gContext.dispatch->MapMemory(gContext.device, gContext.stagingMemory, 0, 4096, 0, &mapped) != VK_SUCCESS) {
        return;
    }

    std::string rawStr = DecodePixels(reinterpret_cast<const uint8_t*>(mapped), 1000);
    gContext.dispatch->UnmapMemory(gContext.device, gContext.stagingMemory);

    if (rawStr.empty()) {
        UpdateLatestPayload(""); // Indicates "In Main Menu"
        return;
    }

    if (rawStr.rfind("$$$", 0) != 0 || rawStr.size() < 6) {
        UpdateLatestPayload("");
        return;
    }

    size_t lastIdx = rawStr.find("$$$", 3);
    if (lastIdx == std::string::npos) {
        UpdateLatestPayload("");
        return;
    }

    std::string payload = rawStr.substr(3, lastIdx - 3);
    UpdateLatestPayload(payload);
}

void SetImageLayout(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageLayout oldLayout,
    VkImageLayout newLayout,
    VkAccessFlags srcAccess,
    VkAccessFlags dstAccess,
    VkPipelineStageFlags srcStage,
    VkPipelineStageFlags dstStage)
{
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;

    gContext.dispatch->CmdPipelineBarrier(
        cmd,
        srcStage,
        dstStage,
        0,
        0, nullptr,
        0, nullptr,
        1, &barrier);
}

void InitializeResources() {
    if (gContext.resourcesInitialized) return;
    if (gContext.device == VK_NULL_HANDLE || gContext.graphicsQueue == VK_NULL_HANDLE) return;

    const auto& disp = *gContext.dispatch;

    // Create Staging Buffer (4KB)
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = 4096;
    bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (disp.CreateBuffer(gContext.device, &bufferInfo, nullptr, &gContext.stagingBuffer) != VK_SUCCESS) {
        return;
    }

    VkMemoryRequirements memRequirements;
    disp.GetBufferMemoryRequirements(gContext.device, gContext.stagingBuffer, &memRequirements);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;

    uint32_t typeFilter = memRequirements.memoryTypeBits;
    VkMemoryPropertyFlags properties = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t memTypeIndex = 0;
    bool found = false;
    for (uint32_t i = 0; i < gContext.memProperties.memoryTypeCount; ++i) {
        if ((typeFilter & (1 << i)) && (gContext.memProperties.memoryTypes[i].propertyFlags & properties) == properties) {
            memTypeIndex = i;
            found = true;
            break;
        }
    }

    if (!found) return;

    allocInfo.memoryTypeIndex = memTypeIndex;

    if (disp.AllocateMemory(gContext.device, &allocInfo, nullptr, &gContext.stagingMemory) != VK_SUCCESS) {
        return;
    }

    disp.BindBufferMemory(gContext.device, gContext.stagingBuffer, gContext.stagingMemory, 0);

    // Create Command Pool
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = gContext.graphicsQueueFamily;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

    if (disp.CreateCommandPool(gContext.device, &poolInfo, nullptr, &gContext.commandPool) != VK_SUCCESS) {
        return;
    }

    // Allocate Command Buffer
    VkCommandBufferAllocateInfo cmdAllocInfo{};
    cmdAllocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmdAllocInfo.commandPool = gContext.commandPool;
    cmdAllocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdAllocInfo.commandBufferCount = 1;

    if (disp.AllocateCommandBuffers(gContext.device, &cmdAllocInfo, &gContext.commandBuffer) != VK_SUCCESS) {
        return;
    }

    // Create Fence
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = 0;

    if (disp.CreateFence(gContext.device, &fenceInfo, nullptr, &gContext.fence) != VK_SUCCESS) {
        return;
    }

    gContext.resourcesInitialized = true;
    fprintf(stdout, "[WoWRPCLayer] Vulkan pixel-reading resources initialized successfully.\n");
}

void CleanupResources() {
    if (!gContext.resourcesInitialized) return;
    const auto& disp = *gContext.dispatch;

    if (gContext.stagingBuffer) {
        disp.DestroyBuffer(gContext.device, gContext.stagingBuffer, nullptr);
        gContext.stagingBuffer = VK_NULL_HANDLE;
    }
    if (gContext.stagingMemory) {
        disp.FreeMemory(gContext.device, gContext.stagingMemory, nullptr);
        gContext.stagingMemory = VK_NULL_HANDLE;
    }
    if (gContext.commandPool) {
        disp.DestroyCommandPool(gContext.device, gContext.commandPool, nullptr);
        gContext.commandPool = VK_NULL_HANDLE;
        gContext.commandBuffer = VK_NULL_HANDLE;
    }
    if (gContext.fence) {
        disp.DestroyFence(gContext.device, gContext.fence, nullptr);
        gContext.fence = VK_NULL_HANDLE;
    }
    gContext.resourcesInitialized = false;
}

void CopySwapchainImageToStaging(VkImage image) {
    if (!gContext.resourcesInitialized) return;

    const auto& disp = *gContext.dispatch;

    disp.ResetCommandPool(gContext.device, gContext.commandPool, 0);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    disp.BeginCommandBuffer(gContext.commandBuffer, &beginInfo);

    SetImageLayout(
        gContext.commandBuffer,
        image,
        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_ACCESS_MEMORY_READ_BIT,
        VK_ACCESS_TRANSFER_READ_BIT,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkBufferImageCopy copyRegion{};
    copyRegion.bufferOffset = 0;
    copyRegion.bufferRowLength = 0;
    copyRegion.bufferImageHeight = 0;
    copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copyRegion.imageSubresource.mipLevel = 0;
    copyRegion.imageSubresource.baseArrayLayer = 0;
    copyRegion.imageSubresource.layerCount = 1;
    copyRegion.imageOffset = {0, 0, 0};
    copyRegion.imageExtent = {1000, 1, 1};

    disp.CmdCopyImageToBuffer(
        gContext.commandBuffer,
        image,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        gContext.stagingBuffer,
        1,
        &copyRegion);

    SetImageLayout(
        gContext.commandBuffer,
        image,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        VK_ACCESS_TRANSFER_READ_BIT,
        VK_ACCESS_MEMORY_READ_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);

    disp.EndCommandBuffer(gContext.commandBuffer);

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &gContext.commandBuffer;

    disp.QueueSubmit(gContext.graphicsQueue, 1, &submitInfo, gContext.fence);

    disp.WaitForFences(gContext.device, 1, &gContext.fence, VK_TRUE, UINT64_MAX);
    disp.ResetFences(gContext.device, 1, &gContext.fence);
}

class VkInstanceOverrides {
public:
    static VkResult CreateDevice(
        const vkroots::VkPhysicalDeviceDispatch& pDispatch,
        VkPhysicalDevice physicalDevice,
        const VkDeviceCreateInfo* pCreateInfo,
        const VkAllocationCallbacks* pAllocator,
        VkDevice* pDevice)
    {
        VkResult result = pDispatch.CreateDevice(physicalDevice, pCreateInfo, pAllocator, pDevice);
        if (result == VK_SUCCESS) {
            gContext.device = *pDevice;
            gContext.physicalDevice = physicalDevice;
            gContext.dispatch = vkroots::LookupDispatch(*pDevice);

            pDispatch.GetPhysicalDeviceMemoryProperties(physicalDevice, &gContext.memProperties);

            uint32_t qfCount = 0;
            pDispatch.GetPhysicalDeviceQueueFamilyProperties(physicalDevice, &qfCount, nullptr);
            std::vector<VkQueueFamilyProperties> qfProps(qfCount);
            pDispatch.GetPhysicalDeviceQueueFamilyProperties(physicalDevice, &qfCount, qfProps.data());

            gContext.graphicsQueueFamily = 0;
            for (uint32_t i = 0; i < qfCount; ++i) {
                if (qfProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                    gContext.graphicsQueueFamily = i;
                    break;
                }
            }
        }
        return result;
    }
};

class VkDeviceOverrides {
public:
    static VkResult CreateSwapchainKHR(
        const vkroots::VkDeviceDispatch& pDispatch,
        VkDevice device,
        const VkSwapchainCreateInfoKHR* pCreateInfo,
        const VkAllocationCallbacks* pAllocator,
        VkSwapchainKHR* pSwapchain)
    {
        CleanupResources();
        VkResult result = pDispatch.CreateSwapchainKHR(device, pCreateInfo, pAllocator, pSwapchain);
        if (result == VK_SUCCESS) {
            gContext.swapchain = *pSwapchain;
            gContext.extent = pCreateInfo->imageExtent;
            gContext.format = pCreateInfo->imageFormat;
            gContext.images.clear();
        }
        return result;
    }

    static void DestroySwapchainKHR(
        const vkroots::VkDeviceDispatch& pDispatch,
        VkDevice device,
        VkSwapchainKHR swapchain,
        const VkAllocationCallbacks* pAllocator)
    {
        CleanupResources();
        pDispatch.DestroySwapchainKHR(device, swapchain, pAllocator);
    }

    static VkResult GetSwapchainImagesKHR(
        const vkroots::VkDeviceDispatch& pDispatch,
        VkDevice device,
        VkSwapchainKHR swapchain,
        uint32_t* pSwapchainImageCount,
        VkImage* pSwapchainImages)
    {
        VkResult result = pDispatch.GetSwapchainImagesKHR(device, swapchain, pSwapchainImageCount, pSwapchainImages);
        if (result == VK_SUCCESS && pSwapchainImages) {
            gContext.images.assign(pSwapchainImages, pSwapchainImages + *pSwapchainImageCount);
            if (gContext.graphicsQueue == VK_NULL_HANDLE) {
                pDispatch.GetDeviceQueue(gContext.device, gContext.graphicsQueueFamily, 0, &gContext.graphicsQueue);
            }
            InitializeResources();
        }
        return result;
    }

    static VkResult QueuePresentKHR(
        const vkroots::VkQueueDispatch& pDispatch,
        VkQueue queue,
        const VkPresentInfoKHR* pPresentInfo)
    {
        if (gContext.resourcesInitialized && pPresentInfo->swapchainCount == 1) {
            auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - gContext.lastCaptureTime).count() >= 200) {
                gContext.lastCaptureTime = now;
                uint32_t imageIndex = pPresentInfo->pImageIndices[0];
                VkImage image = gContext.images[imageIndex];
                CopySwapchainImageToStaging(image);
                DecodeAndSendPresence();
            }
        }
        return pDispatch.QueuePresentKHR(queue, pPresentInfo);
    }
};

} // namespace WoWDiscordRPCLayer

VKROOTS_DEFINE_LAYER_INTERFACES(WoWDiscordRPCLayer::VkInstanceOverrides,
                                 WoWDiscordRPCLayer::VkDeviceOverrides);
