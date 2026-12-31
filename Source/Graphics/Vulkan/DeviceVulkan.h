#pragma once

#include "Graphics/IDevice.h"

#include "Core/CrCoreForwardDeclarations.h"

#include "crstl/string.h"
#include "crstl/fixed_open_hashmap.h"

namespace crgfx
{
	class TextureVulkan;

	class DeviceVulkan final : public crgfx::IDevice
	{
	public:

		DeviceVulkan(IGraphicsSystem* renderSystem, const crgfx::DeviceDescriptor& descriptor);

		~DeviceVulkan();

		VkInstance GetVkInstance() const { return m_vkInstance; }

		VkDevice GetVkDevice() const { return m_vkDevice; }

		VkPhysicalDevice GetVkPhysicalDevice() const { return m_vkPhysicalDevice; }

		VkPipelineCache GetVkPipelineCache() const { return m_vkPipelineCache; }

		VkPhysicalDeviceProperties GetVkPhysicalDeviceProperties() const { return m_vkPhysicalDeviceProperties2.properties; }

		VmaAllocator GetVmaAllocator() const { return m_vmaAllocator; }

		uint32_t GetVkMemoryType(uint32_t typeBits, VkFlags properties) const;

		// In Vulkan, we create the queues up-front with the device so we reserve previously created queue indices
		uint32_t ReserveVkQueueIndex();

		uint32_t GetVkQueueMaxCount() const;

		uint32_t GetVkQueueFamilyIndex() const;

		VkQueue GetVkGraphicsQueue() const;

		VkCommandBuffer GetVkSwapchainCommandBuffer() const;

		VkCommandPool GetVkGraphicsCommandPool() const;

		void TransitionVkTextureToInitialLayout(const crgfx::TextureVulkan* vulkanTexture, const crgfx::TextureState& textureState);

		void SetVkObjectName(uint64_t vkObject, VkObjectType objectType, const char* name) const;

	private:

		//------------------
		// Resource Creation
		//------------------

		virtual crgfx::ICommandBuffer* CreateCommandBufferPS(const crgfx::CommandBufferDescriptor& descriptor) override;

		virtual IGPUFence* CreateGPUFencePS(bool signaled) override;

		virtual IGPUSemaphore* CreateGPUSemaphorePS() override;

		virtual IHardwareGPUBuffer* CreateHardwareGPUBufferPS(const HardwareGPUBufferDescriptor& descriptor) override;

		virtual ISampler* CreateSamplerPS(const crgfx::SamplerDescriptor& descriptor) override;

		virtual ISwapchain* CreateSwapchainPS(const crgfx::SwapchainDescriptor& swapchainDescriptor) override;

		virtual ITexture* CreateTexturePS(const crgfx::TextureDescriptor& descriptor) override;

		virtual IGraphicsPipeline* CreateGraphicsPipelinePS(const GraphicsPipelineDescriptor& pipelineDescriptor, const GraphicsShaderBytecode& graphicsShaderBytecode, const VertexDescriptor& vertexDescriptor) override;

		virtual IComputePipeline* CreateComputePipelinePS(const ComputeShaderBytecode& computeShaderBytecode) override;

		virtual IMeshPipeline* CreateMeshPipelinePS(const MeshPipelineDescriptor& pipelineDescriptor, const crgfx::MeshShaderBytecode& meshShaderByecode) override;

		virtual IGPUQueryPool* CreateGPUQueryPoolPS(const GPUQueryPoolDescriptor& queryPoolDescriptor) override;

		//--------------------
		// GPU Synchronization
		//--------------------

		virtual crgfx::GPUFenceResult WaitForFencePS(const IGPUFence* fence, uint64_t timeoutNanoseconds) override;

		virtual crgfx::GPUFenceResult GetFenceStatusPS(const IGPUFence* fence) const override;

		virtual void SignalFencePS(crgfx::CommandQueueType::T queueType, const IGPUFence* signalFence) override;

		virtual void ResetFencePS(const IGPUFence* fence) override;

		virtual void WaitIdlePS() override;

		//--------------------
		// Download and Upload
		//--------------------

		virtual uint8_t* BeginTextureUploadPS(const crgfx::ITexture* texture) override;

		virtual void EndTextureUploadPS(const crgfx::ITexture* texture) override;

		virtual uint8_t* BeginBufferUploadPS(const IHardwareGPUBuffer* destinationBuffer) override;

		virtual void EndBufferUploadPS(const IHardwareGPUBuffer* destinationBuffer) override;

		virtual HardwareGPUBufferHandle DownloadBufferPS(const IHardwareGPUBuffer* sourceBuffer) override;

		virtual void SubmitCommandBufferPS(const crgfx::ICommandBuffer* commandBuffer, const IGPUSemaphore* waitSemaphore, const IGPUSemaphore* signalSemaphore, const IGPUFence* signalFence) override;

		void RetrieveQueueFamilies();

		VkResult SelectPhysicalDevice();

		VkResult CreateLogicalDevice();

		// Vulkan-specific support query functions

		bool IsVkDeviceExtensionSupported(const crstl::string& extension);

		// Came from RenderSystem. This is the instance this device was created from
		VkInstance m_vkInstance;

		// https://www.khronos.org/registry/vulkan/specs/1.0/html/vkspec.html#devsandqueues
		VkDevice m_vkDevice;					// Logical device

		VkPhysicalDevice m_vkPhysicalDevice;	// Physical device

		VkPipelineCache m_vkPipelineCache; // Centralized pipeline cache

		crstl::fixed_open_hashset<crstl::string, 512> m_supportedDeviceExtensions;

		// TODO Make this platform-independent
		crstl::fixed_vector<VkFormat, 64> m_supportedRenderTargetFormats;
		crstl::fixed_vector<VkFormat, 128> m_supportedTextureFormats;
		crstl::fixed_vector<VkFormat, 8> m_supportedDepthStencilFormats;
		crstl::fixed_vector<VkFormat, 96> m_supportedVertexBufferFormats;

		// Stores all available memory (type) properties for the physical device

		VkPhysicalDeviceMemoryProperties m_vkPhysicalDeviceMemoryProperties;

		// Stores the different hardware limits reported by this device, e.g. maximum buffer or texture sizes, queue priorities, etc

		VkPhysicalDeviceVulkan11Properties m_vk11PhysicalDeviceProperties;

		VkPhysicalDeviceVulkan12Properties m_vk12PhysicalDeviceProperties;

		VkPhysicalDeviceVulkan13Properties m_vk13PhysicalDeviceProperties;

		VkPhysicalDeviceProperties2 m_vkPhysicalDeviceProperties2;

		// Stores device features such as supported compression, geometry shaders, etc

		VkPhysicalDeviceVulkan11Features m_vk11DeviceSupportedFeatures;

		VkPhysicalDeviceVulkan12Features m_vk12DeviceSupportedFeatures;

		VkPhysicalDeviceVulkan13Features m_vk13DeviceSupportedFeatures;

		VkPhysicalDeviceFeatures2 m_vkDeviceSupportedFeatures2;

		uint32_t m_vkVersion = 0;

		VmaAllocator m_vmaAllocator;

		// Queues
		uint32_t m_maxCommandQueues = 0;
		uint32_t m_commandQueueFamilyIndex = 0; // Index of the queue out of the available ones for our hardware
		uint32_t m_numCommandQueues;

		VkQueue m_vkGraphicsQueue;
		VkCommandPool m_vkGraphicsCommandPool;

		// Swapchain command list
		VkCommandBuffer m_vkSwapchainCommandBuffer;
	};
};