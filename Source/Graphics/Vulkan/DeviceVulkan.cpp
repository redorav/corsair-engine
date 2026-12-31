#include "Graphics/CrRendering_pch.h"

#include "GraphicsSystemVulkan.h"
#include "DeviceVulkan.h"

#include "CommandBufferVulkan.h"
#include "TextureVulkan.h"
#include "SamplerVulkan.h"
#include "SwapchainVulkan.h"
#include "GPUBufferVulkan.h"
#include "GPUSynchronizationVulkan.h"
#include "GPUQueryPoolVulkan.h"

#include "Core/CrCommandLine.h"
#include "Core/Logging/ICrDebug.h"

// https://zeux.io/2019/07/17/serializing-pipeline-cache/
// https://www.khronos.org/registry/vulkan/specs/1.2-extensions/html/vkspec.html#pipelines-cache-header
struct VkPipelineCacheHeader
{
	uint32_t dataSize; // Length in bytes of the entire pipeline cache header written as a stream of bytes, with the least significant byte first
	uint32_t version;  // A VkPipelineCacheHeaderVersion value written as a stream of bytes, with the least significant byte first

	uint32_t vendorID; // A vendor ID equal to VkPhysicalDeviceProperties::vendorID written as a stream of bytes, with the least significant byte first
	uint32_t deviceID; // A device ID equal to VkPhysicalDeviceProperties::deviceID written as a stream of bytes, with the least significant byte first

	uint8_t uuid[VK_UUID_SIZE]; // A pipeline cache ID equal to VkPhysicalDeviceProperties::pipelineCacheUUID
};

namespace crgfx
{
	DeviceVulkan::DeviceVulkan(IGraphicsSystem* renderSystem, const crgfx::DeviceDescriptor& descriptor) : IDevice(renderSystem, descriptor)
		, m_numCommandQueues(0)
	{
		m_vkInstance = static_cast<const GraphicsSystemVulkan*>(renderSystem)->GetVkInstance();

		// 2. Select the physical device (can be multi-GPU)
		// TODO This needs to come from outside as part of the render device creation
		// We select a physical device, and create as many logical devices as we need
		SelectPhysicalDevice();

		// 3. Query queue families
		// TODO This also needs to live in the RenderSystem
		RetrieveQueueFamilies();

		// 4. Create logical device. Connects the physical device to a logical vkDevice.
		// Also specifies desired queues.
		CreateLogicalDevice();

		VmaAllocatorCreateInfo allocatorCreateInfo = {};
		allocatorCreateInfo.flags = 0; // Use to enable via certain extensions
		allocatorCreateInfo.physicalDevice = m_vkPhysicalDevice;
		allocatorCreateInfo.device = m_vkDevice;
		allocatorCreateInfo.preferredLargeHeapBlockSize = 0;
		allocatorCreateInfo.pAllocationCallbacks = nullptr;
		allocatorCreateInfo.pDeviceMemoryCallbacks = nullptr;
		allocatorCreateInfo.pHeapSizeLimit = nullptr;
		allocatorCreateInfo.pVulkanFunctions = nullptr;
		allocatorCreateInfo.instance = m_vkInstance;
		allocatorCreateInfo.vulkanApiVersion = VK_API_VERSION_1_0;
		allocatorCreateInfo.pTypeExternalMemoryHandleTypes = nullptr;

		vmaCreateAllocator(&allocatorCreateInfo, &m_vmaAllocator);

		// 5. Create main command queue. This will take care of the main command buffers and present

		// TODO Rework the queue indices
		uint32_t commandQueueIndex = ReserveVkQueueIndex();
		vkGetDeviceQueue(m_vkDevice, GetVkQueueFamilyIndex(), commandQueueIndex, &m_vkGraphicsQueue);

		// Create a command pool from which the queue can allocate command buffers
		VkCommandPoolCreateInfo cmdPoolInfo = {};
		cmdPoolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
		cmdPoolInfo.queueFamilyIndex = GetVkQueueFamilyIndex();

		// TODO Apparently it's better to not specify the RESET flag and reset the command pool, but we don't
		// do that at the moment
		// https://www.reddit.com/r/vulkan/comments/5zwfot/whats_your_command_buffer_allocation_strategy/
		cmdPoolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
		VkResult vkResult = vkCreateCommandPool(m_vkDevice, &cmdPoolInfo, nullptr, &m_vkGraphicsCommandPool);
		CrAssert(vkResult == VK_SUCCESS);

		// Load serialized pipeline cache from disk. This pipeline cache is invalid if the uuid doesn't match
		crstl::vector<char> pipelineCacheData;
		LoadPipelineCache(pipelineCacheData);

		VkPipelineCacheCreateInfo pipelineCacheCreateInfo = {};
		pipelineCacheCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;

		if (!pipelineCacheData.empty())
		{
			const VkPipelineCacheHeader& pipelineCacheHeader = reinterpret_cast<VkPipelineCacheHeader&>(*pipelineCacheData.data());
			bool matchesUUID = memcmp(pipelineCacheHeader.uuid, m_vkPhysicalDeviceProperties2.properties.pipelineCacheUUID, VK_UUID_SIZE) == 0;

			if (matchesUUID)
			{
				CrLog("Serialized pipeline cache matches UUID");
				pipelineCacheCreateInfo.pInitialData = pipelineCacheData.data();
				pipelineCacheCreateInfo.initialDataSize = pipelineCacheData.size();
			}
			else
			{
				CrLog("Serialized pipeline cache does not match UUID. Creating empty pipeline cache");
			}
		}

		vkResult = vkCreatePipelineCache(m_vkDevice, &pipelineCacheCreateInfo, nullptr, &m_vkPipelineCache);
		CrAssertMsg(vkResult == VK_SUCCESS, "Failed to create pipeline cache");

		// Create command buffer just for swapchain transitions
		VkCommandBufferAllocateInfo commandBufferAllocateInfo = {};
		commandBufferAllocateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
		commandBufferAllocateInfo.commandPool = m_vkGraphicsCommandPool;
		commandBufferAllocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		commandBufferAllocateInfo.commandBufferCount = 1;
		VkResult result = vkAllocateCommandBuffers(m_vkDevice, &commandBufferAllocateInfo, &m_vkSwapchainCommandBuffer);
		CrAssert(result == VK_SUCCESS);

		SetVkObjectName((uint64_t)m_vkSwapchainCommandBuffer, VK_OBJECT_TYPE_COMMAND_BUFFER, "Swapchain Command Buffer");
	}

