/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 *
 * PvZ-Portable is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * PvZ-Portable is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with PvZ-Portable. If not, see <https://www.gnu.org/licenses/>.
 */

#define VK_NO_PROTOTYPES

#include <vulkan/vulkan.h>

#include "graphics/backends/vulkan/VulkanBackend.h"
#include "SexyAppBase.h"
#include "misc/Log.h"
#include "platform/Platform.h"
#include "shaders/VulkanShaderData.inc"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

using namespace Sexy;

#define PVZP_VK_FUNCTIONS(X) \
	X(vkCreateInstance) \
	X(vkDestroyInstance) \
	X(vkEnumeratePhysicalDevices) \
	X(vkGetPhysicalDeviceProperties) \
	X(vkGetPhysicalDeviceQueueFamilyProperties) \
	X(vkGetPhysicalDeviceMemoryProperties) \
	X(vkGetPhysicalDeviceFormatProperties) \
	X(vkEnumerateDeviceExtensionProperties) \
	X(vkGetPhysicalDeviceSurfaceSupportKHR) \
	X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) \
	X(vkGetPhysicalDeviceSurfaceFormatsKHR) \
	X(vkGetPhysicalDeviceSurfacePresentModesKHR) \
	X(vkCreateDevice) \
	X(vkDestroyDevice) \
	X(vkGetDeviceQueue) \
	X(vkDeviceWaitIdle) \
	X(vkQueueSubmit) \
	X(vkQueueWaitIdle) \
	X(vkQueuePresentKHR) \
	X(vkCreateSwapchainKHR) \
	X(vkDestroySwapchainKHR) \
	X(vkGetSwapchainImagesKHR) \
	X(vkAcquireNextImageKHR) \
	X(vkCreateImageView) \
	X(vkDestroyImageView) \
	X(vkCreateSemaphore) \
	X(vkDestroySemaphore) \
	X(vkCreateFence) \
	X(vkDestroyFence) \
	X(vkWaitForFences) \
	X(vkResetFences) \
	X(vkCreateCommandPool) \
	X(vkDestroyCommandPool) \
	X(vkResetCommandPool) \
	X(vkAllocateCommandBuffers) \
	X(vkFreeCommandBuffers) \
	X(vkBeginCommandBuffer) \
	X(vkEndCommandBuffer) \
	X(vkResetCommandBuffer) \
	X(vkCmdBeginRenderPass) \
	X(vkCmdEndRenderPass) \
	X(vkCreateRenderPass) \
	X(vkDestroyRenderPass) \
	X(vkCreateFramebuffer) \
	X(vkDestroyFramebuffer) \
	X(vkCreatePipelineLayout) \
	X(vkDestroyPipelineLayout) \
	X(vkCreateGraphicsPipelines) \
	X(vkDestroyPipeline) \
	X(vkCreateShaderModule) \
	X(vkDestroyShaderModule) \
	X(vkCmdBindPipeline) \
	X(vkCmdBindVertexBuffers) \
	X(vkCmdBindDescriptorSets) \
	X(vkCmdPushConstants) \
	X(vkCmdDraw) \
	X(vkCmdSetViewport) \
	X(vkCmdSetScissor) \
	X(vkCmdPipelineBarrier) \
	X(vkCmdCopyBufferToImage) \
	X(vkCmdCopyImageToBuffer) \
	X(vkCreateImage) \
	X(vkDestroyImage) \
	X(vkGetImageMemoryRequirements) \
	X(vkCreateBuffer) \
	X(vkDestroyBuffer) \
	X(vkGetBufferMemoryRequirements) \
	X(vkBindBufferMemory) \
	X(vkBindImageMemory) \
	X(vkAllocateMemory) \
	X(vkFreeMemory) \
	X(vkMapMemory) \
	X(vkUnmapMemory) \
	X(vkCreateSampler) \
	X(vkDestroySampler) \
	X(vkCreateDescriptorSetLayout) \
	X(vkDestroyDescriptorSetLayout) \
	X(vkCreateDescriptorPool) \
	X(vkDestroyDescriptorPool) \
	X(vkAllocateDescriptorSets) \
	X(vkFreeDescriptorSets) \
	X(vkUpdateDescriptorSets)

namespace
{

constexpr uint32_t kMaxFramesInFlight = 2;
constexpr uint32_t kCommandPoolReset = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
constexpr VkDeviceSize kVertexChunkSize = 1024 * 1024;
constexpr VkDeviceSize kInitialStagingSize = 256 * 1024;
constexpr uint32_t kDescriptorSetsPerPool = 1024;

struct VkApi
{
	PFN_vkGetInstanceProcAddr getInstanceProcAddr = nullptr;
#define PVZP_VK_DECLARE(name) PFN_##name name = nullptr;
	PVZP_VK_FUNCTIONS(PVZP_VK_DECLARE)
#undef PVZP_VK_DECLARE
};

struct PushConstants
{
	float viewProj[16];
	float uvBounds[4];
	int32_t useTexture;
	int32_t clampUvEnabled;
	int32_t mixedBlend;
};
static_assert(sizeof(PushConstants) == 92, "Push constant layout must match the GLSL block");
static_assert(sizeof(RenderVertex) == 24, "RenderVertex layout must match the Vulkan pipeline");

void MakeOrthoMatrix(float l, float r, float b, float t, float n, float f, float* m)
{
	m[0]  = 2.0f / (r - l);  m[1]  = 0;                m[2]  = 0;                 m[3]  = 0;
	m[4]  = 0;                m[5]  = 2.0f / (t - b);   m[6]  = 0;                 m[7]  = 0;
	m[8]  = 0;                m[9]  = 0;                 m[10] = -2.0f / (f - n);   m[11] = 0;
	m[12] = -(r + l) / (r - l); m[13] = -(t + b) / (t - b); m[14] = -(f + n) / (f - n); m[15] = 1;
}

VkFormat ToVkFormat(PixelFormat format)
{
	switch (format)
	{
	case PixelFormat_A8R8G8B8:
	case PixelFormat_Palette8:
		return VK_FORMAT_R8G8B8A8_UNORM;
	case PixelFormat_A4R4G4B4:
		return VK_FORMAT_R4G4B4A4_UNORM_PACK16;
	case PixelFormat_R5G6B5:
		return VK_FORMAT_R5G6B5_UNORM_PACK16;
	default:
		return VK_FORMAT_UNDEFINED;
	}
}

uint32_t BytesPerPixel(PixelFormat format)
{
	switch (format)
	{
	case PixelFormat_A4R4G4B4:
	case PixelFormat_R5G6B5:
		return 2;
	case PixelFormat_A8R8G8B8:
	case PixelFormat_Palette8:
		return 4;
	default:
		return 0;
	}
}

void LogVkFailure(const char* what, VkResult result)
{
	Sexy::LogErrorLn("Vulkan: {} failed (VkResult {})", what, static_cast<int>(result));
}

}

struct VulkanBackend::Impl
{
	struct TextureResource
	{
		VkImage image = VK_NULL_HANDLE;
		VkDeviceMemory memory = VK_NULL_HANDLE;
		VkImageView view = VK_NULL_HANDLE;
		VkDescriptorSet descriptors[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE }; // [0] nearest, [1] linear
		VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
		PixelFormat format = PixelFormat_Unknown;
		int width = 0;
		int height = 0;
		bool repeat = false;
		bool uploaded = false;
		uint64_t lastUsedSerial = 0;
	};

	struct VertexChunk
	{
		VkBuffer buffer = VK_NULL_HANDLE;
		VkDeviceMemory memory = VK_NULL_HANDLE;
		void* mapped = nullptr;
		VkDeviceSize capacity = 0;
		VkDeviceSize cursor = 0;
	};

	SexyAppBase* app = nullptr;
	VkApi vk;
	bool libraryLoaded = false;
	bool initialized = false;

	VkInstance instance = VK_NULL_HANDLE;
	VkSurfaceKHR surface = VK_NULL_HANDLE;
	VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
	VkPhysicalDevice selectedPhysicalDevice = VK_NULL_HANDLE;
	char deviceName[256] = {};
	VkPhysicalDeviceMemoryProperties memoryProperties{};
	VkDevice device = VK_NULL_HANDLE;
	uint32_t queueFamily = 0;
	VkQueue queue = VK_NULL_HANDLE;

	VkSwapchainKHR swapchain = VK_NULL_HANDLE;
	VkFormat swapchainFormat = VK_FORMAT_UNDEFINED;
	VkExtent2D swapchainExtent{ 0, 0 };
	std::vector<VkImage> swapchainImages;
	std::vector<VkImageView> swapchainImageViews;
	std::vector<VkFramebuffer> framebuffers;
	std::vector<VkSemaphore> renderFinishedSemaphores;

	VkRenderPass renderPass = VK_NULL_HANDLE;
	VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
	VkPipeline pipelines[3][3] = {}; // [blend: normal/additive/mixed][topology: triangles/strip/line strip]
	VkShaderModule vertShader = VK_NULL_HANDLE;
	VkShaderModule fragShader = VK_NULL_HANDLE;

	std::vector<VkDescriptorPool> descriptorPools;
	VkDescriptorPool currentDescriptorPool = VK_NULL_HANDLE;

	VkCommandPool commandPool = VK_NULL_HANDLE;
	VkCommandPool tempCommandPool = VK_NULL_HANDLE;
	VkCommandBuffer commandBuffers[kMaxFramesInFlight] = {};
	VkCommandBuffer tempCommandBuffer = VK_NULL_HANDLE;
	VkSemaphore imageAvailableSemaphores[kMaxFramesInFlight] = {};
	VkFence inFlightFences[kMaxFramesInFlight] = {};
	VkFence tempFence = VK_NULL_HANDLE;

	VkSampler samplers[2][2] = {}; // [linear: no/yes][repeat: no/yes]

	VkBuffer stagingBuffer = VK_NULL_HANDLE;
	VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
	void* stagingMapped = nullptr;
	VkDeviceSize stagingCapacity = 0;

	std::vector<VertexChunk> vertexChunks[kMaxFramesInFlight];

	std::unordered_map<RenderTextureHandle, TextureResource> textures;
	std::vector<TextureResource> retiredTextures;
	RenderTextureHandle whiteTexture = 0;
	uint64_t nextTextureHandle = 1;

	uint64_t nextFrameSerial = 1;
	uint64_t currentFrameSerial = 0;
	uint64_t lastSubmittedSerial = 0;
	uint64_t completedSerial = 0;
	uint64_t submittedSerialPerSlot[kMaxFramesInFlight] = { 0, 0 };

	uint32_t currentFrame = 0;
	uint32_t currentSwapImage = 0;
	bool frameActive = false;
	bool swapchainDirty = false;

	bool haveViewport = false;
	int viewportX = 0;
	int viewportY = 0;
	int viewportWidth = 0;
	int viewportHeight = 0;
	int lastWindowWidth = 0;
	int lastWindowHeight = 0;

