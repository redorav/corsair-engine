#include "Graphics/CrRendering_pch.h"

#include "CommandBufferVulkan.h"
#include "DeviceVulkan.h"
#include "TextureVulkan.h"
#include "SamplerVulkan.h"
#include "GPUBufferVulkan.h"

#include "Graphics/RenderPassDescriptor.h"
#include "Graphics/CrShaderResourceMetadata.h"
#include "Graphics/CrGraphics.h"

#include "Core/Logging/ICrDebug.h"

#include "crstl/array.h"

namespace crgfx
{
	CommandBufferVulkan::CommandBufferVulkan(crgfx::DeviceVulkan* vulkanRenderDevice, const crgfx::CommandBufferDescriptor& descriptor)
		: crgfx::ICommandBuffer(vulkanRenderDevice, descriptor)
	{
		VkDevice vkDevice = vulkanRenderDevice->GetVkDevice();

		// We need to tell the API the number of max. requested descriptors per type
		crstl::array<VkDescriptorPoolSize, 5> typeCounts;

		typeCounts[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
		typeCounts[0].descriptorCount = 6400;

		typeCounts[1].type = VK_DESCRIPTOR_TYPE_SAMPLER;
		typeCounts[1].descriptorCount = 6400;

		typeCounts[2].type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
		typeCounts[2].descriptorCount = 6400;

		typeCounts[3].type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		typeCounts[3].descriptorCount = 6400;

		typeCounts[4].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		typeCounts[4].descriptorCount = 6400;

		// Create the global descriptor pool
		// All descriptors used in this example are allocated from this pool
		VkDescriptorPoolCreateInfo descriptorPoolInfo = {};
		descriptorPoolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
		descriptorPoolInfo.pNext = nullptr;
		descriptorPoolInfo.poolSizeCount = (uint32_t)typeCounts.size();
		descriptorPoolInfo.pPoolSizes = typeCounts.data();
		// The command buffer pool should not have the VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT flag,
		// because the pool gets reset in block with every command buffer Begin()

		// Set the max. number of sets that can be requested
		// Requesting descriptors beyond maxSets will result in an error
		// Affects amount of CPU memory Vulkan Fast Paths, Timothy Lottes
		descriptorPoolInfo.maxSets = 10000; // TODO as part of constructor with sensible defaults

		VkResult result = VK_SUCCESS;

		result = vkCreateDescriptorPool(vkDevice, &descriptorPoolInfo, nullptr, &m_vkDescriptorPool);
		CrAssert(result == VK_SUCCESS);

		VkCommandBufferAllocateInfo commandBufferAllocateInfo = {};
		commandBufferAllocateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
		commandBufferAllocateInfo.commandPool = vulkanRenderDevice->GetVkGraphicsCommandPool();
		commandBufferAllocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		commandBufferAllocateInfo.commandBufferCount = 1;

		result = vkAllocateCommandBuffers(vkDevice, &commandBufferAllocateInfo, &m_vkCommandBuffer);
		CrAssert(result == VK_SUCCESS);

		vulkanRenderDevice->SetVkObjectName((uint64_t)m_vkCommandBuffer, VK_OBJECT_TYPE_COMMAND_BUFFER, descriptor.name.c_str());
	}

	CommandBufferVulkan::~CommandBufferVulkan()
	{
		crgfx::DeviceVulkan* vulkanRenderDevice = static_cast<crgfx::DeviceVulkan*>(m_renderDevice);

		vkDestroyDescriptorPool(vulkanRenderDevice->GetVkDevice(), m_vkDescriptorPool, nullptr);

		vkFreeCommandBuffers(vulkanRenderDevice->GetVkDevice(), vulkanRenderDevice->GetVkGraphicsCommandPool(), 1, &m_vkCommandBuffer);
	}

	// TODO This should become CreateShaderResourceTable and should be cached, reused, etc
	// The ShaderResourceTable is a collection of resources that can be instantly bound to
	// a shader without any checks or validation of any sort. This needs to be thought out
	// properly because if these tables persist across frames, they should have the same
	// lifetime as the resources they contain
	void CommandBufferVulkan::UpdateResourceTableVulkan
	(const crgfx::ShaderBindingLayout& bindingLayout, VkPipelineBindPoint vkPipelineBindPoint, VkDescriptorSetLayout vkDescriptorSetLayout, VkPipelineLayout vkPipelineLayout)
	{
		crgfx::DeviceVulkan* vulkanRenderDevice = static_cast<crgfx::DeviceVulkan*>(m_renderDevice);

		// 1. Allocate an available descriptor set for this drawcall and update it
		VkDescriptorSetAllocateInfo descriptorSetAllocInfo;
		descriptorSetAllocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		descriptorSetAllocInfo.pNext = nullptr;
		descriptorSetAllocInfo.descriptorPool = m_vkDescriptorPool;
		descriptorSetAllocInfo.descriptorSetCount = 1;
		descriptorSetAllocInfo.pSetLayouts = &vkDescriptorSetLayout;

		VkDescriptorSet descriptorSet;
		VkResult result = vkAllocateDescriptorSets(vulkanRenderDevice->GetVkDevice(), &descriptorSetAllocInfo, &descriptorSet);
		CrAssert(result == VK_SUCCESS);

		// 2. Get current resources and update the descriptor set
		crstl::array<VkDescriptorBufferInfo, 64> bufferInfos;
		crstl::array<VkDescriptorImageInfo, 64>  imageInfos;
		crstl::array<VkBufferView, 64>           bufferViews;
		crstl::array<VkWriteDescriptorSet, 64>   writeDescriptorSets;
		crstl::array<uint32_t, 64>               dynamicOffsets;

		uint32_t descriptorCount = 0;    // Total number of descriptors
		uint32_t bufferCount = 0;        // Total number of buffers (constant + storage)
		uint32_t dynamicOffsetCount = 0; // Total number of dynamic offsets
		uint32_t imageCount = 0;         // Total number of images
		uint32_t texelBufferCount = 0;   // Total number of texel buffers

		bindingLayout.ForEachConstantBuffer([&](crgfx::ShaderStage::T, ConstantBuffers::T id, bindpoint_t bindPoint)
		{
			const ConstantBufferBinding& binding = m_currentState.m_constantBuffers[id];
			const HardwareGPUBufferVulkan* vulkanGPUBuffer = static_cast<const HardwareGPUBufferVulkan*>(binding.buffer);

			// There are two ways to set buffers in Vulkan, a descriptor offset and a dynamic offset. Both are equivalent
			// in terms of functionality
			// TODO There is a limit to the offset 
			VkDescriptorBufferInfo& bufferInfo = bufferInfos[bufferCount];
			bufferInfo.buffer = vulkanGPUBuffer->GetVkBuffer();
			bufferInfo.offset = 0; // Buffer type is DYNAMIC so offset = 0 (this offset is actually taken into account so would be baseAddress + offset + dynamicOffset)
			bufferInfo.range = (VkDeviceSize)binding.sizeBytes;

			dynamicOffsets[dynamicOffsetCount] = binding.offsetBytes;
			dynamicOffsetCount++;

			writeDescriptorSets[descriptorCount] = crvk::CreateVkWriteDescriptorSet(descriptorSet, bindPoint, 0, 1,
				VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, nullptr, &bufferInfo, nullptr);

			descriptorCount++;
			bufferCount++;
		});

		bindingLayout.ForEachSampler([&](crgfx::ShaderStage::T, Samplers::T id, bindpoint_t bindPoint)
		{
			const crgfx::SamplerVulkan* vulkanSampler = static_cast<const crgfx::SamplerVulkan*>(m_currentState.m_samplers[id]);

			VkDescriptorImageInfo& imageInfo = imageInfos[imageCount];
			imageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
			imageInfo.sampler = vulkanSampler->GetVkSampler();

			writeDescriptorSets[descriptorCount] = crvk::CreateVkWriteDescriptorSet(descriptorSet, bindPoint, 0, 1,
				VK_DESCRIPTOR_TYPE_SAMPLER, &imageInfo, nullptr, nullptr);

			descriptorCount++;
			imageCount++;
		});

		bindingLayout.ForEachTexture([&](crgfx::ShaderStage::T, Textures::T id, bindpoint_t bindPoint)
		{
			const TextureBinding& textureBinding = m_currentState.m_textures[id];
			const crgfx::TextureVulkan* vulkanTexture = static_cast<const crgfx::TextureVulkan*>(textureBinding.texture);

			VkDescriptorImageInfo& imageInfo = imageInfos[imageCount];

			if (textureBinding.view == crgfx::TextureView())
			{
				imageInfo.imageView = vulkanTexture->GetVkImageViewShaderAllMipsAllSlices();
			}
			else if (textureBinding.view == crgfx::TextureView(crgfx::TexturePlane::Stencil))
			{
				imageInfo.imageView = vulkanTexture->GetVkImageViewStencil();
			}
			else
			{
				imageInfo.imageView = vulkanTexture->GetCustomVkImageView(textureBinding.view);
			}

			CrAssertMsg(imageInfo.imageView != VK_NULL_HANDLE, "Invalid image view");

			// TODO Handle when image is bound to depth stencil and also as shader input
			imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			imageInfo.sampler = nullptr;

			writeDescriptorSets[descriptorCount] = crvk::CreateVkWriteDescriptorSet(descriptorSet, bindPoint, 0, 1,
				VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &imageInfo, nullptr, nullptr);

			descriptorCount++;
			imageCount++;
		});

		bindingLayout.ForEachRWTexture([&](crgfx::ShaderStage::T, RWTextures::T id, bindpoint_t bindPoint)
		{
			const RWTextureBinding& binding = m_currentState.m_rwTextures[id];
			const crgfx::TextureVulkan* vulkanTexture = static_cast<const crgfx::TextureVulkan*>(binding.texture);

			VkDescriptorImageInfo& imageInfo = imageInfos[imageCount];
			imageInfo.imageView = vulkanTexture->GetVkImageViewSingleMipAllSlices(binding.mip);
			imageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
			imageInfo.sampler = nullptr;

			writeDescriptorSets[descriptorCount] = crvk::CreateVkWriteDescriptorSet(descriptorSet, bindPoint, 0, 1,
				VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &imageInfo, nullptr, nullptr);

			descriptorCount++;
			imageCount++;
		});

		bindingLayout.ForEachStorageBuffer([&](crgfx::ShaderStage::T, StorageBuffers::T id, bindpoint_t bindPoint)
		{
			const StorageBufferBinding& binding = m_currentState.m_storageBuffers[id];
			const HardwareGPUBufferVulkan* vulkanGPUBuffer = static_cast<const HardwareGPUBufferVulkan*>(binding.buffer);

			VkDescriptorBufferInfo& bufferInfo = bufferInfos[bufferCount];
			bufferInfo.buffer = vulkanGPUBuffer->GetVkBuffer();
			bufferInfo.offset = binding.offsetBytes;
			bufferInfo.range = (VkDeviceSize)binding.sizeBytes;

			writeDescriptorSets[descriptorCount] = crvk::CreateVkWriteDescriptorSet(descriptorSet, bindPoint, 0, 1,
				VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bufferInfo, nullptr);

			descriptorCount++;
			bufferCount++;
		});

		bindingLayout.ForEachRWStorageBuffer([&](crgfx::ShaderStage::T, RWStorageBuffers::T id, bindpoint_t bindPoint)
		{
			const StorageBufferBinding& binding = m_currentState.m_rwStorageBuffers[id];
			const HardwareGPUBufferVulkan* vulkanGPUBuffer = static_cast<const HardwareGPUBufferVulkan*>(binding.buffer);

			VkDescriptorBufferInfo& bufferInfo = bufferInfos[bufferCount];
			bufferInfo.buffer = vulkanGPUBuffer->GetVkBuffer();
			bufferInfo.offset = binding.offsetBytes;
			bufferInfo.range = (VkDeviceSize)binding.sizeBytes;

			writeDescriptorSets[descriptorCount] = crvk::CreateVkWriteDescriptorSet
			(descriptorSet, bindPoint, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bufferInfo, nullptr);

			descriptorCount++;
			bufferCount++;
		});

		bindingLayout.ForEachRWTypedBuffer([&](crgfx::ShaderStage::T, RWTypedBuffers::T id, bindpoint_t bindPoint)
		{
			const HardwareGPUBufferVulkan* vulkanGPUBuffer = static_cast<const HardwareGPUBufferVulkan*>(m_currentState.m_rwTypedBuffers[id].buffer);

			bufferViews[texelBufferCount] = vulkanGPUBuffer->GetVkBufferView();

			writeDescriptorSets[descriptorCount] = crvk::CreateVkWriteDescriptorSet(descriptorSet, bindPoint, 0, 1,
				VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, nullptr, nullptr, &bufferViews[texelBufferCount]);

			descriptorCount++;
			texelBufferCount++;
		});

		CrAssert(descriptorCount < writeDescriptorSets.size());

		vkUpdateDescriptorSets(vulkanRenderDevice->GetVkDevice(), descriptorCount, writeDescriptorSets.data(), 0, nullptr);

		// Bind descriptor sets describing shader binding points
		// TODO We need an abstraction of a resource table, so that we can build it somewhere else, and simply bind it when we need to
		vkCmdBindDescriptorSets(m_vkCommandBuffer, vkPipelineBindPoint, vkPipelineLayout, 0, 1, &descriptorSet, dynamicOffsetCount, dynamicOffsets.data());
	}

	void CommandBufferVulkan::ResetGPUQueriesPS(const IGPUQueryPool* queryPool, uint32_t start, uint32_t count)
	{
		const GPUQueryPoolVulkan* vulkanQueryPool = static_cast<const GPUQueryPoolVulkan*>(queryPool);
		vkCmdResetQueryPool(m_vkCommandBuffer, vulkanQueryPool->GetVkQueryPool(), start, count);
	}

	void CommandBufferVulkan::ResolveGPUQueriesPS(const IGPUQueryPool* queryPool, uint32_t start, uint32_t count)
	{
		const GPUQueryPoolVulkan* vulkanQueryPool = static_cast<const GPUQueryPoolVulkan*>(queryPool);
		const HardwareGPUBufferVulkan* vulkanGPUBuffer = static_cast<const HardwareGPUBufferVulkan*>(vulkanQueryPool->GetResultsBuffer());

		// The wait flag here doesn't wait on the CPU, rather the GPU will ensure query results are all ready before resolving. In practice this means
		// it won't try to reorder the copy on the GPU to a point before the query was actually finished
		vkCmdCopyQueryPoolResults(m_vkCommandBuffer, vulkanQueryPool->GetVkQueryPool(), start, count, vulkanGPUBuffer->GetVkBuffer(), 0, vulkanQueryPool->GetQuerySize(), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
	}

	void CommandBufferVulkan::FlushGraphicsMeshCommonRenderState()
	{
		if (m_currentState.m_scissorDirty)
		{
			const crgfx::Rectangle& scissor = m_currentState.m_scissor;
			VkRect2D vkRect2D = { { (int32_t)scissor.x, (int32_t)scissor.y },{ scissor.width, scissor.height } };
			vkCmdSetScissor(m_vkCommandBuffer, 0, 1, &vkRect2D);
			m_currentState.m_scissorDirty = false;
		}

		if (m_currentState.m_viewportDirty)
		{
			const crgfx::Viewport& viewport = m_currentState.m_viewport;

			// TODO Be able to set multiple viewports
			VkViewport vkViewport =
			{
				viewport.x,
				viewport.y + viewport.height,
				viewport.width,
				-viewport.height, // Requires VK_KHR_maintenance1. For easier compatibility with D3D
				viewport.minDepth,
				viewport.maxDepth
			};

			vkCmdSetViewport(m_vkCommandBuffer, 0, 1, &vkViewport);

			m_currentState.m_viewportDirty = false;
		}

		if (m_currentState.m_stencilRefDirty)
		{
			vkCmdSetStencilReference(m_vkCommandBuffer, VK_STENCIL_FACE_FRONT_AND_BACK, m_currentState.m_stencilRef);
			m_currentState.m_stencilRefDirty = false;
		}
	}

	void CommandBufferVulkan::FlushGraphicsRenderStatePS()
	{
		const GraphicsPipelineVulkan* vulkanGraphicsPipeline = static_cast<const GraphicsPipelineVulkan*>(m_currentState.m_graphicsPipeline);

		if (m_currentState.m_indexBufferDirty)
		{
			const HardwareGPUBufferVulkan* vulkanGPUBuffer = static_cast<const HardwareGPUBufferVulkan*>(m_currentState.m_indexBuffer);
			VkIndexType indexType = crvk::GetVkIndexType(m_currentState.m_indexBufferFormat);
			vkCmdBindIndexBuffer(m_vkCommandBuffer, vulkanGPUBuffer->GetVkBuffer(), m_currentState.m_indexBufferOffset, indexType);
			m_currentState.m_indexBufferDirty = false;
		}

		if (m_currentState.m_vertexBufferDirty)
		{
			if (vulkanGraphicsPipeline->GetVertexStreamCount() > 0)
			{
				VkDeviceSize vkOffsets[crgfx::MaxVertexStreams];
				VkBuffer vkBuffers[crgfx::MaxVertexStreams];

				uint32_t usedVertexStreamCount = vulkanGraphicsPipeline->GetVertexStreamCount();

				for (uint32_t streamId = 0; streamId < usedVertexStreamCount; ++streamId)
				{
					const VertexBufferBinding& binding = m_currentState.m_vertexBuffers[streamId];
					vkOffsets[streamId] = binding.offset;
					vkBuffers[streamId] = static_cast<const HardwareGPUBufferVulkan*>(binding.vertexBuffer)->GetVkBuffer();
				}

				// Assume we always start at binding 0
				vkCmdBindVertexBuffers(m_vkCommandBuffer, 0, usedVertexStreamCount, vkBuffers, vkOffsets);
			}

			m_currentState.m_vertexBufferDirty = false;
		}

		FlushGraphicsMeshCommonRenderState();

		if (m_currentState.m_graphicsPipelineDirty)
		{
			// In Vulkan we specify the type of pipeline. In DX12 for instance they are separate objects
			vkCmdBindPipeline(m_vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vulkanGraphicsPipeline->GetVkPipeline());
			m_currentState.m_graphicsPipelineDirty = false;
		}

		UpdateResourceTableVulkan(vulkanGraphicsPipeline->GetBindingLayout(), VK_PIPELINE_BIND_POINT_GRAPHICS, vulkanGraphicsPipeline->GetVkDescriptorSetLayout(), vulkanGraphicsPipeline->GetVkPipelineLayout());
	}

	void CommandBufferVulkan::FlushComputeRenderStatePS()
	{
		const ComputePipelineVulkan* vulkanComputePipeline = static_cast<const ComputePipelineVulkan*>(m_currentState.m_computePipeline);

		if (m_currentState.m_computePipelineDirty)
		{
			// In Vulkan we specify the type of pipeline. In D3D12 for instance they are separate objects
			vkCmdBindPipeline(m_vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, vulkanComputePipeline->GetVkPipeline());
			m_currentState.m_computePipelineDirty = false;
		}

		UpdateResourceTableVulkan(vulkanComputePipeline->GetBindingLayout(), VK_PIPELINE_BIND_POINT_COMPUTE, vulkanComputePipeline->GetVkDescriptorSetLayout(), vulkanComputePipeline->GetVkPipelineLayout());
	}

	void CommandBufferVulkan::FlushMeshRenderStatePS()
	{
		const MeshPipelineVulkan* vulkanMeshPipeline = static_cast<const MeshPipelineVulkan*>(m_currentState.m_meshPipeline);
		
		FlushGraphicsMeshCommonRenderState();

		if (m_currentState.m_meshPipelineDirty)
		{
			// In Vulkan we specify the type of pipeline. In DX12 for instance they are separate objects
			vkCmdBindPipeline(m_vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vulkanMeshPipeline->GetVkPipeline());
			m_currentState.m_meshPipelineDirty = false;
		}
		
		UpdateResourceTableVulkan(vulkanMeshPipeline->GetBindingLayout(), VK_PIPELINE_BIND_POINT_GRAPHICS, vulkanMeshPipeline->GetVkDescriptorSetLayout(), vulkanMeshPipeline->GetVkPipelineLayout());
	}

	void PopulateVkBufferBarrier(VkBufferMemoryBarrier& bufferMemoryBarrier,
		const RenderPassBufferDescriptor& bufferDescriptor, crgfx::BufferState::T sourceState, crgfx::BufferState::T destinationState)
	{
		const HardwareGPUBufferVulkan* vulkanGPUBuffer = static_cast<const HardwareGPUBufferVulkan*>(bufferDescriptor.hardwareBuffer);

		bufferMemoryBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
		bufferMemoryBarrier.pNext = nullptr;

		bufferMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		bufferMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

		bufferMemoryBarrier.srcAccessMask = HardwareGPUBufferVulkan::GetVkBufferStateInfo(sourceState).accessMask;
		bufferMemoryBarrier.dstAccessMask = HardwareGPUBufferVulkan::GetVkBufferStateInfo(destinationState).accessMask;

		bufferMemoryBarrier.buffer = vulkanGPUBuffer->GetVkBuffer();
		bufferMemoryBarrier.offset = bufferDescriptor.offset;
		bufferMemoryBarrier.size = bufferDescriptor.numElements * bufferDescriptor.stride;
	}

	void PopulateVkImageBarrier(VkImageMemoryBarrier& imageMemoryBarrier, const crgfx::ITexture* texture,
		uint32_t mipmapStart, uint32_t mipmapCount, uint32_t sliceStart, uint32_t sliceCount,
		crgfx::TextureLayout::T sourceLayout, crgfx::TextureLayout::T destinationLayout)
	{
		const crgfx::TextureVulkan* vulkanTexture = static_cast<const crgfx::TextureVulkan*>(texture);

		imageMemoryBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		imageMemoryBarrier.pNext = nullptr;

		imageMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		imageMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

		const crvk::VkImageTransitionInfo& resourceStateInfoSource = crvk::GetVkImageStateInfo(texture->GetFormat(), sourceLayout);
		const crvk::VkImageTransitionInfo& resourceStateInfoDestination = crvk::GetVkImageStateInfo(texture->GetFormat(), destinationLayout);

		imageMemoryBarrier.oldLayout = resourceStateInfoSource.imageLayout;
		imageMemoryBarrier.newLayout = resourceStateInfoDestination.imageLayout;
		imageMemoryBarrier.image = vulkanTexture->GetVkImage();
		imageMemoryBarrier.subresourceRange.aspectMask = crvk::GetVkImageAspectFlags(texture->GetFormat());
		imageMemoryBarrier.subresourceRange.baseMipLevel = mipmapStart;
		imageMemoryBarrier.subresourceRange.levelCount = min(mipmapCount, texture->GetMipmapCount());
		imageMemoryBarrier.subresourceRange.baseArrayLayer = sliceStart;
		imageMemoryBarrier.subresourceRange.layerCount = min(sliceCount, texture->GetSliceCount());
		imageMemoryBarrier.srcAccessMask = resourceStateInfoSource.accessMask;
		imageMemoryBarrier.dstAccessMask = resourceStateInfoDestination.accessMask;
	}

	void CommandBufferVulkan::BeginRenderPassPS(const crgfx::RenderPassDescriptor& renderPassDescriptor)
	{
		// Always process buffers and textures
		GatherImageAndBufferBarriers(renderPassDescriptor.beginBuffers, renderPassDescriptor.beginTextures);

		if (renderPassDescriptor.type == crgfx::RenderPassType::Graphics)
		{
			uint32_t numColorAttachments = (uint32_t)renderPassDescriptor.color.size();

			crstl::fixed_vector<VkRenderingAttachmentInfo, crgfx::MaxRenderTargets> vkColorAttachments;
			VkRenderingAttachmentInfo vkDepthAttachment = {};
			VkRenderingAttachmentInfo vkStencilAttachment = {};

			VkRenderingInfo vkRenderingInfo = {};
			vkRenderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO_KHR;
			vkRenderingInfo.layerCount = 1; // TODO Number of layers (e.g. for array textures)

			uint32_t renderWidth = 16384;
			uint32_t renderHeight = 16384;

			if (numColorAttachments > 0)
			{
				for (size_t i = 0; i < numColorAttachments; ++i)
				{
					const RenderTargetDescriptor& colorAttachment = renderPassDescriptor.color[i];
					const crgfx::TextureVulkan* vulkanTexture = static_cast<const crgfx::TextureVulkan*>(colorAttachment.texture);

					VkRenderingAttachmentInfo& colorAttachmentInfo = vkColorAttachments.push_back();
					colorAttachmentInfo.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR;
					colorAttachmentInfo.imageView = vulkanTexture->GetVkImageViewSingleMipSlice(colorAttachment.mipmap, colorAttachment.slice);
					colorAttachmentInfo.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
					colorAttachmentInfo.loadOp = crvk::GetVkAttachmentLoadOp(colorAttachment.loadOp);
					colorAttachmentInfo.storeOp = crvk::GetVkAttachmentStoreOp(colorAttachment.storeOp);

					if (colorAttachment.initialState.layout != colorAttachment.usageState.layout)
					{
						QueueVkImageBarrier(colorAttachment.texture, colorAttachment.mipmap, 1, colorAttachment.slice, 1, colorAttachment.initialState, colorAttachment.usageState);
					}

					hlslpp::store(colorAttachmentInfo.clearValue.color.float32, colorAttachment.clearColor);

					renderWidth = vulkanTexture->GetWidth();
					renderHeight = vulkanTexture->GetHeight();
				}

				vkRenderingInfo.colorAttachmentCount = (uint32_t)vkColorAttachments.size();
				vkRenderingInfo.pColorAttachments = vkColorAttachments.data();
			}

			if (renderPassDescriptor.depth.texture)
			{
				const RenderTargetDescriptor& depthAttachment = renderPassDescriptor.depth;
				const crgfx::TextureVulkan* vulkanTexture = static_cast<const crgfx::TextureVulkan*>(depthAttachment.texture);

				vkDepthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR;
				vkDepthAttachment.imageView = vulkanTexture->GetVkImageViewSingleMipSlice(depthAttachment.mipmap, depthAttachment.slice);
				vkDepthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
				vkDepthAttachment.loadOp = crvk::GetVkAttachmentLoadOp(depthAttachment.loadOp);
				vkDepthAttachment.storeOp = crvk::GetVkAttachmentStoreOp(depthAttachment.storeOp);
				vkDepthAttachment.clearValue.depthStencil.depth = depthAttachment.depthClearValue;

				vkRenderingInfo.pDepthAttachment = &vkDepthAttachment;

				renderWidth = vulkanTexture->GetWidth();
				renderHeight = vulkanTexture->GetHeight();

				if (depthAttachment.initialState.layout != depthAttachment.usageState.layout)
				{
					QueueVkImageBarrier(depthAttachment.texture, depthAttachment.mipmap, 1, depthAttachment.slice, 1, depthAttachment.initialState, depthAttachment.usageState);
				}

				if (crgfx::IsDepthStencilFormat(renderPassDescriptor.depth.texture->GetFormat()))
				{
					vkStencilAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR;
					vkStencilAttachment.imageView = vulkanTexture->GetVkImageViewSingleMipSlice(depthAttachment.mipmap, depthAttachment.slice);
					vkStencilAttachment.imageLayout = VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL;
					vkStencilAttachment.loadOp = crvk::GetVkAttachmentLoadOp(depthAttachment.stencilLoadOp);
					vkStencilAttachment.storeOp = crvk::GetVkAttachmentStoreOp(depthAttachment.stencilStoreOp);
					vkStencilAttachment.clearValue.depthStencil.stencil = depthAttachment.stencilClearValue;

					vkRenderingInfo.pStencilAttachment = &vkStencilAttachment;
				}
			}

			FlushImageAndBufferBarriers();

			vkRenderingInfo.renderArea = { { 0, 0 }, { renderWidth, renderHeight } };

			vkCmdBeginRendering(m_vkCommandBuffer, &vkRenderingInfo);
		}
		else
		{
			FlushImageAndBufferBarriers();
		}
	}

	void CommandBufferVulkan::EndRenderPassPS()
	{
		if (m_currentState.m_currentRenderPass.type == crgfx::RenderPassType::Graphics)
		{
			uint32_t numColorAttachments = (uint32_t)m_currentState.m_currentRenderPass.color.size();

			for (uint32_t i = 0; i < numColorAttachments; ++i)
			{
				const RenderTargetDescriptor& colorAttachment = m_currentState.m_currentRenderPass.color[i];

				if (colorAttachment.usageState.layout != colorAttachment.finalState.layout)
				{
					QueueVkImageBarrier(colorAttachment.texture, colorAttachment.mipmap, 1, colorAttachment.slice, 1, colorAttachment.usageState, colorAttachment.finalState);
				}
			}

			if (m_currentState.m_currentRenderPass.depth.texture)
			{
				const RenderTargetDescriptor& depthAttachment = m_currentState.m_currentRenderPass.depth;

				if (depthAttachment.usageState.layout != depthAttachment.finalState.layout)
				{
					QueueVkImageBarrier(depthAttachment.texture, depthAttachment.mipmap, 1, depthAttachment.slice, 1, depthAttachment.usageState, depthAttachment.finalState);
				}
			}

			vkCmdEndRendering(m_vkCommandBuffer);
		}

		GatherImageAndBufferBarriers(m_currentState.m_currentRenderPass.endBuffers, m_currentState.m_currentRenderPass.endTextures);

		FlushImageAndBufferBarriers();
	}

	// Create the image and buffer barriers for the buffer and texture transitions specified in the arrays
	// They're all calculated and batched together for efficiency
	void CommandBufferVulkan::GatherImageAndBufferBarriers(const crgfx::RenderPassDescriptor::BufferTransitionVector& buffers, const RenderPassDescriptor::TextureTransitionVector& textures)
	{
		for (const RenderPassBufferDescriptor& bufferDescriptor : buffers)
		{
			VkBufferMemoryBarrier& bufferMemoryBarrier = m_bufferMemoryBarriers.push_back();
			PopulateVkBufferBarrier(bufferMemoryBarrier, bufferDescriptor, bufferDescriptor.sourceState, bufferDescriptor.destinationState);
			m_srcStageMask |= HardwareGPUBufferVulkan::GetVkPipelineStageFlags(bufferDescriptor.sourceState, bufferDescriptor.sourceShaderStages);
			m_destStageMask |= HardwareGPUBufferVulkan::GetVkPipelineStageFlags(bufferDescriptor.destinationState, bufferDescriptor.destinationShaderStages);
		}

		for (const RenderPassTextureDescriptor& textureDescriptor : textures)
		{
			QueueVkImageBarrier(textureDescriptor.texture, textureDescriptor.mipmapStart, textureDescriptor.mipmapCount,
				textureDescriptor.sliceStart, textureDescriptor.sliceCount, textureDescriptor.sourceState, textureDescriptor.destinationState);
		}
	}

	void CommandBufferVulkan::QueueVkImageBarrier(const crgfx::ITexture* texture, uint32_t mipmapStart, uint32_t mipmapCount, uint32_t sliceStart, uint32_t sliceCount,
		const crgfx::TextureState& sourceState, const crgfx::TextureState& destinationState)
	{
		VkImageMemoryBarrier& imageMemoryBarrier = m_imageMemoryBarriers.push_back();
		PopulateVkImageBarrier(imageMemoryBarrier, texture, mipmapStart, mipmapCount, sliceStart, sliceCount, sourceState.layout, destinationState.layout);
		m_srcStageMask |= crvk::GetVkPipelineStageFlags(sourceState);
		m_destStageMask |= crvk::GetVkPipelineStageFlags(destinationState);
	}

	void CommandBufferVulkan::FlushImageAndBufferBarriers()
	{
		if (!m_imageMemoryBarriers.empty() || !m_bufferMemoryBarriers.empty())
		{
			VkDependencyFlags dependencyFlags = 0;
			uint32_t memoryBarrierCount = 0;
			const VkMemoryBarrier* memoryBarriers = nullptr;

			// VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT specifies no stage of execution when specified in the first scope
			// VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT specifies no stage of execution when specified in the second scope
			VkPipelineStageFlags srcStageMask = m_srcStageMask != 0 ? m_srcStageMask : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
			VkPipelineStageFlags destStageMask = m_destStageMask != 0 ? m_destStageMask : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;

			vkCmdPipelineBarrier
			(
				m_vkCommandBuffer,
				srcStageMask,
				destStageMask,
				dependencyFlags,
				memoryBarrierCount,
				memoryBarriers,
				(uint32_t)m_bufferMemoryBarriers.size(),
				m_bufferMemoryBarriers.data(),
				(uint32_t)m_imageMemoryBarriers.size(),
				m_imageMemoryBarriers.data()
			);

			// Reset state
			m_srcStageMask = VK_PIPELINE_STAGE_NONE;
			m_destStageMask = VK_PIPELINE_STAGE_NONE;
			m_imageMemoryBarriers.clear();
			m_bufferMemoryBarriers.clear();
		}
	}

	void CommandBufferVulkan::BeginPS()
	{
		CrAssertMsg(m_vkCommandBuffer != nullptr, "Called Begin() on a null command buffer");

		VkDevice vkDevice = static_cast<crgfx::DeviceVulkan*>(m_renderDevice)->GetVkDevice();

		// Reset the descriptor pool on a Begin(). The same command buffer can never be used more than once per frame, so resetting here makes sense. All resources are sent
		// back to the descriptor pool. Beware that the validation layer has a memory leak: https://github.com/KhronosGroup/Vulkan-ValidationLayers/issues/236
		vkResetDescriptorPool(vkDevice, m_vkDescriptorPool, 0);

		VkCommandBufferBeginInfo commandBufferInfo;
		commandBufferInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
		commandBufferInfo.pNext = nullptr;
		commandBufferInfo.flags = 0;
		commandBufferInfo.pInheritanceInfo = nullptr;

		VkResult result = vkBeginCommandBuffer(m_vkCommandBuffer, &commandBufferInfo);
		CrAssert(result == VK_SUCCESS);
	}

	void CommandBufferVulkan::ClearRenderTargetPS(const crgfx::ITexture* renderTarget, const float4& color, uint32_t mip, uint32_t slice, uint32_t mipCount, uint32_t sliceCount)
	{
		VkClearColorValue clearColor;
		store(clearColor.float32, color);

		VkImageSubresourceRange imageSubResourceRange = {};
		imageSubResourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		imageSubResourceRange.baseMipLevel = mip;
		imageSubResourceRange.levelCount = mipCount;

		imageSubResourceRange.baseArrayLayer = slice;
		imageSubResourceRange.layerCount = sliceCount;

		// TODO Image layout needs to be correct
		vkCmdClearColorImage(m_vkCommandBuffer, static_cast<const crgfx::TextureVulkan*>(renderTarget)->GetVkImage(), VK_IMAGE_LAYOUT_GENERAL, &clearColor, 1, &imageSubResourceRange);
	}

	void CommandBufferVulkan::DrawIndirectPS(const IHardwareGPUBuffer* indirectBuffer, uint32_t offset, uint32_t count)
	{
		VkBuffer vkIndirectBuffer = static_cast<const HardwareGPUBufferVulkan*>(indirectBuffer)->GetVkBuffer();
		vkCmdDrawIndirect(m_vkCommandBuffer, vkIndirectBuffer, offset, count, sizeof(VkDrawIndirectCommand));
	}

	void CommandBufferVulkan::DrawIndexedIndirectPS(const IHardwareGPUBuffer* indirectBuffer, uint32_t offset, uint32_t count)
	{
		VkBuffer vkIndirectBuffer = static_cast<const HardwareGPUBufferVulkan*>(indirectBuffer)->GetVkBuffer();
		vkCmdDrawIndexedIndirect(m_vkCommandBuffer, vkIndirectBuffer, offset, count, sizeof(VkDrawIndexedIndirectCommand));
	}

	void CommandBufferVulkan::DispatchIndirectPS(const IHardwareGPUBuffer* indirectBuffer, uint32_t offset)
	{
		VkBuffer vkIndirectBuffer = static_cast<const HardwareGPUBufferVulkan*>(indirectBuffer)->GetVkBuffer();
		vkCmdDispatchIndirect(m_vkCommandBuffer, vkIndirectBuffer, offset);
	}

	void CommandBufferVulkan::DispatchMeshPS(uint32_t threadGroupCountX, uint32_t threadGroupCountY, uint32_t threadGroupCountZ)
	{
		vkCmdDrawMeshTasks(m_vkCommandBuffer, threadGroupCountX, threadGroupCountY, threadGroupCountZ);
	}

	void CommandBufferVulkan::EndPS()
	{
		CrAssertMsg(m_vkCommandBuffer != nullptr, "Called End() on a null command buffer");

		VkResult result = vkEndCommandBuffer(m_vkCommandBuffer);
		CrAssert(result == VK_SUCCESS);
	}
};