	DeviceVulkan::~DeviceVulkan()
	{
		vmaDestroyAllocator(m_vmaAllocator);

		// Store pipeline cache to disk
		size_t pipelineCacheSize = 0;
		vkGetPipelineCacheData(m_vkDevice, m_vkPipelineCache, &pipelineCacheSize, nullptr);

		crstl::vector<char> pipelineCacheData(pipelineCacheSize);
		vkGetPipelineCacheData(m_vkDevice, m_vkPipelineCache, &pipelineCacheSize, pipelineCacheData.data());

		StorePipelineCache(pipelineCacheData.data(), pipelineCacheSize);
	}

	crgfx::GPUFenceResult DeviceVulkan::WaitForFencePS(const IGPUFence* fence, uint64_t timeoutNanoseconds)
	{
		VkFence vkFence = static_cast<const GPUFenceVulkan*>(fence)->GetVkFence();

		VkResult result = vkWaitForFences(m_vkDevice, 1, &vkFence, true, timeoutNanoseconds);

		switch (result)
		{
		case VK_SUCCESS: return crgfx::GPUFenceResult::Success;
		case VK_TIMEOUT: return crgfx::GPUFenceResult::TimeoutOrNotReady;
		default: return crgfx::GPUFenceResult::Error;
		}
	}

	crgfx::GPUFenceResult DeviceVulkan::GetFenceStatusPS(const IGPUFence* fence) const
	{
		VkResult result = vkGetFenceStatus(m_vkDevice, static_cast<const GPUFenceVulkan*>(fence)->GetVkFence());

		switch (result)
		{
		case VK_SUCCESS: return crgfx::GPUFenceResult::Success;
		case VK_NOT_READY: return crgfx::GPUFenceResult::TimeoutOrNotReady;
		default: return crgfx::GPUFenceResult::Error;
		}
	}

	void DeviceVulkan::SignalFencePS(crgfx::CommandQueueType::T queueType, const IGPUFence* fence)
	{
		CrAssert(fence != nullptr);

		if (queueType == crgfx::CommandQueueType::Graphics)
		{
			VkResult result = vkQueueSubmit(m_vkGraphicsQueue, 0, nullptr, static_cast<const GPUFenceVulkan*>(fence)->GetVkFence());
			CrAssert(result == VK_SUCCESS);
		}
		else
		{
			CrAssertMsg(false, "Not implemented");
		}
	}

	void DeviceVulkan::ResetFencePS(const IGPUFence* fence)
	{
		VkFence vkFence = static_cast<const GPUFenceVulkan*>(fence)->GetVkFence();
		vkResetFences(m_vkDevice, 1, &vkFence);
	}

	void DeviceVulkan::WaitIdlePS()
	{
		vkDeviceWaitIdle(m_vkDevice);
	}

	uint8_t* DeviceVulkan::BeginTextureUploadPS(const crgfx::ITexture* texture)
	{
		uint32_t stagingBufferSizeBytes = texture->GetUsedGPUMemory();

		HardwareGPUBufferDescriptor stagingBufferDescriptor(crgfx::BufferUsage::TransferSrc, crgfx::MemoryAccess::StagingUpload, (uint32_t)stagingBufferSizeBytes);
		stagingBufferDescriptor.name = "Texture Upload Staging Buffer";

		TextureUpload textureUpload;
		textureUpload.stagingBuffer = CreateHardwareGPUBuffer(stagingBufferDescriptor);
		textureUpload.mipmapStart = 0;
		textureUpload.mipmapCount = texture->GetMipmapCount();
		textureUpload.sliceStart = 0;
		textureUpload.sliceCount = texture->GetSliceCount();

		CrHash textureHash(&texture, sizeof(texture));

		// Add to the open uploads for when we end the texture upload
		m_openTextureUploads.insert(textureHash, textureUpload);

		return (uint8_t*)static_cast<HardwareGPUBufferVulkan*>(textureUpload.stagingBuffer.get())->Lock();
	}