	int maxTextureSize = 0;
	uint32_t supportedFormats = 0;
	float ortho[16] = {};

	// ----- lifecycle -----------------------------------------------------
	bool Initialize(SexyAppBase* theApp);
	void Shutdown();

	// ----- Vulkan setup --------------------------------------------------
	bool LoadInstanceFunctions();
	bool CreateInstance();
	bool PickPhysicalDevice();
	bool CreateDevice();
	bool QueryCapabilities();
	bool CreateShaderModules();
	bool CreateDescriptorState();
	bool CreateCommandState();
	bool CreateSamplers();
	bool CreateSwapchainObject();
	bool CreateRenderPass();
	bool CreatePipelines();
	bool CreateSwapchainResources();
	void DestroySwapchainResources();
	bool RecreateSwapchain();
	bool RecreateSurface();
	void DestroyPipelinesAndRenderPass();

	// ----- sync and frames -----------------------------------------------
	bool EnsureFrame();
	void SubmitDraw(const RenderVertex* vertices, uint32_t vertexCount,
		const RenderDrawCommand* commands, uint32_t commandCount);
	void PresentFrame();
	void SetViewportSize(int x, int y, int width, int height);

	// ----- textures ------------------------------------------------------
	bool IsFormatSupported(PixelFormat format) const;
	bool CreateTextureResource(TextureResource& texture, int width, int height, PixelFormat format, bool repeat);
	bool CreateTextureObject(const TextureResource& texture, VkImage* image, VkDeviceMemory* memory, VkImageView* view);
	bool AllocateTextureDescriptors(TextureResource& texture);
	void WriteTextureDescriptors(TextureResource& texture);
	void DestroyTextureResource(TextureResource& texture);
	void DestroyAllTextures();
	bool EnsureStagingBuffer(VkDeviceSize size);
	bool UploadPixels(TextureResource& texture, int width, int height, const void* pixels, PixelFormat format);
	bool UploadTextureData(RenderTextureHandle handle, int width, int height, const void* pixels, PixelFormat format);
	RenderTextureHandle CreateTextureHandle(int width, int height, PixelFormat format, bool repeat);
	void DestroyTextureHandle(RenderTextureHandle handle);
	bool ReadTextureData(RenderTextureHandle handle, int x, int y, int width, int height, void* rgba);
	void PurgeRetiredTextures();

	// ----- immediate GPU work --------------------------------------------
	VkCommandBuffer BeginTempCommand();
	bool EndTempCommand();
	void TransitionImage(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
		VkAccessFlags sourceAccess, VkAccessFlags destinationAccess,
		VkPipelineStageFlags sourceStage, VkPipelineStageFlags destinationStage);
};

namespace
{

void DestroyBuffer(VulkanBackend::Impl& s, VkBuffer& buffer, VkDeviceMemory& memory, void*& mapped)
{
	if (mapped != nullptr && memory != VK_NULL_HANDLE)
		s.vk.vkUnmapMemory(s.device, memory);
	mapped = nullptr;
	if (buffer != VK_NULL_HANDLE)
		s.vk.vkDestroyBuffer(s.device, buffer, nullptr);
	if (memory != VK_NULL_HANDLE)
		s.vk.vkFreeMemory(s.device, memory, nullptr);
	buffer = VK_NULL_HANDLE;
	memory = VK_NULL_HANDLE;
}

uint32_t FindMemoryType(const VkPhysicalDeviceMemoryProperties& properties, uint32_t typeBits, VkMemoryPropertyFlags required)
{
	for (uint32_t i = 0; i < properties.memoryTypeCount; i++)
	{
		if ((typeBits & (1u << i)) != 0 && (properties.memoryTypes[i].propertyFlags & required) == required)
			return i;
	}
	return std::numeric_limits<uint32_t>::max();
}

bool HasDeviceExtension(VulkanBackend::Impl& s, const char* name)
{
	uint32_t count = 0;
	if (s.vk.vkEnumerateDeviceExtensionProperties(s.physicalDevice, nullptr, &count, nullptr) != VK_SUCCESS)
		return false;
	std::vector<VkExtensionProperties> properties(count);
	if (count > 0 && s.vk.vkEnumerateDeviceExtensionProperties(s.physicalDevice, nullptr, &count, properties.data()) != VK_SUCCESS)
		return false;
	for (const auto& property : properties)
	{
		if (std::string_view(property.extensionName) == name)
			return true;
	}
	return false;
}

bool CreateBufferResource(VulkanBackend::Impl& s, VkDeviceSize size, VkBufferUsageFlags usage,
	VkMemoryPropertyFlags memoryProperties, VkBuffer& buffer, VkDeviceMemory& memory, void** mapped)
{
	VkBufferCreateInfo bufferInfo{};
	bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	bufferInfo.size = size;
	bufferInfo.usage = usage;
	bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	VkResult result = s.vk.vkCreateBuffer(s.device, &bufferInfo, nullptr, &buffer);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateBuffer", result);
		return false;
	}

	VkMemoryRequirements requirements{};
	s.vk.vkGetBufferMemoryRequirements(s.device, buffer, &requirements);
	const uint32_t typeIndex = FindMemoryType(s.memoryProperties, requirements.memoryTypeBits, memoryProperties);
	if (typeIndex == std::numeric_limits<uint32_t>::max())
	{
		Sexy::LogErrorLn("Vulkan: no suitable memory type for buffer");
		s.vk.vkDestroyBuffer(s.device, buffer, nullptr);
		buffer = VK_NULL_HANDLE;
		return false;
	}

	VkMemoryAllocateInfo allocationInfo{};
	allocationInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocationInfo.allocationSize = requirements.size;
	allocationInfo.memoryTypeIndex = typeIndex;
	result = s.vk.vkAllocateMemory(s.device, &allocationInfo, nullptr, &memory);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkAllocateMemory", result);
		s.vk.vkDestroyBuffer(s.device, buffer, nullptr);
		buffer = VK_NULL_HANDLE;
		return false;
	}
	result = s.vk.vkBindBufferMemory(s.device, buffer, memory, 0);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkBindBufferMemory", result);
		s.vk.vkFreeMemory(s.device, memory, nullptr);
		s.vk.vkDestroyBuffer(s.device, buffer, nullptr);
		buffer = VK_NULL_HANDLE;
		memory = VK_NULL_HANDLE;
		return false;
	}
	if (mapped != nullptr)
	{
		result = s.vk.vkMapMemory(s.device, memory, 0, VK_WHOLE_SIZE, 0, mapped);
		if (result != VK_SUCCESS)
		{
			LogVkFailure("vkMapMemory", result);
			s.vk.vkFreeMemory(s.device, memory, nullptr);
			s.vk.vkDestroyBuffer(s.device, buffer, nullptr);
			buffer = VK_NULL_HANDLE;
			memory = VK_NULL_HANDLE;
			return false;
		}
	}
	return true;
}

bool CreateImageMemory(VulkanBackend::Impl& s, VkImage image, VkDeviceMemory& memory)
{
	VkMemoryRequirements requirements{};
	s.vk.vkGetImageMemoryRequirements(s.device, image, &requirements);
	uint32_t typeIndex = FindMemoryType(s.memoryProperties, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	if (typeIndex == std::numeric_limits<uint32_t>::max())
		typeIndex = FindMemoryType(s.memoryProperties, requirements.memoryTypeBits, 0);
	if (typeIndex == std::numeric_limits<uint32_t>::max())
		return false;

	VkMemoryAllocateInfo allocationInfo{};
	allocationInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocationInfo.allocationSize = requirements.size;
	allocationInfo.memoryTypeIndex = typeIndex;
	const VkResult result = s.vk.vkAllocateMemory(s.device, &allocationInfo, nullptr, &memory);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkAllocateMemory(image)", result);
		memory = VK_NULL_HANDLE;
		return false;
	}
	if (s.vk.vkBindImageMemory(s.device, image, memory, 0) != VK_SUCCESS)
	{
		s.vk.vkFreeMemory(s.device, memory, nullptr);
		memory = VK_NULL_HANDLE;
		return false;
	}
	return true;
}

}

// ============================================================================
// Lifecycle
// ============================================================================

bool VulkanBackend::Impl::Initialize(SexyAppBase* theApp)
{
	if (initialized)
		return true;
	app = theApp;

	if (GetPlatform() == nullptr || !GetPlatform()->LoadVulkanLoader())
	{
		LogErrorLn("Vulkan: failed to load the Vulkan loader");
		return false;
	}
	libraryLoaded = true;

	vk.getInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetPlatform()->GetVulkanGetInstanceProcAddr());
	if (vk.getInstanceProcAddr == nullptr)
	{
		LogErrorLn("Vulkan: vkGetInstanceProcAddr returned null");
		goto fail;
	}
	vk.vkCreateInstance = reinterpret_cast<PFN_vkCreateInstance>(
		vk.getInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance"));
	if (vk.vkCreateInstance == nullptr)
	{
		LogErrorLn("Vulkan: could not resolve vkCreateInstance");
		goto fail;
	}
	if (!CreateInstance() || !LoadInstanceFunctions())
		goto fail;
	{
		uint64_t aSurface = 0;
		if (!GetPlatform()->CreateVulkanSurface(instance, aSurface))
		{
			LogErrorLn("Vulkan: failed to create surface");
			goto fail;
		}
		surface = (VkSurfaceKHR)aSurface;
	}
	if (!PickPhysicalDevice())
		goto fail;
	if (!CreateDevice() || !QueryCapabilities())
		goto fail;
	if (!CreateCommandState() || !CreateSamplers() || !CreateDescriptorState() || !CreateShaderModules())
		goto fail;
	if (!CreateSwapchainResources())
		goto fail;

	MakeOrthoMatrix(0, (float)app->mWidth, (float)app->mHeight, 0, -10, 10, ortho);

	initialized = true;
	whiteTexture = CreateTextureHandle(1, 1, PixelFormat_A8R8G8B8, false);
	if (whiteTexture == 0)
		goto fail;
	{
		const uint32_t whitePixel = 0xFFFFFFFFu;
		if (!UploadTextureData(whiteTexture, 1, 1, &whitePixel, PixelFormat_A8R8G8B8))
			goto fail;
	}
	LogInfoLn("Vulkan backend initialized: {}, swapchain format {}, extent {}x{}",
		deviceName, static_cast<int>(swapchainFormat),
		swapchainExtent.width, swapchainExtent.height);
	return true;

fail:
	Shutdown();
	return false;
}