	void DeviceVulkan::EndTextureUploadPS(const crgfx::ITexture* texture)
	{
		CrHash textureHash(&texture, sizeof(texture));
		const auto textureUploadIter = m_openTextureUploads.find(textureHash);
		CrAssertMsg(textureUploadIter != m_openTextureUploads.end(), "Tried ending texture upload with no begin");

		const TextureUpload& textureUpload = textureUploadIter->second;

		const TextureVulkan* vulkanTexture = static_cast<const TextureVulkan*>(texture);
		HardwareGPUBufferVulkan* vulkanStagingBuffer = static_cast<HardwareGPUBufferVulkan*>(textureUpload.stagingBuffer.get());

		vulkanStagingBuffer->Unlock();

		const crvk::VkImageTransitionInfo& vkImageStateInfo = crvk::GetVkImageStateInfo(texture->GetFormat(), vulkanTexture->GetDefaultState().layout);

		CommandBufferVulkan* vulkanCommandBuffer = static_cast<CommandBufferVulkan*>(GetAuxiliaryCommandBuffer().get());
		{
			VkImageAspectFlags vkImageAspectMask = crvk::GetVkImageAspectFlags(vulkanTexture->GetFormat());

			// Transition the texture image layout to transfer target, so we can safely copy our buffer data into it
			VkImageSubresourceRange subresourceRange;
			subresourceRange.aspectMask = vkImageAspectMask;
			subresourceRange.baseMipLevel = textureUpload.mipmapStart;
			subresourceRange.levelCount = textureUpload.mipmapCount;
			subresourceRange.baseArrayLayer = textureUpload.sliceStart;
			subresourceRange.layerCount = textureUpload.sliceCount;

			VkImageMemoryBarrier imageMemoryBarrier;
			imageMemoryBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
			imageMemoryBarrier.pNext = nullptr;
			imageMemoryBarrier.image = vulkanTexture->GetVkImage();
			imageMemoryBarrier.subresourceRange = subresourceRange;
			imageMemoryBarrier.srcAccessMask = 0;
			imageMemoryBarrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			imageMemoryBarrier.oldLayout = vkImageStateInfo.imageLayout;
			imageMemoryBarrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			imageMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			imageMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

			// Insert a memory dependency at the proper pipeline stages that will execute the image layout transition 
			// Source pipeline stage is host write/read execution (VK_PIPELINE_STAGE_HOST_BIT)
			// Destination pipeline stage is copy command execution (VK_PIPELINE_STAGE_TRANSFER_BIT)
			vkCmdPipelineBarrier(vulkanCommandBuffer->GetVkCommandBuffer(), VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &imageMemoryBarrier);

			// Setup buffer copy regions for each mip level
			crstl::fixed_vector<VkBufferImageCopy, crgfx::MaxMipmaps> bufferCopyRegions;

			for (uint32_t mip = textureUpload.mipmapStart; mip < textureUpload.mipmapStart + textureUpload.mipmapCount; mip++)
			{
				VkBufferImageCopy bufferCopyRegion;
				bufferCopyRegion.imageSubresource.aspectMask = vkImageAspectMask;
				bufferCopyRegion.imageSubresource.mipLevel = mip;
				bufferCopyRegion.imageSubresource.baseArrayLayer = textureUpload.sliceStart;
				bufferCopyRegion.imageSubresource.layerCount = textureUpload.sliceCount;
				bufferCopyRegion.imageExtent = { max(texture->GetWidth() >> mip, 1u), max(texture->GetHeight() >> mip, 1u), max(texture->GetDepth() >> mip, 1u) };
				bufferCopyRegion.imageOffset = { 0, 0, 0 };

				bufferCopyRegion.bufferOffset = texture->GetDDSMipSliceLayout(mip, 0).offsetBytes;
				bufferCopyRegion.bufferRowLength = 0;
				bufferCopyRegion.bufferImageHeight = 0;
				bufferCopyRegions.push_back(bufferCopyRegion);
			}

			// Copy mip levels from staging buffer into texture memory
			vkCmdCopyBufferToImage(vulkanCommandBuffer->GetVkCommandBuffer(), vulkanStagingBuffer->GetVkBuffer(), vulkanTexture->GetVkImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<uint32_t>(bufferCopyRegions.size()), bufferCopyRegions.data());

			// Once the data has been uploaded we transfer to the texture image to the shader read layout, so it can be sampled from
			imageMemoryBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			imageMemoryBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
			imageMemoryBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			imageMemoryBarrier.newLayout = vkImageStateInfo.imageLayout;

			// Insert a memory dependency at the proper pipeline stages that will execute the image layout transition 
			// Source pipeline stage stage is copy command execution (VK_PIPELINE_STAGE_TRANSFER_BIT)
			// Destination pipeline stage fragment shader access (VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)
			vkCmdPipelineBarrier(vulkanCommandBuffer->GetVkCommandBuffer(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &imageMemoryBarrier);
		}

		m_openTextureUploads.erase(textureUploadIter);
	}

	uint8_t* DeviceVulkan::BeginBufferUploadPS(const IHardwareGPUBuffer* destinationBuffer)
	{
		uint32_t stagingBufferSizeBytes = destinationBuffer->GetSizeBytes();

		HardwareGPUBufferDescriptor stagingBufferDescriptor(crgfx::BufferUsage::TransferSrc, crgfx::MemoryAccess::StagingUpload, (uint32_t)stagingBufferSizeBytes);
		stagingBufferDescriptor.name = "Buffer Upload Staging Buffer";

		BufferUpload bufferUpload;
		bufferUpload.stagingBuffer = CreateHardwareGPUBuffer(stagingBufferDescriptor);
		bufferUpload.destinationBuffer = destinationBuffer;
		bufferUpload.sizeBytes = destinationBuffer->GetSizeBytes();
		bufferUpload.sourceOffsetBytes = 0;
		bufferUpload.destinationOffsetBytes = 0; // TODO Add as parameter

		CrHash bufferHash(&destinationBuffer, sizeof(destinationBuffer));

		// Add to the open uploads for when we end the texture upload
		m_openBufferUploads.insert(bufferHash, bufferUpload);

		return (uint8_t*)static_cast<HardwareGPUBufferVulkan*>(bufferUpload.stagingBuffer.get())->Lock();
	}

	void DeviceVulkan::EndBufferUploadPS(const IHardwareGPUBuffer* destinationBuffer)
	{
		CrHash bufferHash(&destinationBuffer, sizeof(destinationBuffer));
		const auto bufferUploadIter = m_openBufferUploads.find(bufferHash);
		CrAssertMsg(bufferUploadIter != m_openBufferUploads.end(), "Tried ending buffer upload with no begin");

		const BufferUpload& bufferUpload = bufferUploadIter->second;

		const HardwareGPUBufferVulkan* vulkanDestinationBuffer = static_cast<const HardwareGPUBufferVulkan*>(destinationBuffer);
		HardwareGPUBufferVulkan* vulkanStagingBuffer = static_cast<HardwareGPUBufferVulkan*>(bufferUpload.stagingBuffer.get());

		vulkanStagingBuffer->Unlock();

		CommandBufferVulkan* vulkanCommandBuffer = static_cast<CommandBufferVulkan*>(GetAuxiliaryCommandBuffer().get());
		{
			VkBufferMemoryBarrier bufferMemoryBarrier;
			bufferMemoryBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
			bufferMemoryBarrier.pNext = nullptr;
			bufferMemoryBarrier.srcAccessMask = VK_ACCESS_NONE_KHR;
			bufferMemoryBarrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			bufferMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			bufferMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			bufferMemoryBarrier.buffer = vulkanDestinationBuffer->GetVkBuffer();
			bufferMemoryBarrier.offset = 0;
			bufferMemoryBarrier.size = vulkanDestinationBuffer->GetSizeBytes();

			// Insert a memory dependency at the proper pipeline stages that will execute the image layout transition 
			// Source pipeline stage is host write/read execution (VK_PIPELINE_STAGE_HOST_BIT)
			// Destination pipeline stage is copy command execution (VK_PIPELINE_STAGE_TRANSFER_BIT)
			vkCmdPipelineBarrier(vulkanCommandBuffer->GetVkCommandBuffer(), VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &bufferMemoryBarrier, 0, nullptr);

			VkBufferCopy bufferCopyRegion;
			bufferCopyRegion.size = vulkanDestinationBuffer->GetSizeBytes();
			bufferCopyRegion.srcOffset = bufferUpload.sourceOffsetBytes;
			bufferCopyRegion.dstOffset = bufferUpload.destinationOffsetBytes;

			vkCmdCopyBuffer(vulkanCommandBuffer->GetVkCommandBuffer(), vulkanStagingBuffer->GetVkBuffer(), vulkanDestinationBuffer->GetVkBuffer(), 1, &bufferCopyRegion);

			// Once the data has been uploaded we transfer to the texture image to the shader read layout, so it can be sampled from
			bufferMemoryBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			bufferMemoryBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

			// Insert a memory dependency at the proper pipeline stages that will execute the image layout transition 
			// Source pipeline stage stage is copy command execution (VK_PIPELINE_STAGE_TRANSFER_BIT)
			// Destination pipeline stage fragment shader access (VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)
			vkCmdPipelineBarrier(vulkanCommandBuffer->GetVkCommandBuffer(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 1, &bufferMemoryBarrier, 0, nullptr);
		}

		m_openBufferUploads.erase(bufferUploadIter);
	}

	HardwareGPUBufferHandle DeviceVulkan::DownloadBufferPS(const IHardwareGPUBuffer* sourceBuffer)
	{
		uint32_t stagingBufferSizeBytes = sourceBuffer->GetSizeBytes();

		HardwareGPUBufferDescriptor stagingBufferDescriptor(crgfx::BufferUsage::TransferDst, crgfx::MemoryAccess::StagingDownload, stagingBufferSizeBytes);
		HardwareGPUBufferHandle stagingBuffer = CreateHardwareGPUBuffer(stagingBufferDescriptor);
		HardwareGPUBufferVulkan* vulkanStagingBuffer = static_cast<HardwareGPUBufferVulkan*>(stagingBuffer.get());

		CommandBufferVulkan* vulkanCommandBuffer = static_cast<CommandBufferVulkan*>(GetAuxiliaryCommandBuffer().get());
		{
			const HardwareGPUBufferVulkan* vulkanSourceBuffer = static_cast<const HardwareGPUBufferVulkan*>(sourceBuffer);

			VkBufferCopy copyRegions;
			copyRegions.srcOffset = 0;
			copyRegions.dstOffset = 0;
			copyRegions.size = stagingBufferSizeBytes;

			VkBufferMemoryBarrier bufferMemoryBarrier;
			bufferMemoryBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
			bufferMemoryBarrier.pNext = nullptr;
			bufferMemoryBarrier.srcAccessMask = VK_ACCESS_NONE_KHR;
			bufferMemoryBarrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			bufferMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			bufferMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			bufferMemoryBarrier.buffer = vulkanSourceBuffer->GetVkBuffer();
			bufferMemoryBarrier.offset = 0;
			bufferMemoryBarrier.size = stagingBufferSizeBytes;

			vkCmdPipelineBarrier(vulkanCommandBuffer->GetVkCommandBuffer(), VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &bufferMemoryBarrier, 0, nullptr);

			vkCmdCopyBuffer(vulkanCommandBuffer->GetVkCommandBuffer(), vulkanSourceBuffer->GetVkBuffer(), vulkanStagingBuffer->GetVkBuffer(), 1, &copyRegions);

			bufferMemoryBarrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			bufferMemoryBarrier.dstAccessMask = VK_ACCESS_NONE_KHR;

			vkCmdPipelineBarrier(vulkanCommandBuffer->GetVkCommandBuffer(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &bufferMemoryBarrier, 0, nullptr);
		}

		return stagingBuffer;
	}

	void DeviceVulkan::SubmitCommandBufferPS(const crgfx::ICommandBuffer* commandBuffer, const IGPUSemaphore* waitSemaphore, const IGPUSemaphore* signalSemaphore, const IGPUFence* signalFence)
	{
		VkSubmitInfo submitInfo = {};
		submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
		submitInfo.commandBufferCount = 1;

		VkPipelineStageFlags waitStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT; // TODO Need more control over this, probably best to put inside the semaphore object

		if (waitSemaphore)
		{
			VkSemaphore vkSemaphore = static_cast<const GPUSemaphoreVulkan*>(waitSemaphore)->GetVkSemaphore();
			submitInfo.pWaitSemaphores = &vkSemaphore;
			submitInfo.waitSemaphoreCount = 1;
			submitInfo.pWaitDstStageMask = &waitStageMask;
		}

		if (signalSemaphore)
		{
			VkSemaphore vkSemaphore = static_cast<const GPUSemaphoreVulkan*>(signalSemaphore)->GetVkSemaphore();
			submitInfo.pSignalSemaphores = &vkSemaphore;
			submitInfo.signalSemaphoreCount = 1;
		}

		submitInfo.pCommandBuffers = &static_cast<const CommandBufferVulkan*>(commandBuffer)->GetVkCommandBuffer();

		VkResult result = vkQueueSubmit(m_vkGraphicsQueue, 1, &submitInfo, signalFence ? static_cast<const GPUFenceVulkan*>(signalFence)->GetVkFence() : nullptr);
		CrAssert(result == VK_SUCCESS);
	}

	VkResult DeviceVulkan::SelectPhysicalDevice()
	{
		VkResult result;

		uint32_t gpuCount = 0; // TODO Put in header file of RenderSystem
		result = vkEnumeratePhysicalDevices(m_vkInstance, &gpuCount, nullptr);
		CrAssertMsg(result == VK_SUCCESS && gpuCount > 0, "No GPUs found");

		crstl::vector<VkPhysicalDevice> physicalDevices(gpuCount);
		result = vkEnumeratePhysicalDevices(m_vkInstance, &gpuCount, physicalDevices.data());
		CrAssertMsg(result == VK_SUCCESS && gpuCount > 0, "No GPUs found");

		crgfx::GraphicsVendor::T preferredVendor = m_deviceProperties.preferredVendor;

		struct SelectedDevice
		{
			crgfx::GraphicsVendor::T vendor = crgfx::GraphicsVendor::Unknown;
			uint32_t priority = 0;
			uint32_t index = 0xffffffff;
		};

		SelectedDevice maxPriorityDevice;
		SelectedDevice maxPriorityPreferredDevice;

		// Select from the list of available GPUs which one we want to use. A priority system will automatically select the best available from the list
		for (uint32_t i = 0; i < physicalDevices.size(); ++i)
		{
			VkPhysicalDeviceProperties vkPhysicalDeviceProperties;
			vkGetPhysicalDeviceProperties(physicalDevices[i], &vkPhysicalDeviceProperties);

			crgfx::GraphicsVendor::T graphicsVendor = crgfx::GraphicsVendor::FromVendorID(vkPhysicalDeviceProperties.vendorID);

			uint32_t priority = 0;
			priority |= vkPhysicalDeviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? (1 << 31) : 0;
			priority |= vkPhysicalDeviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? (1 << 30) : 0;
			priority |= vkPhysicalDeviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU ? (1 << 29) : 0;
			priority |= vkPhysicalDeviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? (1 << 28) : 0;

			if (maxPriorityDevice.priority < priority)
			{
				maxPriorityDevice.priority = priority;
				maxPriorityDevice.index = i;
			}

			if (graphicsVendor == preferredVendor)
			{
				if (maxPriorityPreferredDevice.priority < priority)
				{
					maxPriorityPreferredDevice.priority = priority;
					maxPriorityPreferredDevice.index = i;
				}
			}
		}

		// If we've found a device from the vendor we prefer, use that
		// Otherwise, use the best detected device
		if (maxPriorityPreferredDevice.index != 0xffffffff)
		{
			m_vkPhysicalDevice = physicalDevices[maxPriorityPreferredDevice.index];
		}
		else
		{
			m_vkPhysicalDevice = physicalDevices[maxPriorityDevice.index];
		}

		// Query physical device properties
		vkGetPhysicalDeviceMemoryProperties(m_vkPhysicalDevice, &m_vkPhysicalDeviceMemoryProperties);

		for (uint32_t i = 0; i < m_vkPhysicalDeviceMemoryProperties.memoryHeapCount; ++i)
		{
			VkMemoryHeap memoryHeap = m_vkPhysicalDeviceMemoryProperties.memoryHeaps[i];
			if (memoryHeap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
			{
				m_deviceProperties.gpuMemoryBytes += memoryHeap.size;
			}
		}

		// Enumerate device extensions
		{
			uint32_t extensionCount;
			vkEnumerateDeviceExtensionProperties(m_vkPhysicalDevice, nullptr, &extensionCount, nullptr);
			crstl::vector<VkExtensionProperties> extensions(extensionCount);
			vkEnumerateDeviceExtensionProperties(m_vkPhysicalDevice, nullptr, &extensionCount, extensions.data());

			for (const VkExtensionProperties& extension : extensions)
			{
				m_supportedDeviceExtensions.insert(extension.extensionName);
			}
		}

		// Get initial properties from a function we know is supported in version 1.0
		// This is here only to get the Vulkan version supported by this physical device

		vkGetPhysicalDeviceProperties(m_vkPhysicalDevice, &m_vkPhysicalDeviceProperties2.properties);
		m_vkVersion = m_vkPhysicalDeviceProperties2.properties.apiVersion;
		uint32_t vulkanVersionMajor = VK_API_VERSION_MAJOR(m_vkVersion);
		uint32_t vulkanVersionMinor = VK_API_VERSION_MINOR(m_vkVersion);
		uint32_t vulkanVersionPatch = VK_API_VERSION_PATCH(m_vkVersion);

		m_deviceProperties.graphicsApiDisplay.append_sprintf("%s %d.%d.%d", crgfx::GraphicsApi::ToString(crgfx::GraphicsApi::Vulkan), vulkanVersionMajor, vulkanVersionMinor, vulkanVersionPatch);

		// Populate the render device properties into the platform-independent structure
		m_deviceProperties.vendor = crgfx::GraphicsVendor::FromVendorID(m_vkPhysicalDeviceProperties2.properties.vendorID);

		m_vk11PhysicalDeviceProperties = {};
		m_vk11PhysicalDeviceProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES;

		m_vk12PhysicalDeviceProperties = {};
		m_vk12PhysicalDeviceProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;

		m_vk13PhysicalDeviceProperties = {};
		m_vk13PhysicalDeviceProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES;

		m_vk11DeviceSupportedFeatures = {};
		m_vk11DeviceSupportedFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;

		m_vk12DeviceSupportedFeatures = {};
		m_vk12DeviceSupportedFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;

		m_vk13DeviceSupportedFeatures = {};
		m_vk13DeviceSupportedFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;

		VkDriverId driverId = VK_DRIVER_ID_MAX_ENUM;

		if (m_deviceProperties.vendor == crgfx::GraphicsVendor::NVIDIA)
		{
			driverId = VK_DRIVER_ID_NVIDIA_PROPRIETARY;
		}
		else if (m_deviceProperties.vendor == crgfx::GraphicsVendor::Intel)
		{
			driverId = VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS;
		}
		else if (m_deviceProperties.vendor == crgfx::GraphicsVendor::AMD)
		{
			driverId = VK_DRIVER_ID_AMD_PROPRIETARY;
		}

		// Starting from Vulkan 1.1 we have this alternative available. There is also an extension that basically no one supports
		if (m_vkVersion >= VK_API_VERSION_1_1)
		{
			m_vkPhysicalDeviceProperties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
			m_vkPhysicalDeviceProperties2.pNext = &m_vk11PhysicalDeviceProperties;

			m_vkDeviceSupportedFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
			m_vkDeviceSupportedFeatures2.pNext = &m_vk11DeviceSupportedFeatures;

			// Starting from 1.2 we get even more properties
			if (m_vkVersion >= VK_API_VERSION_1_2)
			{
				m_vk11PhysicalDeviceProperties.pNext = &m_vk12PhysicalDeviceProperties;
				m_vk11DeviceSupportedFeatures.pNext = &m_vk12DeviceSupportedFeatures;
			}

			if (m_vkVersion >= VK_API_VERSION_1_3)
			{
				m_vk12PhysicalDeviceProperties.pNext = &m_vk13PhysicalDeviceProperties;
				m_vk12DeviceSupportedFeatures.pNext = &m_vk13DeviceSupportedFeatures;
			}

			vkGetPhysicalDeviceProperties2(m_vkPhysicalDevice, &m_vkPhysicalDeviceProperties2);

			vkGetPhysicalDeviceFeatures2(m_vkPhysicalDevice, &m_vkDeviceSupportedFeatures2);

			// We check for the Vulkan version to avoid overriding the previously derived driverId
			if (m_vkVersion >= VK_API_VERSION_1_2)
			{
				driverId = m_vk12PhysicalDeviceProperties.driverID;
			}
		}
		else
		{
			vkGetPhysicalDeviceFeatures(m_vkPhysicalDevice, &m_vkDeviceSupportedFeatures2.features);
		}

		uint32_t driverVersionEncoded = m_vkPhysicalDeviceProperties2.properties.driverVersion;

		m_deviceProperties.driverVersion.major = VK_API_VERSION_MAJOR(driverVersionEncoded);
		m_deviceProperties.driverVersion.minor = VK_API_VERSION_MINOR(driverVersionEncoded);
		m_deviceProperties.driverVersion.patch = VK_API_VERSION_PATCH(driverVersionEncoded);

		// https://github.com/baldurk/renderdoc/blob/v1.x/renderdoc/driver/vulkan/vk_common.cpp
		if (driverId == VK_DRIVER_ID_NVIDIA_PROPRIETARY)
		{
			m_deviceProperties.driverVersion.major = ((uint32_t)(driverVersionEncoded) >> (8 + 8 + 6)) & 0x3ff;
			m_deviceProperties.driverVersion.minor = ((uint32_t)(driverVersionEncoded) >> (8 + 6)) & 0xff;

			uint32_t secondary = ((uint32_t)(driverVersionEncoded) >> 6) & 0x0ff;
			uint32_t tertiary = driverVersionEncoded & 0x03f;

			m_deviceProperties.driverVersion.patch = (secondary << 8) | tertiary;
		}
		else if (driverId == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS)
		{
			m_deviceProperties.driverVersion.major = ((uint32_t)(driverVersionEncoded) >> 14) & 0x3fff;
			m_deviceProperties.driverVersion.minor = (uint32_t)(driverVersionEncoded) & 0x3fff;
			m_deviceProperties.driverVersion.patch = 0;
		}

		m_deviceProperties.description = m_vkPhysicalDeviceProperties2.properties.deviceName;
		m_deviceProperties.maxConstantBufferRange = m_vkPhysicalDeviceProperties2.properties.limits.maxUniformBufferRange;
		m_deviceProperties.maxTextureDimension1D = m_vkPhysicalDeviceProperties2.properties.limits.maxImageDimension1D;
		m_deviceProperties.maxTextureDimension2D = m_vkPhysicalDeviceProperties2.properties.limits.maxImageDimension2D;
		m_deviceProperties.maxTextureDimension3D = m_vkPhysicalDeviceProperties2.properties.limits.maxImageDimension3D;
		m_deviceProperties.isUMA = m_vkPhysicalDeviceProperties2.properties.deviceType & VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;

		// A pipeline cache belonging to renderdoc is invalid (it never has the same hash), so we don't want to 
		// store it or even delete a previous cache just because renderdoc can't use or create one.
		uint8_t* cacheUUID = m_vkPhysicalDeviceProperties2.properties.pipelineCacheUUID;
		m_isValidPipelineCache = !(cacheUUID[0] == 'r' && cacheUUID[1] == 'd' && cacheUUID[2] == 'o' && cacheUUID[3] == 'c');

		// Loop through all available formats and add to supported lists. These will be useful later 
		// when determining availability and features.

		VkFormatProperties formatProperties;
		for (crgfx::DataFormat::T dataFormat = (crgfx::DataFormat::T)0; dataFormat < crgfx::DataFormat::Count; ++dataFormat)
		{
			VkFormat format = crvk::GetVkFormat((crgfx::DataFormat::T)dataFormat);
			vkGetPhysicalDeviceFormatProperties(m_vkPhysicalDevice, (VkFormat)format, &formatProperties);

			// Format must support depth stencil attachment for optimal tiling
			if (formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
			{
				m_supportedDepthStencilFormats.push_back(format);
			}

			if (formatProperties.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT)
			{
				m_supportedVertexBufferFormats.push_back(format);
			}

			if (formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)
			{
				m_supportedTextureFormats.push_back(format);
			}

			if (formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)
			{
				m_supportedRenderTargetFormats.push_back(format);
			}
		}

		return result;
	}

	crgfx::ICommandBuffer* DeviceVulkan::CreateCommandBufferPS(const crgfx::CommandBufferDescriptor& descriptor)
	{
		return new CommandBufferVulkan(this, descriptor);
	}

	IGPUFence* DeviceVulkan::CreateGPUFencePS(bool signaled)
	{
		return new GPUFenceVulkan(this, signaled);
	}

	IGPUSemaphore* DeviceVulkan::CreateGPUSemaphorePS()
	{
		return new GPUSemaphoreVulkan(this);
	}

	IHardwareGPUBuffer* DeviceVulkan::CreateHardwareGPUBufferPS(const HardwareGPUBufferDescriptor& descriptor)
	{
		return new HardwareGPUBufferVulkan(this, descriptor);
	}

	ISampler* DeviceVulkan::CreateSamplerPS(const crgfx::SamplerDescriptor& descriptor)
	{
		return new SamplerVulkan(this, descriptor);
	}

	ISwapchain* DeviceVulkan::CreateSwapchainPS(const crgfx::SwapchainDescriptor& swapchainDescriptor)
	{
		return new SwapchainVulkan(this, swapchainDescriptor);
	}

	ITexture* DeviceVulkan::CreateTexturePS(const crgfx::TextureDescriptor& descriptor)
	{
		return new TextureVulkan(this, descriptor);
	}

	IGraphicsPipeline* DeviceVulkan::CreateGraphicsPipelinePS(const GraphicsPipelineDescriptor& pipelineDescriptor, const GraphicsShaderBytecode& graphicsShaderBytecode, const VertexDescriptor& vertexDescriptor)
	{
		return new GraphicsPipelineVulkan(this, pipelineDescriptor, graphicsShaderBytecode, vertexDescriptor);
	}

	IComputePipeline* DeviceVulkan::CreateComputePipelinePS(const ComputeShaderBytecode& computeShaderBytecode)
	{
		return new ComputePipelineVulkan(this, computeShaderBytecode);
	}

	IMeshPipeline* DeviceVulkan::CreateMeshPipelinePS(const MeshPipelineDescriptor& pipelineDescriptor, const MeshShaderBytecode& meshShaderBytecode)
	{
		return new MeshPipelineVulkan(this, pipelineDescriptor, meshShaderBytecode);
	}

	IGPUQueryPool* DeviceVulkan::CreateGPUQueryPoolPS(const GPUQueryPoolDescriptor& queryPoolDescriptor)
	{
		return new GPUQueryPoolVulkan(this, queryPoolDescriptor);
	}

	void DeviceVulkan::RetrieveQueueFamilies()
	{
		struct QueueProperties
		{
			bool doesGraphics;
			bool doesCompute;
			bool doesCopy;
			bool doesPresent;
			uint32_t maxQueues;
		};

		// Select appropriate queues that can ideally do graphics, compute and copy. Some graphics hardware can have multiple queue types.
		// We also create the logical device with the information of how many queues of a type we want. We create them up front and we retrieve
		// them later. This is different to what DX12/Metal do in that we need to allocate them ourselves up front.
		uint32_t queueFamilyCount;
		vkGetPhysicalDeviceQueueFamilyProperties(m_vkPhysicalDevice, &queueFamilyCount, nullptr);

		crstl::vector<VkQueueFamilyProperties> vkQueueProperties(queueFamilyCount);
		vkGetPhysicalDeviceQueueFamilyProperties(m_vkPhysicalDevice, &queueFamilyCount, vkQueueProperties.data());

		crstl::vector<QueueProperties> queueProperties(queueFamilyCount);

		for (uint32_t i = 0; i < queueFamilyCount; ++i)
		{
			VkQueueFamilyProperties& queueProperty = vkQueueProperties[i];
			uint32_t flags = queueProperty.queueFlags;
			queueProperties[i].doesGraphics = (flags & VK_QUEUE_GRAPHICS_BIT) != 0;
			queueProperties[i].doesCompute = (flags & VK_QUEUE_COMPUTE_BIT) != 0;
			queueProperties[i].doesCopy = (flags & VK_QUEUE_TRANSFER_BIT) != 0;
			queueProperties[i].maxQueues = queueProperty.queueCount;

			queueProperties[i].doesPresent = queueProperties[i].doesGraphics;
		}

		for (uint32_t i = 0; i < queueFamilyCount; ++i)
		{
			if (queueProperties[i].doesGraphics &&
				queueProperties[i].doesCompute &&
				queueProperties[i].doesCopy &&
				queueProperties[i].doesPresent)
			{
				m_commandQueueFamilyIndex = i;
				m_maxCommandQueues = queueProperties[i].maxQueues;
				break;
			}
		}

		CrAssertMsg(m_maxCommandQueues > 0, "Couldn't find appropriate queue for the render device");
	}

	VkResult DeviceVulkan::CreateLogicalDevice()
	{
		crstl::vector<const char*> enabledDeviceExtensions;

		if (IsVkDeviceExtensionSupported(VK_KHR_SWAPCHAIN_EXTENSION_NAME))
		{
			enabledDeviceExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
		}

		// To use D3D-compatible viewports
		if (IsVkDeviceExtensionSupported(VK_KHR_MAINTENANCE1_EXTENSION_NAME))
		{
			enabledDeviceExtensions.push_back(VK_KHR_MAINTENANCE1_EXTENSION_NAME);
		}

		// Avoid the awful renderpass API
		if (IsVkDeviceExtensionSupported(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME))
		{
			enabledDeviceExtensions.push_back(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
		}

		// To use instance id inside a shader
		if (m_vkVersion < VK_API_VERSION_1_1)
		{
			if (IsVkDeviceExtensionSupported(VK_KHR_SHADER_DRAW_PARAMETERS_EXTENSION_NAME))
			{
				enabledDeviceExtensions.push_back(VK_KHR_SHADER_DRAW_PARAMETERS_EXTENSION_NAME);
			}
		}

		// Allow conservative rasterization
		if (IsVkDeviceExtensionSupported(VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME))
		{
			enabledDeviceExtensions.push_back(VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME);
			m_deviceProperties.features.conservativeRasterization = true;
		}

		if (IsVkDeviceExtensionSupported(VK_EXT_MESH_SHADER_EXTENSION_NAME))
		{
			enabledDeviceExtensions.push_back(VK_EXT_MESH_SHADER_EXTENSION_NAME);
			m_deviceProperties.features.meshShaders = true;
		}

		// We allocate queues up front, which are later retrieved. We don't really allocate command queues
		// on demand, we have them cached within the device at creation time
		crstl::vector<float> queuePriorities(m_maxCommandQueues);
		VkDeviceQueueCreateInfo queueCreateInfo = {};
		queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
		queueCreateInfo.queueFamilyIndex = m_commandQueueFamilyIndex;
		queueCreateInfo.queueCount = m_maxCommandQueues;
		queueCreateInfo.pQueuePriorities = queuePriorities.data();

		VkDeviceCreateInfo deviceCreateInfo = {};
		deviceCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
		deviceCreateInfo.queueCreateInfoCount = 1; // TODO Potentially create other types of queues
		deviceCreateInfo.pQueueCreateInfos = &queueCreateInfo;

		VkPhysicalDeviceFeatures2 vkDeviceEnabledFeatures {};
		vkDeviceEnabledFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
		vkDeviceEnabledFeatures.features = m_vkDeviceSupportedFeatures2.features;

		void** ppNext = &vkDeviceEnabledFeatures.pNext;

		if (m_vkVersion >= VK_API_VERSION_1_2)
		{
			*ppNext = &m_vk12DeviceSupportedFeatures;
			ppNext = &m_vk12DeviceSupportedFeatures.pNext;
			//m_vk11DeviceSupportedFeatures.pNext = &m_vk12DeviceSupportedFeatures;
		}

		if (m_vkVersion >= VK_API_VERSION_1_3)
		{
			*ppNext = &m_vk13DeviceSupportedFeatures;
			ppNext = &m_vk13DeviceSupportedFeatures.pNext;
		}

		// Enable all available features
		// TODO Enable what we actually need, and assert on essential features that the device doesn't support
		if (m_vkVersion >= VK_API_VERSION_1_1)
		{
			deviceCreateInfo.pNext = &vkDeviceEnabledFeatures;
		}
		else
		{
			deviceCreateInfo.pEnabledFeatures = &vkDeviceEnabledFeatures.features;
		}

		if (enabledDeviceExtensions.size() > 0)
		{
			deviceCreateInfo.enabledExtensionCount = (uint32_t)enabledDeviceExtensions.size();
			deviceCreateInfo.ppEnabledExtensionNames = enabledDeviceExtensions.data();
		}

		VkPhysicalDeviceMeshShaderFeaturesEXT meshShaderFeatures {};
		meshShaderFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT;
		meshShaderFeatures.meshShader = VK_TRUE;
		meshShaderFeatures.taskShader = VK_TRUE;

		*ppNext = &meshShaderFeatures;
		ppNext = &meshShaderFeatures.pNext;

		VkResult vkResult = vkCreateDevice(m_vkPhysicalDevice, &deviceCreateInfo, nullptr, &m_vkDevice);
		CrAssertMsg(vkResult == VK_SUCCESS, "Could not create vkDevice");

		m_deviceProperties.features.tessellation    = vkDeviceEnabledFeatures.features.tessellationShader;
		m_deviceProperties.features.geometryShaders = vkDeviceEnabledFeatures.features.geometryShader;
		m_deviceProperties.features.compressionBC   = vkDeviceEnabledFeatures.features.textureCompressionBC;
		m_deviceProperties.features.compressionETC  = vkDeviceEnabledFeatures.features.textureCompressionETC2;
		m_deviceProperties.features.compressionASTC = vkDeviceEnabledFeatures.features.textureCompressionASTC_LDR;

		return vkResult;
	}

	bool DeviceVulkan::IsVkDeviceExtensionSupported(const crstl::string& extension)
	{
		return m_supportedDeviceExtensions.find(extension) != m_supportedDeviceExtensions.end();
	}

	uint32_t DeviceVulkan::GetVkMemoryType(uint32_t typeBits, VkFlags properties) const
	{
		for (uint32_t i = 0; i < VK_MAX_MEMORY_TYPES; i++)
		{
			if ((typeBits & 1) == 1)
			{
				if ((m_vkPhysicalDeviceMemoryProperties.memoryTypes[i].propertyFlags & properties) == properties)
				{
					return i;
				}
			}
			typeBits >>= 1;
		}

		return VK_MAX_MEMORY_TYPES;
	}

	uint32_t DeviceVulkan::ReserveVkQueueIndex()
	{
		uint32_t queueIndex = m_numCommandQueues;

		CrAssertMsg(queueIndex < m_maxCommandQueues, "No more command queues available");

		m_numCommandQueues++;

		// TODO The number of queues depends on the type of queue and the capabilities
		return queueIndex;
	}

	uint32_t DeviceVulkan::GetVkQueueMaxCount() const
	{
		// TODO There is a maximum based on type of command queue and capability
		return m_maxCommandQueues;
	}

	uint32_t DeviceVulkan::GetVkQueueFamilyIndex() const
	{
		// TODO Need to return an index based on type of queue, capabilities, etc.
		return m_commandQueueFamilyIndex;
	}

	VkQueue DeviceVulkan::GetVkGraphicsQueue() const
	{
		return m_vkGraphicsQueue;
	}

	VkCommandBuffer DeviceVulkan::GetVkSwapchainCommandBuffer() const
	{
		return m_vkSwapchainCommandBuffer;
	}

	VkCommandPool DeviceVulkan::GetVkGraphicsCommandPool() const
	{
		return m_vkGraphicsCommandPool;
	}

	// Transitions texture to an initial, predictable state
	void DeviceVulkan::TransitionVkTextureToInitialLayout(const crgfx::TextureVulkan* vulkanTexture, const crgfx::TextureState& textureState)
	{
		// Transition all resources to their initial state
		VkImageSubresourceRange subresourceRange;
		subresourceRange.aspectMask = crvk::GetVkImageAspectFlags(vulkanTexture->GetFormat());
		subresourceRange.baseMipLevel = 0;
		subresourceRange.levelCount = vulkanTexture->GetMipmapCount();
		subresourceRange.baseArrayLayer = 0;
		subresourceRange.layerCount = vulkanTexture->GetSliceCount();

		const crvk::VkImageTransitionInfo& imageStateInfo = crvk::GetVkImageStateInfo(vulkanTexture->GetFormat(), textureState.layout);

		VkImageMemoryBarrier imageMemoryBarrier;
		imageMemoryBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		imageMemoryBarrier.pNext = nullptr;
		imageMemoryBarrier.image = vulkanTexture->GetVkImage();
		imageMemoryBarrier.subresourceRange = subresourceRange;
		imageMemoryBarrier.srcAccessMask = 0;
		imageMemoryBarrier.dstAccessMask = imageStateInfo.accessMask;

		// Initial layout is undefined. We'll never use this state again
		imageMemoryBarrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		imageMemoryBarrier.newLayout = imageStateInfo.imageLayout;
		imageMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		imageMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

		// No need to specify anything special
		CommandBufferVulkan* vulkanCommandBuffer = static_cast<CommandBufferVulkan*>(GetAuxiliaryCommandBuffer().get());
		vkCmdPipelineBarrier(vulkanCommandBuffer->GetVkCommandBuffer(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &imageMemoryBarrier);
	}

	void DeviceVulkan::SetVkObjectName(uint64_t vkObject, VkObjectType objectType, const char* name) const
	{
		if (vkSetDebugUtilsObjectName && name && name[0] != 0)
		{
			VkDebugUtilsObjectNameInfoEXT nameInfo = {};
			nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
			nameInfo.objectType = objectType;
			nameInfo.objectHandle = vkObject;
			nameInfo.pObjectName = name;
			vkSetDebugUtilsObjectName(m_vkDevice, &nameInfo);
		}
	}
};