void VulkanBackend::Impl::Shutdown()
{
	if (device != VK_NULL_HANDLE && vk.vkDeviceWaitIdle != nullptr)
		vk.vkDeviceWaitIdle(device);

	if (device != VK_NULL_HANDLE)
	{
		DestroyAllTextures();
		DestroySwapchainResources();
		for (int i = 0; i < 2; i++)
		{
			for (auto& chunk : vertexChunks[i])
				DestroyBuffer(*this, chunk.buffer, chunk.memory, chunk.mapped);
			vertexChunks[i].clear();
		}
		DestroyBuffer(*this, stagingBuffer, stagingMemory, stagingMapped);
		stagingCapacity = 0;

		if (pipelineLayout != VK_NULL_HANDLE)
			vk.vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
		pipelineLayout = VK_NULL_HANDLE;
		if (vertShader != VK_NULL_HANDLE)
			vk.vkDestroyShaderModule(device, vertShader, nullptr);
		vertShader = VK_NULL_HANDLE;
		if (fragShader != VK_NULL_HANDLE)
			vk.vkDestroyShaderModule(device, fragShader, nullptr);
		fragShader = VK_NULL_HANDLE;
		if (descriptorSetLayout != VK_NULL_HANDLE)
			vk.vkDestroyDescriptorSetLayout(device, descriptorSetLayout, nullptr);
		descriptorSetLayout = VK_NULL_HANDLE;

		for (VkDescriptorPool pool : descriptorPools)
			vk.vkDestroyDescriptorPool(device, pool, nullptr);
		descriptorPools.clear();
		currentDescriptorPool = VK_NULL_HANDLE;

		for (int i = 0; i < 2; i++)
		{
			for (int j = 0; j < 2; j++)
			{
				if (samplers[i][j] != VK_NULL_HANDLE)
					vk.vkDestroySampler(device, samplers[i][j], nullptr);
				samplers[i][j] = VK_NULL_HANDLE;
			}
		}

		for (uint32_t i = 0; i < kMaxFramesInFlight; i++)
		{
			if (imageAvailableSemaphores[i] != VK_NULL_HANDLE)
				vk.vkDestroySemaphore(device, imageAvailableSemaphores[i], nullptr);
			imageAvailableSemaphores[i] = VK_NULL_HANDLE;
			if (inFlightFences[i] != VK_NULL_HANDLE)
				vk.vkDestroyFence(device, inFlightFences[i], nullptr);
			inFlightFences[i] = VK_NULL_HANDLE;
		}
		if (tempFence != VK_NULL_HANDLE)
			vk.vkDestroyFence(device, tempFence, nullptr);
		tempFence = VK_NULL_HANDLE;
		if (tempCommandPool != VK_NULL_HANDLE)
			vk.vkDestroyCommandPool(device, tempCommandPool, nullptr);
		tempCommandPool = VK_NULL_HANDLE;
		if (commandPool != VK_NULL_HANDLE)
			vk.vkDestroyCommandPool(device, commandPool, nullptr);
		commandPool = VK_NULL_HANDLE;
		for (auto& cb : commandBuffers)
			cb = VK_NULL_HANDLE;
		tempCommandBuffer = VK_NULL_HANDLE;
	}

	if (device != VK_NULL_HANDLE && vk.vkDestroyDevice != nullptr)
	{
		vk.vkDestroyDevice(device, nullptr);
		device = VK_NULL_HANDLE;
	}
	if (surface != VK_NULL_HANDLE && instance != VK_NULL_HANDLE)
	{
		GetPlatform()->DestroyVulkanSurface(instance, static_cast<uint64_t>(reinterpret_cast<uintptr_t>(surface)));
		surface = VK_NULL_HANDLE;
	}
	if (instance != VK_NULL_HANDLE && vk.vkDestroyInstance != nullptr)
	{
		vk.vkDestroyInstance(instance, nullptr);
		instance = VK_NULL_HANDLE;
	}
	if (libraryLoaded)
	{
		GetPlatform()->UnloadVulkanLoader();
		libraryLoaded = false;
	}

	physicalDevice = VK_NULL_HANDLE;
	selectedPhysicalDevice = VK_NULL_HANDLE;
	queue = VK_NULL_HANDLE;
	queueFamily = 0;
	initialized = false;
	whiteTexture = 0;
	nextTextureHandle = 1;
	nextFrameSerial = 1;
	currentFrameSerial = 0;
	lastSubmittedSerial = 0;
	completedSerial = 0;
	submittedSerialPerSlot[0] = submittedSerialPerSlot[1] = 0;
	currentFrame = 0;
	currentSwapImage = 0;
	frameActive = false;
	swapchainDirty = false;
	haveViewport = false;
	lastWindowWidth = lastWindowHeight = 0;
	swapchainFormat = VK_FORMAT_UNDEFINED;
	swapchainExtent = { 0, 0 };
	swapchainImages.clear();
	swapchainImageViews.clear();
	framebuffers.clear();
	renderFinishedSemaphores.clear();
	textures.clear();
	retiredTextures.clear();
	maxTextureSize = 0;
	supportedFormats = 0;
}

bool VulkanBackend::Impl::LoadInstanceFunctions()
{
	const VkInstance aInstance = instance;
	// Android's loader only resolves global commands with a NULL instance;
	// other loaders return them for both, so fall back to the NULL lookup.
#define PVZP_VK_LOAD(name) \
	do { \
		vk.name = reinterpret_cast<PFN_##name>(vk.getInstanceProcAddr(aInstance, #name)); \
		if (vk.name == nullptr) \
			vk.name = reinterpret_cast<PFN_##name>(vk.getInstanceProcAddr(VK_NULL_HANDLE, #name)); \
		if (vk.name == nullptr) { \
			Sexy::LogErrorLn("Vulkan: missing instance function {}", #name); \
			return false; \
		} \
	} while (false);
	PVZP_VK_FUNCTIONS(PVZP_VK_LOAD)
#undef PVZP_VK_LOAD
	return true;
}

bool VulkanBackend::Impl::CreateInstance()
{
	uint32_t extensionCount = 0;
	const char* const* extensions = GetPlatform()->GetVulkanInstanceExtensions(&extensionCount);
	if (extensions == nullptr)
	{
		LogErrorLn("Vulkan: failed to obtain platform instance extensions");
		return false;
	}

	VkApplicationInfo appInfo{};
	appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
	appInfo.pApplicationName = "PvZ-Portable";
	appInfo.applicationVersion = 1;
	appInfo.pEngineName = "PvZ-Portable";
	appInfo.engineVersion = 1;
	appInfo.apiVersion = VK_API_VERSION_1_0;

	VkInstanceCreateInfo createInfo{};
	createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
	createInfo.pApplicationInfo = &appInfo;
	createInfo.enabledExtensionCount = extensionCount;
	createInfo.ppEnabledExtensionNames = extensions;

	const VkResult result = vk.vkCreateInstance(&createInfo, nullptr, &instance);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateInstance", result);
		return false;
	}
	return true;
}

bool VulkanBackend::Impl::PickPhysicalDevice()
{
	uint32_t deviceCount = 0;
	VkResult result = vk.vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr);
	if (result != VK_SUCCESS || deviceCount == 0)
	{
		LogErrorLn("Vulkan: no physical devices available");
		return false;
	}
	std::vector<VkPhysicalDevice> devices(deviceCount);
	result = vk.vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data());
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkEnumeratePhysicalDevices", result);
		return false;
	}

	int bestScore = -1;
	for (VkPhysicalDevice candidate : devices)
	{
		VkPhysicalDeviceProperties properties{};
		vk.vkGetPhysicalDeviceProperties(candidate, &properties);
		if (properties.apiVersion < VK_API_VERSION_1_0)
			continue;

		physicalDevice = candidate;
		if (!HasDeviceExtension(*this, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
		{
			physicalDevice = VK_NULL_HANDLE;
			continue;
		}

		uint32_t familyCount = 0;
		vk.vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
		std::vector<VkQueueFamilyProperties> families(familyCount);
		vk.vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, families.data());

		int chosenFamily = -1;
		for (uint32_t i = 0; i < familyCount; i++)
		{
			if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0)
				continue;
			VkBool32 present = VK_FALSE;
			if (vk.vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &present) == VK_SUCCESS && present)
			{
				chosenFamily = (int)i;
				break;
			}
		}
		if (chosenFamily < 0)
		{
			physicalDevice = VK_NULL_HANDLE;
			continue;
		}

		uint32_t formatCount = 0;
		uint32_t presentModeCount = 0;
		vk.vkGetPhysicalDeviceSurfaceFormatsKHR(candidate, surface, &formatCount, nullptr);
		vk.vkGetPhysicalDeviceSurfacePresentModesKHR(candidate, surface, &presentModeCount, nullptr);
		if (formatCount == 0 || presentModeCount == 0)
		{
			physicalDevice = VK_NULL_HANDLE;
			continue;
		}

		int score = 0;
		switch (properties.deviceType)
		{
		case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: score = 3; break;
		case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: score = 2; break;
		case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: score = 1; break;
		default: score = 0; break;
		}
		if (score > bestScore)
		{
			bestScore = score;
			queueFamily = (uint32_t)chosenFamily;
			std::snprintf(deviceName, sizeof(deviceName), "%s", properties.deviceName);
			selectedPhysicalDevice = candidate;
		}
		physicalDevice = VK_NULL_HANDLE;
	}

	if (selectedPhysicalDevice == VK_NULL_HANDLE)
	{
		LogErrorLn("Vulkan: no surface-capable GPU with swapchain support");
		return false;
	}
	physicalDevice = selectedPhysicalDevice;
	return true;
}

bool VulkanBackend::Impl::CreateDevice()
{
	float priority = 1.0f;
	VkDeviceQueueCreateInfo queueInfo{};
	queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
	queueInfo.queueFamilyIndex = queueFamily;
	queueInfo.queueCount = 1;
	queueInfo.pQueuePriorities = &priority;

	const char* deviceExtensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
	VkDeviceCreateInfo deviceInfo{};
	deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
	deviceInfo.queueCreateInfoCount = 1;
	deviceInfo.pQueueCreateInfos = &queueInfo;
	deviceInfo.enabledExtensionCount = 1;
	deviceInfo.ppEnabledExtensionNames = deviceExtensions;

	const VkResult result = vk.vkCreateDevice(physicalDevice, &deviceInfo, nullptr, &device);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateDevice", result);
		return false;
	}
	vk.vkGetDeviceQueue(device, queueFamily, 0, &queue);
	return true;
}

bool VulkanBackend::Impl::QueryCapabilities()
{
	vk.vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memoryProperties);
	VkPhysicalDeviceProperties properties{};
	vk.vkGetPhysicalDeviceProperties(physicalDevice, &properties);
	maxTextureSize = (int)properties.limits.maxImageDimension2D;
	if (properties.limits.maxPushConstantsSize < sizeof(PushConstants))
	{
		LogErrorLn("Vulkan: push constant limit {} is too small", properties.limits.maxPushConstantsSize);
		return false;
	}
	std::snprintf(deviceName, sizeof(deviceName), "%s", properties.deviceName);
	if (!IsFormatSupported(PixelFormat_A8R8G8B8))
	{
		LogErrorLn("Vulkan: R8G8B8A8_UNORM sampled textures are not supported");
		return false;
	}
	supportedFormats = PixelFormat_A8R8G8B8 | PixelFormat_Palette8;
	if (IsFormatSupported(PixelFormat_A4R4G4B4))
		supportedFormats |= PixelFormat_A4R4G4B4;
	if (IsFormatSupported(PixelFormat_R5G6B5))
		supportedFormats |= PixelFormat_R5G6B5;
	return true;
}

bool VulkanBackend::Impl::CreateCommandState()
{
	VkCommandPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
	poolInfo.flags = kCommandPoolReset;
	poolInfo.queueFamilyIndex = queueFamily;
	VkResult result = vk.vkCreateCommandPool(device, &poolInfo, nullptr, &commandPool);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateCommandPool", result);
		return false;
	}
	result = vk.vkCreateCommandPool(device, &poolInfo, nullptr, &tempCommandPool);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateCommandPool(temp)", result);
		return false;
	}

	VkCommandBufferAllocateInfo allocateInfo{};
	allocateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
	allocateInfo.commandPool = commandPool;
	allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	allocateInfo.commandBufferCount = kMaxFramesInFlight;
	result = vk.vkAllocateCommandBuffers(device, &allocateInfo, commandBuffers);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkAllocateCommandBuffers", result);
		return false;
	}

	allocateInfo.commandPool = tempCommandPool;
	allocateInfo.commandBufferCount = 1;
	result = vk.vkAllocateCommandBuffers(device, &allocateInfo, &tempCommandBuffer);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkAllocateCommandBuffers(temp)", result);
		return false;
	}

	VkSemaphoreCreateInfo semaphoreInfo{};
	semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
	for (uint32_t i = 0; i < kMaxFramesInFlight; i++)
	{
		result = vk.vkCreateSemaphore(device, &semaphoreInfo, nullptr, &imageAvailableSemaphores[i]);
		if (result != VK_SUCCESS)
		{
			LogVkFailure("vkCreateSemaphore(imageAvailable)", result);
			return false;
		}
	}
	VkFenceCreateInfo fenceInfo{};
	fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
	fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
	for (uint32_t i = 0; i < kMaxFramesInFlight; i++)
	{
		result = vk.vkCreateFence(device, &fenceInfo, nullptr, &inFlightFences[i]);
		if (result != VK_SUCCESS)
		{
			LogVkFailure("vkCreateFence(inFlight)", result);
			return false;
		}
	}
	fenceInfo.flags = 0;
	result = vk.vkCreateFence(device, &fenceInfo, nullptr, &tempFence);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateFence(temp)", result);
		return false;
	}
	return true;
}

bool VulkanBackend::Impl::CreateSamplers()
{
	for (int linear = 0; linear < 2; linear++)
	{
		for (int repeat = 0; repeat < 2; repeat++)
		{
			VkSamplerCreateInfo samplerInfo{};
			samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
			samplerInfo.magFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
			samplerInfo.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
			samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
			samplerInfo.addressModeU = repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			samplerInfo.addressModeV = samplerInfo.addressModeU;
			samplerInfo.addressModeW = samplerInfo.addressModeU;
			samplerInfo.compareEnable = VK_FALSE;
			samplerInfo.compareOp = VK_COMPARE_OP_ALWAYS;
			samplerInfo.minLod = 0.0f;
			samplerInfo.maxLod = 0.0f;
			samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
			const VkResult result = vk.vkCreateSampler(device, &samplerInfo, nullptr, &samplers[linear][repeat]);
			if (result != VK_SUCCESS)
			{
				LogVkFailure("vkCreateSampler", result);
				return false;
			}
		}
	}
	return true;
}

bool VulkanBackend::Impl::CreateDescriptorState()
{
	VkDescriptorSetLayoutBinding binding{};
	binding.binding = 0;
	binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	binding.descriptorCount = 1;
	binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

	VkDescriptorSetLayoutCreateInfo layoutInfo{};
	layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	layoutInfo.bindingCount = 1;
	layoutInfo.pBindings = &binding;
	VkResult result = vk.vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &descriptorSetLayout);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateDescriptorSetLayout", result);
		return false;
	}

	VkPushConstantRange pushRange{};
	pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
	pushRange.offset = 0;
	pushRange.size = sizeof(PushConstants);

	VkPipelineLayoutCreateInfo pipelineInfo{};
	pipelineInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	pipelineInfo.setLayoutCount = 1;
	pipelineInfo.pSetLayouts = &descriptorSetLayout;
	pipelineInfo.pushConstantRangeCount = 1;
	pipelineInfo.pPushConstantRanges = &pushRange;
	result = vk.vkCreatePipelineLayout(device, &pipelineInfo, nullptr, &pipelineLayout);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreatePipelineLayout", result);
		return false;
	}

	VkDescriptorPoolSize poolSize{};
	poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	poolSize.descriptorCount = kDescriptorSetsPerPool;
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
	poolInfo.maxSets = kDescriptorSetsPerPool;
	poolInfo.poolSizeCount = 1;
	poolInfo.pPoolSizes = &poolSize;
	result = vk.vkCreateDescriptorPool(device, &poolInfo, nullptr, &currentDescriptorPool);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateDescriptorPool", result);
		return false;
	}
	descriptorPools.push_back(currentDescriptorPool);
	return true;
}

bool VulkanBackend::Impl::CreateShaderModules()
{
	VkShaderModuleCreateInfo vertInfo{};
	vertInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	vertInfo.codeSize = VulkanShaderData::kRenderVertSize;
	vertInfo.pCode = VulkanShaderData::kRenderVert;
	VkResult result = vk.vkCreateShaderModule(device, &vertInfo, nullptr, &vertShader);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateShaderModule(vertex)", result);
		return false;
	}
	VkShaderModuleCreateInfo fragInfo{};
	fragInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	fragInfo.codeSize = VulkanShaderData::kRenderFragSize;
	fragInfo.pCode = VulkanShaderData::kRenderFrag;
	result = vk.vkCreateShaderModule(device, &fragInfo, nullptr, &fragShader);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateShaderModule(fragment)", result);
		return false;
	}
	return true;
}

// ============================================================================
// Swapchain, render pass, pipelines
// ============================================================================

void VulkanBackend::Impl::DestroyPipelinesAndRenderPass()
{
	for (auto& perBlend : pipelines)
	{
		for (auto& pipeline : perBlend)
		{
			if (pipeline != VK_NULL_HANDLE)
				vk.vkDestroyPipeline(device, pipeline, nullptr);
			pipeline = VK_NULL_HANDLE;
		}
	}
	if (renderPass != VK_NULL_HANDLE)
	{
		vk.vkDestroyRenderPass(device, renderPass, nullptr);
		renderPass = VK_NULL_HANDLE;
	}
}

void VulkanBackend::Impl::DestroySwapchainResources()
{
	if (device == VK_NULL_HANDLE)
		return;
	// A surface can be lost between submit calls, while a command buffer still
	// has a render pass open. Close that abandoned recording before destroying
	// the render pass and swapchain; a later PresentFrame would otherwise call
	// vkCmdEndRenderPass on a destroyed render pass and crash the Adreno driver.
	if (frameActive)
	{
		VkCommandBuffer aCommandBuffer = commandBuffers[currentFrame];
		if (aCommandBuffer != VK_NULL_HANDLE)
		{
			vk.vkCmdEndRenderPass(aCommandBuffer);
			vk.vkEndCommandBuffer(aCommandBuffer);
		}
		frameActive = false;
		LogInfoLn("Vulkan: discarded unfinished frame for swapchain recreation");
	}
	for (VkFramebuffer framebuffer : framebuffers)
		vk.vkDestroyFramebuffer(device, framebuffer, nullptr);
	framebuffers.clear();
	DestroyPipelinesAndRenderPass();
	for (VkImageView view : swapchainImageViews)
		vk.vkDestroyImageView(device, view, nullptr);
	swapchainImageViews.clear();
	for (VkSemaphore semaphore : renderFinishedSemaphores)
		vk.vkDestroySemaphore(device, semaphore, nullptr);
	renderFinishedSemaphores.clear();
	if (swapchain != VK_NULL_HANDLE)
		vk.vkDestroySwapchainKHR(device, swapchain, nullptr);
	swapchain = VK_NULL_HANDLE;
	swapchainImages.clear();
	swapchainFormat = VK_FORMAT_UNDEFINED;
	swapchainExtent = { 0, 0 };
}

bool VulkanBackend::Impl::CreateSwapchainObject()
{
	VkSurfaceCapabilitiesKHR capabilities{};
	VkResult result = vk.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, surface, &capabilities);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", result);
		return false;
	}
	uint32_t formatCount = 0;
	vk.vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, nullptr);
	if (formatCount == 0)
	{
		LogErrorLn("Vulkan: surface has no formats");
		return false;
	}
	std::vector<VkSurfaceFormatKHR> formats(formatCount);
	vk.vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, formats.data());

	VkSurfaceFormatKHR chosenFormat = formats[0];
	bool foundFormat = false;
	const VkFormat preferredFormats[] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM };
	for (VkFormat preferred : preferredFormats)
	{
		for (const auto& candidate : formats)
		{
			if (candidate.format == preferred && candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
			{
				chosenFormat = candidate;
				foundFormat = true;
				break;
			}
		}
		if (foundFormat)
			break;
	}
	if (!foundFormat)
	{
		for (const auto& candidate : formats)
		{
			if (candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
			{
				chosenFormat = candidate;
				break;
			}
		}
		LogInfoLn("Vulkan: using fallback swapchain format {}", static_cast<int>(chosenFormat.format));
	}

	uint32_t presentModeCount = 0;
	vk.vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &presentModeCount, nullptr);
	std::vector<VkPresentModeKHR> presentModes(presentModeCount);
	if (presentModeCount > 0)
		vk.vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &presentModeCount, presentModes.data());
	VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
	for (VkPresentModeKHR candidate : presentModes)
	{
		if (candidate == VK_PRESENT_MODE_FIFO_KHR)
		{
			presentMode = candidate;
			break;
		}
	}

	VkExtent2D extent = capabilities.currentExtent;
	if (extent.width == std::numeric_limits<uint32_t>::max())
	{
		int windowWidth = 0, windowHeight = 0;
		if (GetPlatform() != nullptr)
			GetPlatform()->GetDrawableSize(windowWidth, windowHeight);
		extent.width = std::clamp<uint32_t>((uint32_t)std::max(windowWidth, 1), capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
		extent.height = std::clamp<uint32_t>((uint32_t)std::max(windowHeight, 1), capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
	}
	if (extent.width == 0 || extent.height == 0)
	{
		// Minimized windows report a zero-sized surface. Present/Submit will
		// retry after the window has been restored.
		swapchainExtent = extent;
		swapchainFormat = chosenFormat.format;
		swapchainDirty = true;
		return false;
	}

	uint32_t imageCount = capabilities.minImageCount + 1;
	if (capabilities.maxImageCount > 0 && imageCount > capabilities.maxImageCount)
		imageCount = capabilities.maxImageCount;

	VkCompositeAlphaFlagBitsKHR compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
	if ((capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) == 0)
	{
		const VkCompositeAlphaFlagBitsKHR candidates[] = {
			VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
			VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
			VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
		};
		for (auto candidate : candidates)
		{
			if ((capabilities.supportedCompositeAlpha & candidate) != 0)
			{
				compositeAlpha = candidate;
				break;
			}
		}
	}

	VkSwapchainCreateInfoKHR createInfo{};
	createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
	createInfo.surface = surface;
	createInfo.minImageCount = imageCount;
	createInfo.imageFormat = chosenFormat.format;
	createInfo.imageColorSpace = chosenFormat.colorSpace;
	createInfo.imageExtent = extent;
	createInfo.imageArrayLayers = 1;
	createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
	createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
	createInfo.preTransform = capabilities.currentTransform;
#ifdef __ANDROID__
	// Android reports the display rotation through currentTransform. Leaving
	// the transform to the compositor avoids having to rotate every Android
	// viewport and keeps the cross-platform renderer's logical coordinates.
	if ((capabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) != 0)
		createInfo.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
#endif
	createInfo.compositeAlpha = compositeAlpha;
	createInfo.presentMode = presentMode;
	createInfo.clipped = VK_TRUE;
	createInfo.oldSwapchain = VK_NULL_HANDLE;

	result = vk.vkCreateSwapchainKHR(device, &createInfo, nullptr, &swapchain);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateSwapchainKHR", result);
		return false;
	}
	swapchainFormat = chosenFormat.format;
	swapchainExtent = extent;

	vk.vkGetSwapchainImagesKHR(device, swapchain, &imageCount, nullptr);
	swapchainImages.resize(imageCount);
	result = vk.vkGetSwapchainImagesKHR(device, swapchain, &imageCount, swapchainImages.data());
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkGetSwapchainImagesKHR", result);
		return false;
	}

	lastWindowWidth = (int)extent.width;
	lastWindowHeight = (int)extent.height;
	swapchainDirty = false;
	return true;
}

bool VulkanBackend::Impl::CreateRenderPass()
{
	VkAttachmentDescription colorAttachment{};
	colorAttachment.format = swapchainFormat;
	colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
	colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

	VkAttachmentReference colorReference{};
	colorReference.attachment = 0;
	colorReference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

	VkSubpassDescription subpass{};
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.colorAttachmentCount = 1;
	subpass.pColorAttachments = &colorReference;

	VkSubpassDependency dependency{};
	dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
	dependency.dstSubpass = 0;
	dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	dependency.srcAccessMask = 0;
	dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

	VkRenderPassCreateInfo renderPassInfo{};
	renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	renderPassInfo.attachmentCount = 1;
	renderPassInfo.pAttachments = &colorAttachment;
	renderPassInfo.subpassCount = 1;
	renderPassInfo.pSubpasses = &subpass;
	renderPassInfo.dependencyCount = 1;
	renderPassInfo.pDependencies = &dependency;

	const VkResult result = vk.vkCreateRenderPass(device, &renderPassInfo, nullptr, &renderPass);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateRenderPass", result);
		return false;
	}
	return true;
}

bool VulkanBackend::Impl::CreatePipelines()
{
	const VkPrimitiveTopology topologies[3] = {
		VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
		VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
		VK_PRIMITIVE_TOPOLOGY_LINE_STRIP
	};

	VkPipelineShaderStageCreateInfo shaderStages[2]{};
	shaderStages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	shaderStages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	shaderStages[0].module = vertShader;
	shaderStages[0].pName = "main";
	shaderStages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	shaderStages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	shaderStages[1].module = fragShader;
	shaderStages[1].pName = "main";

	VkVertexInputBindingDescription binding{};
	binding.binding = 0;
	binding.stride = sizeof(RenderVertex);
	binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
	VkVertexInputAttributeDescription attributes[3]{};
	attributes[0].location = 0;
	attributes[0].binding = 0;
	attributes[0].format = VK_FORMAT_R32G32B32_SFLOAT;
	attributes[0].offset = offsetof(RenderVertex, sx);
	attributes[1].location = 1;
	attributes[1].binding = 0;
	attributes[1].format = VK_FORMAT_R8G8B8A8_UNORM;
	attributes[1].offset = offsetof(RenderVertex, color);
	attributes[2].location = 2;
	attributes[2].binding = 0;
	attributes[2].format = VK_FORMAT_R32G32_SFLOAT;
	attributes[2].offset = offsetof(RenderVertex, tu);

	VkPipelineVertexInputStateCreateInfo vertexInput{};
	vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	vertexInput.vertexBindingDescriptionCount = 1;
	vertexInput.pVertexBindingDescriptions = &binding;
	vertexInput.vertexAttributeDescriptionCount = 3;
	vertexInput.pVertexAttributeDescriptions = attributes;

	VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
	inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	inputAssembly.primitiveRestartEnable = VK_FALSE;

	VkPipelineViewportStateCreateInfo viewportState{};
	viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	viewportState.viewportCount = 1;
	viewportState.scissorCount = 1;

	VkPipelineRasterizationStateCreateInfo rasterizer{};
	rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	rasterizer.depthClampEnable = VK_FALSE;
	rasterizer.rasterizerDiscardEnable = VK_FALSE;
	rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
	rasterizer.cullMode = VK_CULL_MODE_NONE;
	rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	rasterizer.depthBiasEnable = VK_FALSE;
	rasterizer.lineWidth = 1.0f;

	VkPipelineMultisampleStateCreateInfo multisampling{};
	multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	multisampling.sampleShadingEnable = VK_FALSE;

	VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo dynamicState{};
	dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dynamicState.dynamicStateCount = 2;
	dynamicState.pDynamicStates = dynamicStates;

	VkPipelineColorBlendAttachmentState blendAttachment{};
	blendAttachment.blendEnable = VK_TRUE;
	blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
		| VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
	blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
	blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;

	VkPipelineColorBlendStateCreateInfo colorBlending{};
	colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	colorBlending.logicOpEnable = VK_FALSE;
	colorBlending.attachmentCount = 1;
	colorBlending.pAttachments = &blendAttachment;

	const VkBlendFactor blendFactors[3][4] = {
		// normal: srcRGB, dstRGB, srcAlpha, dstAlpha
		{ VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
		  VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA },
		// additive
		{ VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE,
		  VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE },
		// mixed: the fragment shader produces premultiplied color and zeroes
		// alpha for additive triangles.
		{ VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
		  VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA },
	};

	VkGraphicsPipelineCreateInfo pipelineInfo{};
	pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	pipelineInfo.stageCount = 2;
	pipelineInfo.pStages = shaderStages;
	pipelineInfo.pVertexInputState = &vertexInput;
	pipelineInfo.pInputAssemblyState = &inputAssembly;
	pipelineInfo.pViewportState = &viewportState;
	pipelineInfo.pRasterizationState = &rasterizer;
	pipelineInfo.pMultisampleState = &multisampling;
	pipelineInfo.pColorBlendState = &colorBlending;
	pipelineInfo.pDynamicState = &dynamicState;
	pipelineInfo.layout = pipelineLayout;
	pipelineInfo.renderPass = renderPass;
	pipelineInfo.subpass = 0;

	for (int blend = 0; blend < 3; blend++)
	{
		blendAttachment.srcColorBlendFactor = blendFactors[blend][0];
		blendAttachment.dstColorBlendFactor = blendFactors[blend][1];
		blendAttachment.srcAlphaBlendFactor = blendFactors[blend][2];
		blendAttachment.dstAlphaBlendFactor = blendFactors[blend][3];

		for (int topology = 0; topology < 3; topology++)
		{
			inputAssembly.topology = topologies[topology];
			const VkResult result = vk.vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipelines[blend][topology]);
			if (result != VK_SUCCESS)
			{
				LogVkFailure("vkCreateGraphicsPipelines", result);
				return false;
			}
		}
	}
	return true;
}

bool VulkanBackend::Impl::CreateSwapchainResources()
{
	if (!CreateSwapchainObject())
	{
		// A zero-sized minimized surface is not a hard initialization error.
		if (swapchainExtent.width == 0 || swapchainExtent.height == 0)
			return true;
		DestroySwapchainResources();
		return false;
	}

	if (swapchainImages.empty())
	{
		DestroySwapchainResources();
		return false;
	}

	swapchainImageViews.resize(swapchainImages.size());
	for (size_t i = 0; i < swapchainImages.size(); i++)
	{
		VkImageViewCreateInfo viewInfo{};
		viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
		viewInfo.image = swapchainImages[i];
		viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
		viewInfo.format = swapchainFormat;
		viewInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
		viewInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
		viewInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
		viewInfo.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
		viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		viewInfo.subresourceRange.baseMipLevel = 0;
		viewInfo.subresourceRange.levelCount = 1;
		viewInfo.subresourceRange.baseArrayLayer = 0;
		viewInfo.subresourceRange.layerCount = 1;
		const VkResult result = vk.vkCreateImageView(device, &viewInfo, nullptr, &swapchainImageViews[i]);
		if (result != VK_SUCCESS)
		{
			LogVkFailure("vkCreateImageView(swapchain)", result);
			DestroySwapchainResources();
			return false;
		}
	}

	if (!CreateRenderPass() || !CreatePipelines())
	{
		DestroySwapchainResources();
		return false;
	}

	framebuffers.resize(swapchainImages.size(), VK_NULL_HANDLE);
	for (size_t i = 0; i < swapchainImages.size(); i++)
	{
		VkFramebufferCreateInfo framebufferInfo{};
		framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
		framebufferInfo.renderPass = renderPass;
		framebufferInfo.attachmentCount = 1;
		framebufferInfo.pAttachments = &swapchainImageViews[i];
		framebufferInfo.width = swapchainExtent.width;
		framebufferInfo.height = swapchainExtent.height;
		framebufferInfo.layers = 1;
		const VkResult result = vk.vkCreateFramebuffer(device, &framebufferInfo, nullptr, &framebuffers[i]);
		if (result != VK_SUCCESS)
		{
			LogVkFailure("vkCreateFramebuffer", result);
			DestroySwapchainResources();
			return false;
		}
	}

	renderFinishedSemaphores.resize(swapchainImages.size(), VK_NULL_HANDLE);
	VkSemaphoreCreateInfo semaphoreInfo{};
	semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
	for (size_t i = 0; i < swapchainImages.size(); i++)
	{
		const VkResult result = vk.vkCreateSemaphore(device, &semaphoreInfo, nullptr, &renderFinishedSemaphores[i]);
		if (result != VK_SUCCESS)
		{
			LogVkFailure("vkCreateSemaphore(renderFinished)", result);
			DestroySwapchainResources();
			return false;
		}
	}
	return true;
}

bool VulkanBackend::Impl::RecreateSwapchain()
{
	if (vk.vkDeviceWaitIdle(device) != VK_SUCCESS)
		return false;
	if (lastSubmittedSerial > completedSerial)
	{
		completedSerial = lastSubmittedSerial;
		PurgeRetiredTextures();
	}
	DestroySwapchainResources();
	swapchainDirty = false;
	return CreateSwapchainResources();
}

bool VulkanBackend::Impl::RecreateSurface()
{
	if (!initialized || instance == VK_NULL_HANDLE || device == VK_NULL_HANDLE)
		return false;
	if (vk.vkDeviceWaitIdle(device) != VK_SUCCESS)
		return false;
	if (lastSubmittedSerial > completedSerial)
	{
		completedSerial = lastSubmittedSerial;
		PurgeRetiredTextures();
	}

	DestroySwapchainResources();
	if (surface != VK_NULL_HANDLE)
	{
		GetPlatform()->DestroyVulkanSurface(instance,
			static_cast<uint64_t>(reinterpret_cast<uintptr_t>(surface)));
		surface = VK_NULL_HANDLE;
	}

	uint64_t aSurface = 0;
	if (!GetPlatform()->CreateVulkanSurface(instance, aSurface))
	{
		LogErrorLn("Vulkan: failed to create the recreated Android surface");
		swapchainDirty = true;
		return false;
	}
	surface = reinterpret_cast<VkSurfaceKHR>(static_cast<uintptr_t>(aSurface));
	swapchainDirty = false;
	if (!CreateSwapchainResources())
	{
		LogErrorLn("Vulkan: failed to recreate the swapchain");
		swapchainDirty = true;
		return false;
	}
	return true;
}

// ============================================================================
// Textures
// ============================================================================

bool VulkanBackend::Impl::IsFormatSupported(PixelFormat format) const
{
	const VkFormat vkFormat = ToVkFormat(format);
	if (vkFormat == VK_FORMAT_UNDEFINED)
		return false;
	VkFormatProperties properties{};
	vk.vkGetPhysicalDeviceFormatProperties(physicalDevice, vkFormat, &properties);
	const VkFormatFeatureFlags required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT
		| VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
	return (properties.optimalTilingFeatures & required) == required;
}

bool VulkanBackend::Impl::CreateTextureObject(const TextureResource& texture, VkImage* image, VkDeviceMemory* memory, VkImageView* view)
{
	VkImageCreateInfo imageInfo{};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = ToVkFormat(texture.format);
	imageInfo.extent.width = (uint32_t)texture.width;
	imageInfo.extent.height = (uint32_t)texture.height;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = 1;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

	VkResult result = vk.vkCreateImage(device, &imageInfo, nullptr, image);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateImage", result);
		return false;
	}
	if (!CreateImageMemory(*this, *image, *memory))
	{
		vk.vkDestroyImage(device, *image, nullptr);
		*image = VK_NULL_HANDLE;
		return false;
	}

	VkImageViewCreateInfo viewInfo{};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = *image;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = imageInfo.format;
	viewInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
	viewInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
	viewInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
	viewInfo.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.baseMipLevel = 0;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.baseArrayLayer = 0;
	viewInfo.subresourceRange.layerCount = 1;
	result = vk.vkCreateImageView(device, &viewInfo, nullptr, view);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkCreateImageView(texture)", result);
		vk.vkFreeMemory(device, *memory, nullptr);
		vk.vkDestroyImage(device, *image, nullptr);
		*image = VK_NULL_HANDLE;
		*memory = VK_NULL_HANDLE;
		return false;
	}
	return true;
}

bool VulkanBackend::Impl::AllocateTextureDescriptors(TextureResource& texture)
{
	if (currentDescriptorPool == VK_NULL_HANDLE)
		return false;
	VkDescriptorSetLayout layout = descriptorSetLayout;
	for (int attempt = 0; attempt < 2; attempt++)
	{
		bool aOutOfPool = false;
		for (int i = 0; i < 2; i++)
		{
			VkDescriptorSetAllocateInfo allocateInfo{};
			allocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
			allocateInfo.descriptorPool = currentDescriptorPool;
			allocateInfo.descriptorSetCount = 1;
			allocateInfo.pSetLayouts = &layout;

			// Intel's Windows Vulkan driver has been observed to crash when
			// asked for two descriptor sets in a single vkAllocateDescriptorSets
			// call. Allocate them one at a time; this is equally valid Vulkan.
			const VkResult result = vk.vkAllocateDescriptorSets(device, &allocateInfo, &texture.descriptors[i]);
			if (result == VK_SUCCESS)
				continue;
			if (i == 1)
				vk.vkFreeDescriptorSets(device, currentDescriptorPool, 1, &texture.descriptors[0]);
			texture.descriptors[0] = texture.descriptors[1] = VK_NULL_HANDLE;
			if (result == VK_ERROR_OUT_OF_POOL_MEMORY || result == VK_ERROR_FRAGMENTED_POOL)
			{
				aOutOfPool = true;
				break;
			}
			LogVkFailure("vkAllocateDescriptorSets", result);
			texture.descriptorPool = VK_NULL_HANDLE;
			return false;
		}

		if (!aOutOfPool)
		{
			texture.descriptorPool = currentDescriptorPool;
			return true;
		}
		if (attempt == 1)
		{
			Sexy::LogErrorLn("Vulkan: descriptor pool exhausted");
			texture.descriptorPool = VK_NULL_HANDLE;
			return false;
		}

		VkDescriptorPoolSize poolSize{};
		poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		poolSize.descriptorCount = kDescriptorSetsPerPool;
		VkDescriptorPoolCreateInfo poolInfo{};
		poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
		poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
		poolInfo.maxSets = kDescriptorSetsPerPool;
		poolInfo.poolSizeCount = 1;
		poolInfo.pPoolSizes = &poolSize;
		const VkResult poolResult = vk.vkCreateDescriptorPool(device, &poolInfo, nullptr, &currentDescriptorPool);
		if (poolResult != VK_SUCCESS)
		{
			LogVkFailure("vkCreateDescriptorPool(grow)", poolResult);
			currentDescriptorPool = VK_NULL_HANDLE;
			texture.descriptorPool = VK_NULL_HANDLE;
			return false;
		}
		descriptorPools.push_back(currentDescriptorPool);
	}
	texture.descriptorPool = VK_NULL_HANDLE;
	return false;
}

void VulkanBackend::Impl::WriteTextureDescriptors(TextureResource& texture)
{
	for (int linear = 0; linear < 2; linear++)
	{
		VkDescriptorImageInfo imageInfo{};
		imageInfo.sampler = samplers[linear][texture.repeat ? 1 : 0];
		imageInfo.imageView = texture.view;
		imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = texture.descriptors[linear];
		write.dstBinding = 0;
		write.dstArrayElement = 0;
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.descriptorCount = 1;
		write.pImageInfo = &imageInfo;
		vk.vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
	}
}

bool VulkanBackend::Impl::CreateTextureResource(TextureResource& texture, int width, int height, PixelFormat format, bool repeat)
{
	texture = TextureResource{};
	if (width <= 0 || height <= 0 || !IsFormatSupported(format))
		return false;
	texture.format = format;
	texture.width = width;
	texture.height = height;
	texture.repeat = repeat;
	if (!CreateTextureObject(texture, &texture.image, &texture.memory, &texture.view))
		return false;
	if (!AllocateTextureDescriptors(texture))
	{
		DestroyTextureResource(texture);
		return false;
	}
	WriteTextureDescriptors(texture);
	return true;
}

void VulkanBackend::Impl::DestroyTextureResource(TextureResource& texture)
{
	if (device == VK_NULL_HANDLE)
		return;
	if (texture.descriptors[0] != VK_NULL_HANDLE || texture.descriptors[1] != VK_NULL_HANDLE)
	{
		if (texture.descriptorPool != VK_NULL_HANDLE)
		{
			// Free one set per call for the same Intel driver workaround as
			// AllocateTextureDescriptors: multi-set calls have been observed
			// to fail/crash.
			for (int i = 0; i < 2; i++)
			{
				if (texture.descriptors[i] != VK_NULL_HANDLE)
					vk.vkFreeDescriptorSets(device, texture.descriptorPool, 1, &texture.descriptors[i]);
			}
		}
		texture.descriptors[0] = texture.descriptors[1] = VK_NULL_HANDLE;
	}
	if (texture.view != VK_NULL_HANDLE)
		vk.vkDestroyImageView(device, texture.view, nullptr);
	if (texture.image != VK_NULL_HANDLE)
		vk.vkDestroyImage(device, texture.image, nullptr);
	if (texture.memory != VK_NULL_HANDLE)
		vk.vkFreeMemory(device, texture.memory, nullptr);
	texture = TextureResource{};
}

void VulkanBackend::Impl::DestroyAllTextures()
{
	for (auto& item : textures)
		DestroyTextureResource(item.second);
	textures.clear();
	for (auto& retired : retiredTextures)
		DestroyTextureResource(retired);
	retiredTextures.clear();
	whiteTexture = 0;
}

void VulkanBackend::Impl::PurgeRetiredTextures()
{
	size_t write = 0;
	for (size_t i = 0; i < retiredTextures.size(); i++)
	{
		if (retiredTextures[i].lastUsedSerial <= completedSerial)
			DestroyTextureResource(retiredTextures[i]);
		else
		{
			if (write != i)
				retiredTextures[write] = retiredTextures[i];
			write++;
		}
	}
	retiredTextures.resize(write);
}

RenderTextureHandle VulkanBackend::Impl::CreateTextureHandle(int width, int height, PixelFormat format, bool repeat)
{
	TextureResource texture;
	if (!CreateTextureResource(texture, width, height, format, repeat))
		return 0;
	const RenderTextureHandle handle = nextTextureHandle++;
	textures.emplace(handle, texture);
	return handle;
}

void VulkanBackend::Impl::DestroyTextureHandle(RenderTextureHandle handle)
{
	auto it = textures.find(handle);
	if (it == textures.end())
		return;
	TextureResource texture = it->second;
	textures.erase(it);
	if (texture.lastUsedSerial > completedSerial)
		retiredTextures.push_back(texture);
	else
		DestroyTextureResource(texture);
}

bool VulkanBackend::Impl::EnsureStagingBuffer(VkDeviceSize size)
{
	if (stagingCapacity >= size)
		return true;
	DestroyBuffer(*this, stagingBuffer, stagingMemory, stagingMapped);
	stagingCapacity = std::max(size, kInitialStagingSize);
	void* mapped = nullptr;
	if (!CreateBufferResource(*this, stagingCapacity, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
		VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		stagingBuffer, stagingMemory, &mapped))
	{
		stagingCapacity = 0;
		return false;
	}
	stagingMapped = mapped;
	return true;
}

VkCommandBuffer VulkanBackend::Impl::BeginTempCommand()
{
	vk.vkResetCommandPool(device, tempCommandPool, 0);
	VkCommandBufferBeginInfo beginInfo{};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	const VkResult result = vk.vkBeginCommandBuffer(tempCommandBuffer, &beginInfo);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkBeginCommandBuffer(temp)", result);
		return VK_NULL_HANDLE;
	}
	return tempCommandBuffer;
}

bool VulkanBackend::Impl::EndTempCommand()
{
	VkResult result = vk.vkEndCommandBuffer(tempCommandBuffer);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkEndCommandBuffer(temp)", result);
		return false;
	}
	result = vk.vkResetFences(device, 1, &tempFence);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkResetFences(temp)", result);
		return false;
	}
	VkSubmitInfo submitInfo{};
	submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &tempCommandBuffer;
	result = vk.vkQueueSubmit(queue, 1, &submitInfo, tempFence);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkQueueSubmit(temp)", result);
		return false;
	}
	result = vk.vkWaitForFences(device, 1, &tempFence, VK_TRUE, UINT64_MAX);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkWaitForFences(temp)", result);
		return false;
	}
	return true;
}

void VulkanBackend::Impl::TransitionImage(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
	VkAccessFlags sourceAccess, VkAccessFlags destinationAccess,
	VkPipelineStageFlags sourceStage, VkPipelineStageFlags destinationStage)
{
	VkImageMemoryBarrier barrier{};
	barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	barrier.srcAccessMask = sourceAccess;
	barrier.dstAccessMask = destinationAccess;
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
	vk.vkCmdPipelineBarrier(commandBuffer, sourceStage, destinationStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

bool VulkanBackend::Impl::UploadPixels(TextureResource& texture, int width, int height, const void* pixels, PixelFormat format)
{
	if (width <= 0 || height <= 0 || pixels == nullptr || width > texture.width || height > texture.height)
		return false;
	const uint32_t bytesPerPixel = BytesPerPixel(format);
	if (bytesPerPixel == 0 || ToVkFormat(format) == VK_FORMAT_UNDEFINED)
		return false;
	const VkDeviceSize bytes = (VkDeviceSize)width * (VkDeviceSize)height * bytesPerPixel;
	if (!EnsureStagingBuffer(bytes))
		return false;
	memcpy(stagingMapped, pixels, (size_t)bytes);

	VkCommandBuffer commandBuffer = BeginTempCommand();
	if (commandBuffer == VK_NULL_HANDLE)
		return false;

	const VkImageLayout oldLayout = texture.uploaded ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
	TransitionImage(commandBuffer, texture.image, oldLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		0, VK_ACCESS_TRANSFER_WRITE_BIT,
		VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

	VkBufferImageCopy region{};
	region.bufferOffset = 0;
	region.bufferRowLength = 0;
	region.bufferImageHeight = 0;
	region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	region.imageSubresource.mipLevel = 0;
	region.imageSubresource.baseArrayLayer = 0;
	region.imageSubresource.layerCount = 1;
	region.imageOffset = { 0, 0, 0 };
	region.imageExtent = { (uint32_t)width, (uint32_t)height, 1 };
	vk.vkCmdCopyBufferToImage(commandBuffer, stagingBuffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

	TransitionImage(commandBuffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
		VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

	if (!EndTempCommand())
		return false;
	texture.uploaded = true;
	return true;
}

bool VulkanBackend::Impl::UploadTextureData(RenderTextureHandle handle, int width, int height, const void* pixels, PixelFormat format)
{
	auto it = textures.find(handle);
	if (it == textures.end())
		return false;
	TextureResource& old = it->second;

	// If the texture was already sampled by a pending frame, record its old
	// contents by swapping in a fresh image. Already-recorded draws keep the
	// old descriptor set/image, future draws see the new upload. This mirrors
	// OpenGL's immediate ordering without stalling the frame.
	if (old.lastUsedSerial > completedSerial)
	{
		TextureResource fresh;
		if (!CreateTextureResource(fresh, old.width, old.height, old.format, old.repeat))
			return false;
		if (!UploadPixels(fresh, width, height, pixels, format))
		{
			DestroyTextureResource(fresh);
			return false;
		}
		retiredTextures.push_back(old);
		it->second = fresh;
		return true;
	}

	return UploadPixels(old, width, height, pixels, format);
}

bool VulkanBackend::Impl::ReadTextureData(RenderTextureHandle handle, int x, int y, int width, int height, void* rgba)
{
	auto it = textures.find(handle);
	if (it == textures.end() || rgba == nullptr || width <= 0 || height <= 0)
		return false;
	TextureResource& texture = it->second;

	// Submitted frames may still sample the texture. Wait for them before
	// changing its layout; a still-recording frame has not been submitted yet
	// and the layout is restored below before that frame reaches the GPU.
	if (vk.vkDeviceWaitIdle(device) != VK_SUCCESS)
		return false;
	if (lastSubmittedSerial > completedSerial)
	{
		completedSerial = lastSubmittedSerial;
		PurgeRetiredTextures();
	}

	const uint32_t sourceBytesPerPixel = BytesPerPixel(texture.format);
	if (sourceBytesPerPixel == 0)
		return false;
	const VkDeviceSize sourceBytes = (VkDeviceSize)width * (VkDeviceSize)height * sourceBytesPerPixel;
	if (!EnsureStagingBuffer(sourceBytes))
		return false;

	VkCommandBuffer commandBuffer = BeginTempCommand();
	if (commandBuffer == VK_NULL_HANDLE)
		return false;
	TransitionImage(commandBuffer, texture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		0, VK_ACCESS_TRANSFER_READ_BIT,
		VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

	VkBufferImageCopy region{};
	region.bufferOffset = 0;
	region.bufferRowLength = 0;
	region.bufferImageHeight = 0;
	region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	region.imageSubresource.mipLevel = 0;
	region.imageSubresource.baseArrayLayer = 0;
	region.imageSubresource.layerCount = 1;
	region.imageOffset = { x, y, 0 };
	region.imageExtent = { (uint32_t)width, (uint32_t)height, 1 };
	vk.vkCmdCopyImageToBuffer(commandBuffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stagingBuffer, 1, &region);

	TransitionImage(commandBuffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
		VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

	if (!EndTempCommand())
		return false;

	uint8_t* destination = (uint8_t*)rgba;
	if (texture.format == PixelFormat_A4R4G4B4)
	{
		const uint16_t* source = (const uint16_t*)stagingMapped;
		for (VkDeviceSize i = (VkDeviceSize)width * height; i > 0; i--)
		{
			const uint16_t value = *source++;
			*destination++ = (uint8_t)(((value >> 12) & 0xF) * 17);
			*destination++ = (uint8_t)(((value >> 8) & 0xF) * 17);
			*destination++ = (uint8_t)(((value >> 4) & 0xF) * 17);
			*destination++ = (uint8_t)((value & 0xF) * 17);
		}
	}
	else if (texture.format == PixelFormat_R5G6B5)
	{
		const uint16_t* source = (const uint16_t*)stagingMapped;
		for (VkDeviceSize i = (VkDeviceSize)width * height; i > 0; i--)
		{
			const uint16_t value = *source++;
			const uint8_t r = (uint8_t)((value >> 11) & 0x1F);
			const uint8_t g = (uint8_t)((value >> 5) & 0x3F);
			const uint8_t b = (uint8_t)(value & 0x1F);
			*destination++ = (uint8_t)((r << 3) | (r >> 2));
			*destination++ = (uint8_t)((g << 2) | (g >> 4));
			*destination++ = (uint8_t)((b << 3) | (b >> 2));
			*destination++ = 0xFF;
		}
	}
	else
	{
		memcpy(destination, stagingMapped, (size_t)sourceBytes);
	}
	return true;
}

// ============================================================================
// Frames and draw submission
// ============================================================================

bool VulkanBackend::Impl::EnsureFrame()
{
	if (frameActive)
		return true;
	if (device == VK_NULL_HANDLE || !initialized)
		return false;

	if (swapchainDirty)
	{
		if (!RecreateSwapchain())
			return false;
	}
	if (swapchain == VK_NULL_HANDLE)
		return false;
	if (swapchainExtent.width == 0 || swapchainExtent.height == 0)
		return false;

	VkResult result = vk.vkWaitForFences(device, 1, &inFlightFences[currentFrame], VK_TRUE, UINT64_MAX);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkWaitForFences(frame)", result);
		return false;
	}
	completedSerial = std::max(completedSerial, submittedSerialPerSlot[currentFrame]);
	PurgeRetiredTextures();

	for (auto& chunk : vertexChunks[currentFrame])
		chunk.cursor = 0;

	uint32_t imageIndex = 0;
	bool imageAcquired = false;
	for (int attempt = 0; attempt < 3; attempt++)
	{
		result = vk.vkAcquireNextImageKHR(device, swapchain, UINT64_MAX,
			imageAvailableSemaphores[currentFrame], VK_NULL_HANDLE, &imageIndex);
		if (result == VK_ERROR_OUT_OF_DATE_KHR)
		{
			if (!RecreateSwapchain())
				return false;
			continue;
		}
		if (result == VK_SUBOPTIMAL_KHR)
		{
			swapchainDirty = true;
			imageAcquired = true;
			break;
		}
		if (result != VK_SUCCESS)
		{
			LogVkFailure("vkAcquireNextImageKHR", result);
			return false;
		}
		imageAcquired = true;
		break;
	}
	if (!imageAcquired || imageIndex >= framebuffers.size())
		return false;

	result = vk.vkResetCommandBuffer(commandBuffers[currentFrame], 0);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkResetCommandBuffer", result);
		return false;
	}
	VkCommandBufferBeginInfo beginInfo{};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	result = vk.vkBeginCommandBuffer(commandBuffers[currentFrame], &beginInfo);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkBeginCommandBuffer", result);
		return false;
	}

	VkClearValue clearValue{};
	clearValue.color.float32[0] = 0.0f;
	clearValue.color.float32[1] = 0.0f;
	clearValue.color.float32[2] = 0.0f;
	clearValue.color.float32[3] = 1.0f;
	VkRenderPassBeginInfo renderPassInfo{};
	renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	renderPassInfo.renderPass = renderPass;
	renderPassInfo.framebuffer = framebuffers[imageIndex];
	renderPassInfo.renderArea.offset = { 0, 0 };
	renderPassInfo.renderArea.extent = swapchainExtent;
	renderPassInfo.clearValueCount = 1;
	renderPassInfo.pClearValues = &clearValue;
	vk.vkCmdBeginRenderPass(commandBuffers[currentFrame], &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);

	int vx = 0, vy = 0, vw = (int)swapchainExtent.width, vh = (int)swapchainExtent.height;
	if (haveViewport && viewportWidth > 0 && viewportHeight > 0)
	{
		vx = viewportX;
		vy = viewportY;
		vw = viewportWidth;
		vh = viewportHeight;
	}
	VkViewport viewport{};
	viewport.x = (float)vx;
	viewport.y = (float)vy;
	viewport.width = (float)vw;
	viewport.height = (float)vh;
	viewport.minDepth = 0.0f;
	viewport.maxDepth = 1.0f;
	vk.vkCmdSetViewport(commandBuffers[currentFrame], 0, 1, &viewport);
	VkRect2D scissor{};
	scissor.offset = { vx, vy };
	scissor.extent = { (uint32_t)vw, (uint32_t)vh };
	vk.vkCmdSetScissor(commandBuffers[currentFrame], 0, 1, &scissor);

	currentSwapImage = imageIndex;
	currentFrameSerial = nextFrameSerial++;
	frameActive = true;
	return true;
}

void VulkanBackend::Impl::SubmitDraw(const RenderVertex* theVertices, uint32_t theVertexCount,
	const RenderDrawCommand* theCommands, uint32_t theCommandCount)
{
	if (!EnsureFrame() || theVertices == nullptr || theCommandCount == 0)
		return;

	const VkDeviceSize bytes = (VkDeviceSize)sizeof(RenderVertex) * theVertexCount;
	auto& chunks = vertexChunks[currentFrame];
	VertexChunk* chunk = nullptr;
	for (auto& candidate : chunks)
	{
		const VkDeviceSize alignedCursor = (candidate.cursor + 15u) & ~VkDeviceSize(15u);
		if (alignedCursor + bytes <= candidate.capacity)
		{
			candidate.cursor = alignedCursor;
			chunk = &candidate;
			break;
		}
	}
	if (chunk == nullptr)
	{
		VertexChunk fresh;
		fresh.capacity = std::max(bytes, kVertexChunkSize);
		if (!CreateBufferResource(*this, fresh.capacity, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
			VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
			fresh.buffer, fresh.memory, &fresh.mapped))
			return;
		chunks.push_back(fresh);
		chunk = &chunks.back();
		chunk->cursor = 0;
	}

	memcpy((uint8_t*)chunk->mapped + chunk->cursor, theVertices, (size_t)bytes);
	const VkDeviceSize baseOffset = chunk->cursor;
	chunk->cursor += bytes;

	VkCommandBuffer commandBuffer = commandBuffers[currentFrame];
	vk.vkCmdBindVertexBuffers(commandBuffer, 0, 1, &chunk->buffer, &baseOffset);

	RenderTextureHandle whiteHandle = whiteTexture;
	auto whiteIt = textures.find(whiteHandle);
	VkDescriptorSet whiteDescriptor = whiteIt != textures.end() ? whiteIt->second.descriptors[0] : VK_NULL_HANDLE;

	for (uint32_t i = 0; i < theCommandCount; i++)
	{
		const RenderDrawCommand& command = theCommands[i];
		if (command.vertexCount == 0)
			continue;
		int topologyIndex = -1;
		switch (command.primitive)
		{
		case RenderPrimitiveType::Triangles: topologyIndex = 0; break;
		case RenderPrimitiveType::TriangleStrip: topologyIndex = 1; break;
		case RenderPrimitiveType::LineStrip: topologyIndex = 2; break;
		case RenderPrimitiveType::TriangleFan:
		default:
			continue; // fans are expanded by RenderInterface::GfxEnd
		}
		const int blendIndex = command.state.mixedBlend ? 2
			: (command.state.blend == RenderBlendMode::Additive ? 1 : 0);
		VkPipeline pipeline = pipelines[blendIndex][topologyIndex];
		if (pipeline == VK_NULL_HANDLE)
			continue;
		vk.vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

		VkDescriptorSet descriptor = whiteDescriptor;
		if (command.state.useTexture)
		{
			auto textureIt = textures.find(command.state.texture);
			if (textureIt != textures.end())
			{
				if (textureIt->second.lastUsedSerial < currentFrameSerial)
					textureIt->second.lastUsedSerial = currentFrameSerial;
				descriptor = textureIt->second.descriptors[command.state.linearFilter ? 1 : 0];
			}
		}
		if (descriptor != VK_NULL_HANDLE)
			vk.vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &descriptor, 0, nullptr);

		PushConstants constants{};
		memcpy(constants.viewProj, ortho, sizeof(ortho));
		memcpy(constants.uvBounds, command.state.uvBounds, sizeof(constants.uvBounds));
		constants.useTexture = command.state.useTexture ? 1 : 0;
		constants.clampUvEnabled = command.state.clampUv ? 1 : 0;
		constants.mixedBlend = command.state.mixedBlend ? 1 : 0;
		vk.vkCmdPushConstants(commandBuffer, pipelineLayout,
			VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
			0, sizeof(constants), &constants);

		vk.vkCmdDraw(commandBuffer, command.vertexCount, 1, command.firstVertex, 0);
	}
}

void VulkanBackend::Impl::PresentFrame()
{
	if (device == VK_NULL_HANDLE || !initialized)
		return;
	if (!EnsureFrame())
		return;

	VkCommandBuffer commandBuffer = commandBuffers[currentFrame];
	vk.vkCmdEndRenderPass(commandBuffer);
	VkResult result = vk.vkEndCommandBuffer(commandBuffer);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkEndCommandBuffer", result);
		frameActive = false;
		return;
	}

	const uint32_t slot = currentFrame;
	VkSemaphore waitSemaphore = imageAvailableSemaphores[slot];
	VkSemaphore signalSemaphore = renderFinishedSemaphores[currentSwapImage];
	VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	VkSubmitInfo submitInfo{};
	submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	submitInfo.waitSemaphoreCount = 1;
	submitInfo.pWaitSemaphores = &waitSemaphore;
	submitInfo.pWaitDstStageMask = &waitStage;
	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &commandBuffer;
	submitInfo.signalSemaphoreCount = 1;
	submitInfo.pSignalSemaphores = &signalSemaphore;

	result = vk.vkResetFences(device, 1, &inFlightFences[slot]);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkResetFences", result);
		frameActive = false;
		return;
	}
	result = vk.vkQueueSubmit(queue, 1, &submitInfo, inFlightFences[slot]);
	if (result != VK_SUCCESS)
	{
		LogVkFailure("vkQueueSubmit", result);
		frameActive = false;
		return;
	}
	lastSubmittedSerial = currentFrameSerial;
	submittedSerialPerSlot[slot] = currentFrameSerial;

	VkPresentInfoKHR presentInfo{};
	presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
	presentInfo.waitSemaphoreCount = 1;
	presentInfo.pWaitSemaphores = &signalSemaphore;
	presentInfo.swapchainCount = 1;
	presentInfo.pSwapchains = &swapchain;
	presentInfo.pImageIndices = &currentSwapImage;
	result = vk.vkQueuePresentKHR(queue, &presentInfo);
	if (result == VK_ERROR_OUT_OF_DATE_KHR)
		swapchainDirty = true;
	else if (result == VK_SUBOPTIMAL_KHR)
	{
		// Android's compositor asks for a different pre-rotation once the
		// surface is already presenting upright. Recreating every frame would
		// just hit the same result; resizing still dirties the swapchain via
		// SetViewportSize, and OUT_OF_DATE is handled above.
#ifndef __ANDROID__
		swapchainDirty = true;
#endif
	}
	else if (result != VK_SUCCESS)
		LogVkFailure("vkQueuePresentKHR", result);

	frameActive = false;
	currentFrame = (currentFrame + 1) % kMaxFramesInFlight;
}

void VulkanBackend::Impl::SetViewportSize(int x, int y, int width, int height)
{
	haveViewport = true;
	viewportX = x;
	viewportY = y;
	viewportWidth = width;
	viewportHeight = height;

	if (app == nullptr || GetPlatform() == nullptr || !GetPlatform()->HasWindow())
		return;
	int windowWidth = 0, windowHeight = 0;
	GetPlatform()->GetDrawableSize(windowWidth, windowHeight);
	if (windowWidth > 0 && windowHeight > 0 && (windowWidth != lastWindowWidth || windowHeight != lastWindowHeight))
	{
		lastWindowWidth = windowWidth;
		lastWindowHeight = windowHeight;
		swapchainDirty = true;
	}
}

// ============================================================================
// Backend entry points
// ============================================================================

VulkanBackend::VulkanBackend(SexyAppBase* theApp)
	: RenderBackend(theApp), mImpl(std::make_unique<Impl>())
{
	mImpl->app = theApp;
}

VulkanBackend::~VulkanBackend()
{
	Shutdown();
}

bool VulkanBackend::Init()
{
	return mImpl->Initialize(mApp);
}

void VulkanBackend::Shutdown()
{
	if (mImpl)
		mImpl->Shutdown();
}

bool VulkanBackend::RecreateSurface()
{
	return mImpl->RecreateSurface();
}

const char* VulkanBackend::GetName() const
{
	return "Vulkan 1.0";
}

RenderBackendCapabilities VulkanBackend::GetCapabilities() const
{
	RenderBackendCapabilities caps;
	caps.maxTextureSize = mImpl->maxTextureSize;
	caps.supportedPixelFormats = mImpl->supportedFormats;
	caps.supportsMixedBlend = true;
	return caps;
}

RenderTextureHandle VulkanBackend::CreateTexture(int theWidth, int theHeight, PixelFormat theFormat, bool theRepeat)
{
	return mImpl->CreateTextureHandle(theWidth, theHeight, theFormat, theRepeat);
}

void VulkanBackend::UploadTexture(RenderTextureHandle theTexture, int theWidth, int theHeight, const void* thePixels, PixelFormat theFormat)
{
	mImpl->UploadTextureData(theTexture, theWidth, theHeight, thePixels, theFormat);
}

void VulkanBackend::DestroyTexture(RenderTextureHandle theTexture)
{
	mImpl->DestroyTextureHandle(theTexture);
}

bool VulkanBackend::ReadTexture(RenderTextureHandle theTexture, int theX, int theY, int theWidth, int theHeight, void* theRGBA)
{
	return mImpl->ReadTextureData(theTexture, theX, theY, theWidth, theHeight, theRGBA);
}

void VulkanBackend::Submit(const RenderVertex* theVertices, uint32_t theVertexCount,
	const RenderDrawCommand* theCommands, uint32_t theCommandCount)
{
	mImpl->SubmitDraw(theVertices, theVertexCount, theCommands, theCommandCount);
}

void VulkanBackend::Present()
{
	mImpl->PresentFrame();
}

void VulkanBackend::SetViewport(int theX, int theY, int theWidth, int theHeight)
{
	mImpl->SetViewportSize(theX, theY, theWidth, theHeight);
}
