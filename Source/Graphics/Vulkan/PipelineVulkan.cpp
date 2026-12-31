#include "Graphics/CrRendering_pch.h"
#include "PipelineVulkan.h"
#include "DeviceVulkan.h"

#include "Graphics/IShader.inl"

// We need it to set the PDB path for Renderdoc
#include "renderdoc_app.h"

namespace crgfx
{
	GraphicsPipelineVulkan::GraphicsPipelineVulkan(DeviceVulkan* vulkanRenderDevice, const GraphicsPipelineDescriptor& pipelineDescriptor, const GraphicsShaderBytecode& graphicsShaderBytecode, const VertexDescriptor& vertexDescriptor)
		: IGraphicsPipeline(vulkanRenderDevice, pipelineDescriptor, vertexDescriptor)
	{
		Initialize(vulkanRenderDevice, pipelineDescriptor, graphicsShaderBytecode, vertexDescriptor);
	}

	static void SetVulkanPDBPath(VkDevice vkDevice, VkShaderModule vkShaderModule, const CrShaderReflectionHeader& reflectionHeader)
	{
		if (vkSetDebugUtilsObjectTag)
		{
			VkDebugUtilsObjectTagInfoEXT tagInfo = {};
			tagInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_TAG_INFO_EXT;
			tagInfo.objectType = VK_OBJECT_TYPE_SHADER_MODULE;
			tagInfo.objectHandle = (uint64_t)vkShaderModule;
			tagInfo.tagName = RENDERDOC_ShaderDebugMagicValue_truncated;

			crstl::string tagName = crstl::string(reflectionHeader.bytecodeHash) + ".pdb";

			tagInfo.pTag = tagName.c_str();
			tagInfo.tagSize = tagName.length();

			vkSetDebugUtilsObjectTag(vkDevice, &tagInfo);
		}
	}

	static void CreateVkDescriptorSetLayout(VkDevice vkDevice, VkDescriptorSetLayoutBinding* layoutBindings, uint32_t layoutBindingCount, VkDescriptorSetLayout* vkDescriptorSetLayout)
	{
		VkDescriptorSetLayoutCreateInfo descriptorLayout;
		descriptorLayout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		descriptorLayout.pNext = nullptr;
		descriptorLayout.flags = 0;
		descriptorLayout.bindingCount = layoutBindingCount;
		descriptorLayout.pBindings = layoutBindings;

		VkResult vkResult = vkCreateDescriptorSetLayout(vkDevice, &descriptorLayout, nullptr, vkDescriptorSetLayout);
		CrAssert(vkResult == VK_SUCCESS);
	}

	void GraphicsPipelineVulkan::Initialize(crgfx::DeviceVulkan* vulkanRenderDevice, const GraphicsPipelineDescriptor& pipelineDescriptor, const crgfx::GraphicsShaderBytecode& graphicsShaderBytecode, const VertexDescriptor& vertexDescriptor)
	{
		VkDevice vkDevice = vulkanRenderDevice->GetVkDevice();

		// Create vkShaderModules
		crstl::fixed_vector<VkShaderModule, crgfx::ShaderStage::GraphicsStageCount> vkShaderModules;
		crstl::fixed_vector<crgfx::ShaderStage::T, crgfx::ShaderStage::GraphicsStageCount> shaderStages;
		crstl::fixed_vector<const char*, crgfx::ShaderStage::GraphicsStageCount> entryPointNames;
		{
			crstl::vector<VkDescriptorSetLayoutBinding> layoutBindings;
			
			ShaderBindingLayoutResources resources;

			// Create the shader modules and parse reflection information
			for (const ShaderBytecodeHandle& shaderBytecode : graphicsShaderBytecode.GetBytecodes())
			{
				// Modify the reflection and the bytecode itself. We need to do this to get consecutive
				// binding points once different shader stages are brought together
				const CrShaderReflectionHeader& reflectionHeader = shaderBytecode->GetReflection();

				// Copy bytecode too. The bytecode gets discarded later as the shader module takes ownership
				const crstl::span<uint8_t>& bytecode = shaderBytecode->GetBytecode();

				// Create shader modules from the modified bytecode
				VkShaderModuleCreateInfo moduleCreateInfo;
				moduleCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
				moduleCreateInfo.pNext = nullptr;
				moduleCreateInfo.codeSize = bytecode.size();
				moduleCreateInfo.pCode = (uint32_t*)bytecode.data();
				moduleCreateInfo.flags = 0;

				VkShaderModule vkShaderModule;
				VkResult vkResult = vkCreateShaderModule(vkDevice, &moduleCreateInfo, nullptr, &vkShaderModule);
				CrAssert(vkResult == VK_SUCCESS);

				SetVulkanPDBPath(vkDevice, vkShaderModule, reflectionHeader);

				vkShaderModules.push_back(vkShaderModule);
				shaderStages.push_back(shaderBytecode->GetShaderStage());
				entryPointNames.push_back(shaderBytecode->GetEntryPoint().c_str());

				ShaderBindingLayout::AddResources(reflectionHeader, resources, [&layoutBindings](crgfx::ShaderStage::T stage, const CrShaderReflectionResource& resource)
				{
					VkDescriptorSetLayoutBinding layoutBinding;
					layoutBinding.binding = resource.bindPoint;
					layoutBinding.descriptorType = crvk::GetVkDescriptorType(resource.type);
					layoutBinding.descriptorCount = 1; // TODO Get array size from reflection
					layoutBinding.stageFlags = crvk::GetVkShaderStage(stage);
					layoutBinding.pImmutableSamplers = nullptr;

					layoutBindings.push_back(layoutBinding);
				});

				CreateVkDescriptorSetLayout(vkDevice, layoutBindings.data(), (uint32_t)layoutBindings.size(), &m_vkDescriptorSetLayout);
			}

			m_bindingLayout = ShaderBindingLayout(resources);
		}

		VkPipelineInputAssemblyStateCreateInfo inputAssemblyState;
		inputAssemblyState.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
		inputAssemblyState.pNext = nullptr;
		inputAssemblyState.flags = 0;
		inputAssemblyState.topology = crvk::GetVkPrimitiveTopology(pipelineDescriptor.primitiveTopology);
		inputAssemblyState.primitiveRestartEnable = false;

		VkPipelineRasterizationStateCreateInfo rasterizerState{};
		rasterizerState.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
		rasterizerState.pNext = nullptr;
		rasterizerState.flags = 0;
		rasterizerState.polygonMode = crvk::GetVkPolygonFillMode(pipelineDescriptor.rasterizerState.fillMode);
		rasterizerState.cullMode = crvk::GetVkPolygonCullMode(pipelineDescriptor.rasterizerState.cullMode);
		rasterizerState.frontFace = crvk::GetVkFrontFace(pipelineDescriptor.rasterizerState.frontFace);

		// Depth clamp is the opposite of depth clip. See discussion here https://github.com/gpuweb/gpuweb/issues/2100
		rasterizerState.depthClampEnable = !pipelineDescriptor.rasterizerState.depthClipEnable;

		// TODO Complete this section
		rasterizerState.lineWidth = 1.0f;
		//rasterizerState.rasterizerDiscardEnable = false;
		//rasterizerState.depthBiasEnable = false;

		if (pipelineDescriptor.rasterizerState.conservativeRasterization)
		{
			VkPipelineRasterizationConservativeStateCreateInfoEXT conservativeRasterizationState{};
			conservativeRasterizationState.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_CONSERVATIVE_STATE_CREATE_INFO_EXT;
			conservativeRasterizationState.conservativeRasterizationMode = VK_CONSERVATIVE_RASTERIZATION_MODE_OVERESTIMATE_EXT;
			conservativeRasterizationState.extraPrimitiveOverestimationSize = 0.0f;
			rasterizerState.pNext = &conservativeRasterizationState;
		}

		VkPipelineColorBlendStateCreateInfo colorBlendState;
		colorBlendState.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
		colorBlendState.pNext = nullptr;
		colorBlendState.flags = 0;
		colorBlendState.logicOpEnable = false;
		colorBlendState.logicOp = VK_LOGIC_OP_NO_OP;

		crstl::fixed_vector<VkPipelineColorBlendAttachmentState, crgfx::MaxRenderTargets> blendAttachments;
		for (uint32_t i = 0, end = crgfx::MaxRenderTargets; i < end; ++i)
		{
			const crgfx::RenderTargetBlendDescriptor& renderTargetBlend = pipelineDescriptor.blendState.renderTargetBlends[i];
			const crgfx::RenderTargetFormatDescriptor& renderTarget = pipelineDescriptor.renderTargets;

			if (renderTarget.colorFormats[i] != crgfx::DataFormat::Invalid)
			{
				VkPipelineColorBlendAttachmentState& blendAttachment = blendAttachments.push_back();
				blendAttachment.colorWriteMask = renderTargetBlend.colorWriteMask;
				blendAttachment.blendEnable = renderTargetBlend.enable;
				blendAttachment.colorBlendOp = crvk::GetVkBlendOp(renderTargetBlend.colorBlendOp);
				blendAttachment.dstColorBlendFactor = crvk::GetVkBlendFactor(renderTargetBlend.dstColorBlendFactor);
				blendAttachment.srcColorBlendFactor = crvk::GetVkBlendFactor(renderTargetBlend.srcColorBlendFactor);

				blendAttachment.alphaBlendOp = crvk::GetVkBlendOp(renderTargetBlend.alphaBlendOp);
				blendAttachment.dstAlphaBlendFactor = crvk::GetVkBlendFactor(renderTargetBlend.dstAlphaBlendFactor);
				blendAttachment.srcAlphaBlendFactor = crvk::GetVkBlendFactor(renderTargetBlend.srcAlphaBlendFactor);
			}
			else
			{
				break;
			}
		}

		colorBlendState.attachmentCount = (uint32_t)blendAttachments.size();
		colorBlendState.pAttachments = blendAttachments.data();
		colorBlendState.blendConstants[0] = 1.0f;
		colorBlendState.blendConstants[1] = 1.0f;
		colorBlendState.blendConstants[2] = 1.0f;
		colorBlendState.blendConstants[3] = 1.0f;

		// Multi sampling state
		VkPipelineMultisampleStateCreateInfo multisampleState;
		multisampleState.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
		multisampleState.pNext = nullptr;
		multisampleState.flags = 0;
		multisampleState.rasterizationSamples = crvk::GetVkSampleCount(pipelineDescriptor.sampleCount);
		multisampleState.sampleShadingEnable = false;
		multisampleState.minSampleShading = 0.0f;
		multisampleState.pSampleMask = nullptr;
		multisampleState.alphaToCoverageEnable = false;
		multisampleState.alphaToOneEnable = false;

		// Depth stencil state
		VkPipelineDepthStencilStateCreateInfo depthStencilState;
		depthStencilState.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
		depthStencilState.pNext = nullptr;
		depthStencilState.flags = 0;

		// Depth
		depthStencilState.depthTestEnable = pipelineDescriptor.depthStencilState.depthTestEnable;
		depthStencilState.depthWriteEnable = pipelineDescriptor.depthStencilState.depthWriteEnable;
		depthStencilState.depthCompareOp = crvk::GetVkCompareOp(pipelineDescriptor.depthStencilState.depthCompareOp);
		depthStencilState.depthBoundsTestEnable = pipelineDescriptor.depthStencilState.depthBoundsTestEnable;

		// Stencil
		depthStencilState.stencilTestEnable = pipelineDescriptor.depthStencilState.stencilTestEnable;

		depthStencilState.front.depthFailOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.frontDepthFailOp);
		depthStencilState.front.failOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.frontStencilFailOp);
		depthStencilState.front.passOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.frontStencilPassOp);
		depthStencilState.front.compareOp = crvk::GetVkCompareOp(pipelineDescriptor.depthStencilState.frontStencilCompareOp);
		depthStencilState.front.compareMask = pipelineDescriptor.depthStencilState.stencilReadMask;
		depthStencilState.front.writeMask = pipelineDescriptor.depthStencilState.stencilWriteMask;
		depthStencilState.front.reference = pipelineDescriptor.depthStencilState.reference;

		depthStencilState.back.depthFailOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.backDepthFailOp);
		depthStencilState.back.failOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.backStencilFailOp);
		depthStencilState.back.passOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.backStencilPassOp);
		depthStencilState.back.compareOp = crvk::GetVkCompareOp(pipelineDescriptor.depthStencilState.backStencilCompareOp);
		depthStencilState.back.compareMask = pipelineDescriptor.depthStencilState.stencilReadMask;
		depthStencilState.back.writeMask = pipelineDescriptor.depthStencilState.stencilWriteMask;
		depthStencilState.back.reference = pipelineDescriptor.depthStencilState.reference;

		depthStencilState.minDepthBounds = 0.0f;
		depthStencilState.maxDepthBounds = 1.0f;

		// Viewport state
		VkPipelineViewportStateCreateInfo viewportState;
		viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
		viewportState.pNext = nullptr;
		viewportState.flags = 0;
		viewportState.viewportCount = 1; // One viewport
		viewportState.pViewports = nullptr;
		viewportState.scissorCount = 1; // One scissor rectangle
		viewportState.pScissors = nullptr;

		// Dynamic states can be set even after the pipeline has been created, so there is no need to create new pipelines
		// just for changing a viewport's dimensions or a scissor box
		// The dynamic state properties themselves are stored in the command buffer
		crstl::array<VkDynamicState, 3> dynamicStateEnables =
		{
			VK_DYNAMIC_STATE_VIEWPORT,
			VK_DYNAMIC_STATE_SCISSOR,
			VK_DYNAMIC_STATE_STENCIL_REFERENCE
		};

		VkPipelineDynamicStateCreateInfo dynamicState;
		dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
		dynamicState.pNext = nullptr;
		dynamicState.flags = 0;
		dynamicState.pDynamicStates = dynamicStateEnables.data();
		dynamicState.dynamicStateCount = (uint32_t)dynamicStateEnables.size();

		VkResult vkResult;

		// Shader information
		VkPipelineShaderStageCreateInfo shaderStageCreateInfos[crgfx::ShaderStage::GraphicsStageCount] = {};
		VkPipelineShaderStageCreateInfo shaderStageCreateInfo = {};
		shaderStageCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;

		const crstl::span<const ShaderBytecodeHandle>& bytecodes = graphicsShaderBytecode.GetBytecodes();

		uint32_t usedShaderStages = 0;

		for (uint32_t i = 0; i < bytecodes.size(); ++i)
		{
			const crgfx::ShaderBytecodeHandle& bytecode = bytecodes[i];
			const VkShaderModule vkShaderModule = vkShaderModules[i];

			shaderStageCreateInfo.module = vkShaderModule;
			shaderStageCreateInfo.stage = crvk::GetVkShaderStage(shaderStages[i]);
			shaderStageCreateInfo.pName = bytecode->GetEntryPoint().c_str();
			shaderStageCreateInfos[usedShaderStages++] = shaderStageCreateInfo;
		}

		VkDescriptorSetLayout vkDescriptorSetLayouts[] = { m_vkDescriptorSetLayout };

		// Pipeline Resource Layout
		VkPipelineLayoutCreateInfo pipelineLayoutCreateInfo;
		pipelineLayoutCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		pipelineLayoutCreateInfo.pNext = nullptr;
		pipelineLayoutCreateInfo.flags = 0;
		pipelineLayoutCreateInfo.setLayoutCount = 1; // TODO Handle when we have more than one layout
		pipelineLayoutCreateInfo.pSetLayouts = vkDescriptorSetLayouts;
		pipelineLayoutCreateInfo.pushConstantRangeCount = 0;
		pipelineLayoutCreateInfo.pPushConstantRanges = nullptr;
		// TODO Push constants? Need to be part of the psoDescriptor?

		vkResult = vkCreatePipelineLayout(vulkanRenderDevice->GetVkDevice(), &pipelineLayoutCreateInfo, nullptr, &m_vkPipelineLayout);
		CrAssertMsg(vkResult == VK_SUCCESS, "Failed to create pipeline layout");

		uint32_t vertexStreamCount = vertexDescriptor.GetStreamCount();
		crstl::array<VkVertexInputBindingDescription, crgfx::MaxVertexStreams> bindingDescriptions;

		for (uint32_t streamId = 0; streamId < vertexStreamCount; ++streamId)
		{
			bindingDescriptions[streamId].binding = streamId;
			bindingDescriptions[streamId].stride = vertexDescriptor.GetStreamStride(streamId);
			bindingDescriptions[streamId].inputRate = crvk::GetVkVertexInputRate(vertexDescriptor.GetInputRate(streamId));
		}

		uint32_t attributeCount = vertexDescriptor.GetAttributeCount();
		crstl::array<VkVertexInputAttributeDescription, crgfx::MaxVertexAttributes> attributeDescriptions;

		uint32_t offset = 0;
		uint32_t streamId = 0;
		for (uint32_t i = 0; i < attributeCount; ++i)
		{
			const VertexAttribute& vertexAttribute = vertexDescriptor.GetAttribute(i);
			const crgfx::DataFormatInfo& vertexFormatInfo = crgfx::DataFormats[vertexAttribute.format];
			attributeDescriptions[i].binding = vertexAttribute.streamId;
			attributeDescriptions[i].location = i; // We assume attributes come in the order the shader expects them
			attributeDescriptions[i].format = crvk::GetVkFormat((crgfx::DataFormat::T)vertexAttribute.format);

			if (streamId != vertexAttribute.streamId)
			{
				streamId = vertexAttribute.streamId;
				offset = 0;
			}

			attributeDescriptions[i].offset = offset;
			offset += vertexFormatInfo.dataOrBlockSize;
		}

		// Assign to vertex buffer
		VkPipelineVertexInputStateCreateInfo vertexInputState;
		vertexInputState.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
		vertexInputState.pNext = nullptr;
		vertexInputState.flags = 0;
		vertexInputState.vertexBindingDescriptionCount = vertexStreamCount;
		vertexInputState.pVertexBindingDescriptions = bindingDescriptions.data();
		vertexInputState.vertexAttributeDescriptionCount = attributeCount;
		vertexInputState.pVertexAttributeDescriptions = attributeDescriptions.data();

		crstl::fixed_vector<VkFormat, crgfx::MaxRenderTargets> colorAttachmentFormats;

		VkPipelineRenderingCreateInfoKHR vkPipelineRenderingInfo = {};
		vkPipelineRenderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
		vkPipelineRenderingInfo.viewMask = 0; // TODO Multi-viewport rendering

		for (size_t i = 0; i < colorBlendState.attachmentCount; ++i)
		{
			colorAttachmentFormats.push_back(crvk::GetVkFormat(pipelineDescriptor.renderTargets.colorFormats[i]));
		}

		vkPipelineRenderingInfo.pColorAttachmentFormats = colorAttachmentFormats.data();
		vkPipelineRenderingInfo.colorAttachmentCount = (uint32_t)colorAttachmentFormats.size();

		if (pipelineDescriptor.renderTargets.depthFormat != crgfx::DataFormat::Invalid)
		{
			vkPipelineRenderingInfo.depthAttachmentFormat = crvk::GetVkFormat(pipelineDescriptor.renderTargets.depthFormat);

			if (crgfx::IsDepthStencilFormat(pipelineDescriptor.renderTargets.depthFormat))
			{
				vkPipelineRenderingInfo.stencilAttachmentFormat = vkPipelineRenderingInfo.depthAttachmentFormat;
			}
			else
			{
				vkPipelineRenderingInfo.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;
			}
		}

		VkGraphicsPipelineCreateInfo graphicsPipelineCreateInfo = {};
		graphicsPipelineCreateInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
		graphicsPipelineCreateInfo.pNext = &vkPipelineRenderingInfo;
		graphicsPipelineCreateInfo.stageCount = (uint32_t)graphicsShaderBytecode.GetBytecodes().size();
		graphicsPipelineCreateInfo.pStages = shaderStageCreateInfos;

		graphicsPipelineCreateInfo.layout = m_vkPipelineLayout;
		graphicsPipelineCreateInfo.pVertexInputState = &vertexInputState;

		graphicsPipelineCreateInfo.pInputAssemblyState = &inputAssemblyState;
		graphicsPipelineCreateInfo.pRasterizationState = &rasterizerState;
		graphicsPipelineCreateInfo.pColorBlendState = &colorBlendState;
		graphicsPipelineCreateInfo.pMultisampleState = &multisampleState;
		graphicsPipelineCreateInfo.pViewportState = &viewportState;
		graphicsPipelineCreateInfo.pDepthStencilState = &depthStencilState;
		graphicsPipelineCreateInfo.pDynamicState = &dynamicState;

		vkResult = vkCreateGraphicsPipelines(vulkanRenderDevice->GetVkDevice(), vulkanRenderDevice->GetVkPipelineCache(), 1, &graphicsPipelineCreateInfo, nullptr, &m_vkPipeline);
		CrAssertMsg(vkResult == VK_SUCCESS, "Failed to create graphics pipeline");

		vulkanRenderDevice->SetVkObjectName((uint64_t)m_vkPipeline, VK_OBJECT_TYPE_PIPELINE, graphicsShaderBytecode.GetDebugName());

		for (VkShaderModule vkShaderModule : vkShaderModules)
		{
			vkDestroyShaderModule(vkDevice, vkShaderModule, nullptr);
		}
	}

	GraphicsPipelineVulkan::~GraphicsPipelineVulkan()
	{
		Deinitialize();
	}

	void GraphicsPipelineVulkan::Deinitialize()
	{
		VkDevice vkDevice = static_cast<crgfx::DeviceVulkan*>(m_renderDevice)->GetVkDevice();

		vkDestroyPipeline(vkDevice, m_vkPipeline, nullptr);

		vkDestroyPipelineLayout(vkDevice, m_vkPipelineLayout, nullptr);

		vkDestroyDescriptorSetLayout(vkDevice, m_vkDescriptorSetLayout, nullptr);
	}

	ComputePipelineVulkan::ComputePipelineVulkan(crgfx::DeviceVulkan* vulkanRenderDevice, const crgfx::ComputeShaderBytecode& computeShaderBytecode) : IComputePipeline(vulkanRenderDevice, computeShaderBytecode)
	{
		Initialize(vulkanRenderDevice, computeShaderBytecode);
	}

	void ComputePipelineVulkan::Initialize(crgfx::DeviceVulkan* vulkanRenderDevice, const crgfx::ComputeShaderBytecode& computeShaderBytecode)
	{
		VkDevice vkDevice = vulkanRenderDevice->GetVkDevice();

		// Create vkShaderModule
		const CrShaderReflectionHeader& reflectionHeader = computeShaderBytecode.GetBytecode()->GetReflection();

		VkShaderModuleCreateInfo moduleCreateInfo;
		moduleCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
		moduleCreateInfo.pNext = nullptr;
		moduleCreateInfo.codeSize = computeShaderBytecode.GetBytecode()->GetBytecode().size();
		moduleCreateInfo.pCode = (uint32_t*)computeShaderBytecode.GetBytecode()->GetBytecode().data();
		moduleCreateInfo.flags = 0;

		VkShaderModule vkShaderModule;
		VkResult vkResult = vkCreateShaderModule(vkDevice, &moduleCreateInfo, nullptr, &vkShaderModule);
		CrAssert(vkResult == VK_SUCCESS);

		SetVulkanPDBPath(vkDevice, vkShaderModule, reflectionHeader);

		crstl::vector<VkDescriptorSetLayoutBinding> layoutBindings;
		ShaderBindingLayoutResources resources;

		ShaderBindingLayout::AddResources(reflectionHeader, resources, [&layoutBindings](crgfx::ShaderStage::T stage, const CrShaderReflectionResource& resource)
		{
			VkDescriptorSetLayoutBinding layoutBinding;
			layoutBinding.binding = resource.bindPoint;
			layoutBinding.descriptorType = crvk::GetVkDescriptorType(resource.type);
			layoutBinding.descriptorCount = 1; // TODO Get array size from reflection
			layoutBinding.stageFlags = crvk::GetVkShaderStage(stage);
			layoutBinding.pImmutableSamplers = nullptr;

			layoutBindings.push_back(layoutBinding);
		});

		CreateVkDescriptorSetLayout(vkDevice, layoutBindings.data(), (uint32_t)layoutBindings.size(), &m_vkDescriptorSetLayout);

		// Create the optimized shader resource table
		m_bindingLayout = ShaderBindingLayout(resources);

		VkPipelineShaderStageCreateInfo shaderStage = {};
		shaderStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		shaderStage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
		shaderStage.module = vkShaderModule;
		shaderStage.pName = computeShaderBytecode.GetBytecode()->GetEntryPoint().c_str();

		VkDescriptorSetLayout descriptorSetLayouts[] = { m_vkDescriptorSetLayout };

		// Pipeline Resource Layout
		VkPipelineLayoutCreateInfo pipelineLayoutCreateInfo;
		pipelineLayoutCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		pipelineLayoutCreateInfo.pNext = nullptr;
		pipelineLayoutCreateInfo.flags = 0;
		pipelineLayoutCreateInfo.setLayoutCount = 1; // TODO Handle when we have more than one layout
		pipelineLayoutCreateInfo.pSetLayouts = descriptorSetLayouts;
		pipelineLayoutCreateInfo.pushConstantRangeCount = 0;
		pipelineLayoutCreateInfo.pPushConstantRanges = nullptr;
		// TODO Push constants? Need to be part of the psoDescriptor?

		vkResult = vkCreatePipelineLayout(vulkanRenderDevice->GetVkDevice(), &pipelineLayoutCreateInfo, nullptr, &m_vkPipelineLayout);
		CrAssertMsg(vkResult == VK_SUCCESS, "Failed to create compute pipeline layout");

		VkComputePipelineCreateInfo computePipelineCreateInfo = {};
		computePipelineCreateInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
		computePipelineCreateInfo.stage = shaderStage;
		computePipelineCreateInfo.layout = m_vkPipelineLayout;

		vkResult = vkCreateComputePipelines(vulkanRenderDevice->GetVkDevice(), vulkanRenderDevice->GetVkPipelineCache(), 1, &computePipelineCreateInfo, nullptr, &m_vkPipeline);
		CrAssertMsg(vkResult == VK_SUCCESS, "Failed to create compute pipeline");

		vulkanRenderDevice->SetVkObjectName((uint64_t)m_vkPipeline, VK_OBJECT_TYPE_PIPELINE, computeShaderBytecode.GetDebugName());

		vkDestroyShaderModule(vkDevice, vkShaderModule, nullptr);
	}

	ComputePipelineVulkan::~ComputePipelineVulkan()
	{
		Deinitialize();
	}

	void ComputePipelineVulkan::Deinitialize()
	{
		VkDevice vkDevice = static_cast<crgfx::DeviceVulkan*>(m_renderDevice)->GetVkDevice();

		vkDestroyPipeline(vkDevice, m_vkPipeline, nullptr);

		vkDestroyPipelineLayout(vkDevice, m_vkPipelineLayout, nullptr);

		vkDestroyDescriptorSetLayout(vkDevice, m_vkDescriptorSetLayout, nullptr);
	}

	MeshPipelineVulkan::MeshPipelineVulkan(DeviceVulkan* vulkanRenderDevice, const MeshPipelineDescriptor& pipelineDescriptor, const MeshShaderBytecode& meshShaderBytecode) : IMeshPipeline(vulkanRenderDevice, pipelineDescriptor, meshShaderBytecode)
	{
		Initialize(vulkanRenderDevice, pipelineDescriptor, meshShaderBytecode);
	}

	void MeshPipelineVulkan::Initialize(DeviceVulkan* vulkanRenderDevice, const MeshPipelineDescriptor& pipelineDescriptor, const MeshShaderBytecode& meshShaderBytecode)
	{
		(void)vulkanRenderDevice;
		(void)pipelineDescriptor;
		(void)meshShaderBytecode;

		VkDevice vkDevice = vulkanRenderDevice->GetVkDevice();

		// Create vkShaderModules
		crstl::fixed_vector<VkShaderModule, crgfx::ShaderStage::MeshStageCount> vkShaderModules;
		crstl::fixed_vector<crgfx::ShaderStage::T, crgfx::ShaderStage::MeshStageCount> shaderStages;
		crstl::fixed_vector<const char*, crgfx::ShaderStage::MeshStageCount> entryPointNames;
		{
			crstl::vector<VkDescriptorSetLayoutBinding> layoutBindings;
		
			ShaderBindingLayoutResources resources;
		
			// Create the shader modules and parse reflection information
			for (const ShaderBytecodeHandle& shaderBytecode : meshShaderBytecode.GetBytecodes())
			{
				// Modify the reflection and the bytecode itself. We need to do this to get consecutive
				// binding points once different shader stages are brought together
				const CrShaderReflectionHeader& reflectionHeader = shaderBytecode->GetReflection();
		
				// Copy bytecode too. The bytecode gets discarded later as the shader module takes ownership
				const crstl::span<uint8_t>& bytecode = shaderBytecode->GetBytecode();
		
				// Create shader modules from the modified bytecode
				VkShaderModuleCreateInfo moduleCreateInfo;
				moduleCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
				moduleCreateInfo.pNext = nullptr;
				moduleCreateInfo.codeSize = bytecode.size();
				moduleCreateInfo.pCode = (uint32_t*)bytecode.data();
				moduleCreateInfo.flags = 0;
		
				VkShaderModule vkShaderModule;
				VkResult vkResult = vkCreateShaderModule(vkDevice, &moduleCreateInfo, nullptr, &vkShaderModule);
				CrAssert(vkResult == VK_SUCCESS);
		
				SetVulkanPDBPath(vkDevice, vkShaderModule, reflectionHeader);
		
				vkShaderModules.push_back(vkShaderModule);
				shaderStages.push_back(shaderBytecode->GetShaderStage());
				entryPointNames.push_back(shaderBytecode->GetEntryPoint().c_str());
		
				ShaderBindingLayout::AddResources(reflectionHeader, resources, [&layoutBindings](crgfx::ShaderStage::T stage, const CrShaderReflectionResource& resource)
				{
					VkDescriptorSetLayoutBinding layoutBinding;
					layoutBinding.binding = resource.bindPoint;
					layoutBinding.descriptorType = crvk::GetVkDescriptorType(resource.type);
					layoutBinding.descriptorCount = 1; // TODO Get array size from reflection
					layoutBinding.stageFlags = crvk::GetVkShaderStage(stage);
					layoutBinding.pImmutableSamplers = nullptr;
		
					layoutBindings.push_back(layoutBinding);
				});
		
				CreateVkDescriptorSetLayout(vkDevice, layoutBindings.data(), (uint32_t)layoutBindings.size(), &m_vkDescriptorSetLayout);
			}

			m_bindingLayout = ShaderBindingLayout(resources);
		}
		
		//VkPipelineInputAssemblyStateCreateInfo inputAssemblyState;
		//inputAssemblyState.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
		//inputAssemblyState.pNext = nullptr;
		//inputAssemblyState.flags = 0;
		//inputAssemblyState.topology = crvk::GetVkPrimitiveTopology(pipelineDescriptor.primitiveTopology);
		//inputAssemblyState.primitiveRestartEnable = false;
		
		VkPipelineRasterizationStateCreateInfo rasterizerState{};
		rasterizerState.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
		rasterizerState.pNext = nullptr;
		rasterizerState.flags = 0;
		rasterizerState.polygonMode = crvk::GetVkPolygonFillMode(pipelineDescriptor.rasterizerState.fillMode);
		rasterizerState.cullMode = crvk::GetVkPolygonCullMode(pipelineDescriptor.rasterizerState.cullMode);
		rasterizerState.frontFace = crvk::GetVkFrontFace(pipelineDescriptor.rasterizerState.frontFace);
		
		// Depth clamp is the opposite of depth clip. See discussion here https://github.com/gpuweb/gpuweb/issues/2100
		rasterizerState.depthClampEnable = !pipelineDescriptor.rasterizerState.depthClipEnable;
		
		// TODO Complete this section
		rasterizerState.lineWidth = 1.0f;
		//rasterizerState.rasterizerDiscardEnable = false;
		//rasterizerState.depthBiasEnable = false;
		
		if (pipelineDescriptor.rasterizerState.conservativeRasterization)
		{
			VkPipelineRasterizationConservativeStateCreateInfoEXT conservativeRasterizationState{};
			conservativeRasterizationState.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_CONSERVATIVE_STATE_CREATE_INFO_EXT;
			conservativeRasterizationState.conservativeRasterizationMode = VK_CONSERVATIVE_RASTERIZATION_MODE_OVERESTIMATE_EXT;
			conservativeRasterizationState.extraPrimitiveOverestimationSize = 0.0f;
			rasterizerState.pNext = &conservativeRasterizationState;
		}
		
		VkPipelineColorBlendStateCreateInfo colorBlendState;
		colorBlendState.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
		colorBlendState.pNext = nullptr;
		colorBlendState.flags = 0;
		colorBlendState.logicOpEnable = false;
		colorBlendState.logicOp = VK_LOGIC_OP_NO_OP;
		
		crstl::fixed_vector<VkPipelineColorBlendAttachmentState, crgfx::MaxRenderTargets> blendAttachments;
		for (uint32_t i = 0, end = crgfx::MaxRenderTargets; i < end; ++i)
		{
			const crgfx::RenderTargetBlendDescriptor& renderTargetBlend = pipelineDescriptor.blendState.renderTargetBlends[i];
			const crgfx::RenderTargetFormatDescriptor& renderTarget = pipelineDescriptor.renderTargets;
		
			if (renderTarget.colorFormats[i] != crgfx::DataFormat::Invalid)
			{
				VkPipelineColorBlendAttachmentState& blendAttachment = blendAttachments.push_back();
				blendAttachment.colorWriteMask = renderTargetBlend.colorWriteMask;
				blendAttachment.blendEnable = renderTargetBlend.enable;
				blendAttachment.colorBlendOp = crvk::GetVkBlendOp(renderTargetBlend.colorBlendOp);
				blendAttachment.dstColorBlendFactor = crvk::GetVkBlendFactor(renderTargetBlend.dstColorBlendFactor);
				blendAttachment.srcColorBlendFactor = crvk::GetVkBlendFactor(renderTargetBlend.srcColorBlendFactor);
		
				blendAttachment.alphaBlendOp = crvk::GetVkBlendOp(renderTargetBlend.alphaBlendOp);
				blendAttachment.dstAlphaBlendFactor = crvk::GetVkBlendFactor(renderTargetBlend.dstAlphaBlendFactor);
				blendAttachment.srcAlphaBlendFactor = crvk::GetVkBlendFactor(renderTargetBlend.srcAlphaBlendFactor);
			}
			else
			{
				break;
			}
		}
		
		colorBlendState.attachmentCount = (uint32_t)blendAttachments.size();
		colorBlendState.pAttachments = blendAttachments.data();
		colorBlendState.blendConstants[0] = 1.0f;
		colorBlendState.blendConstants[1] = 1.0f;
		colorBlendState.blendConstants[2] = 1.0f;
		colorBlendState.blendConstants[3] = 1.0f;
		
		// Multi sampling state
		VkPipelineMultisampleStateCreateInfo multisampleState;
		multisampleState.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
		multisampleState.pNext = nullptr;
		multisampleState.flags = 0;
		multisampleState.rasterizationSamples = crvk::GetVkSampleCount(pipelineDescriptor.sampleCount);
		multisampleState.sampleShadingEnable = false;
		multisampleState.minSampleShading = 0.0f;
		multisampleState.pSampleMask = nullptr;
		multisampleState.alphaToCoverageEnable = false;
		multisampleState.alphaToOneEnable = false;
		
		// Depth stencil state
		VkPipelineDepthStencilStateCreateInfo depthStencilState;
		depthStencilState.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
		depthStencilState.pNext = nullptr;
		depthStencilState.flags = 0;
		
		// Depth
		depthStencilState.depthTestEnable = pipelineDescriptor.depthStencilState.depthTestEnable;
		depthStencilState.depthWriteEnable = pipelineDescriptor.depthStencilState.depthWriteEnable;
		depthStencilState.depthCompareOp = crvk::GetVkCompareOp(pipelineDescriptor.depthStencilState.depthCompareOp);
		depthStencilState.depthBoundsTestEnable = pipelineDescriptor.depthStencilState.depthBoundsTestEnable;
		
		// Stencil
		depthStencilState.stencilTestEnable = pipelineDescriptor.depthStencilState.stencilTestEnable;
		
		depthStencilState.front.depthFailOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.frontDepthFailOp);
		depthStencilState.front.failOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.frontStencilFailOp);
		depthStencilState.front.passOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.frontStencilPassOp);
		depthStencilState.front.compareOp = crvk::GetVkCompareOp(pipelineDescriptor.depthStencilState.frontStencilCompareOp);
		depthStencilState.front.compareMask = pipelineDescriptor.depthStencilState.stencilReadMask;
		depthStencilState.front.writeMask = pipelineDescriptor.depthStencilState.stencilWriteMask;
		depthStencilState.front.reference = pipelineDescriptor.depthStencilState.reference;
		
		depthStencilState.back.depthFailOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.backDepthFailOp);
		depthStencilState.back.failOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.backStencilFailOp);
		depthStencilState.back.passOp = crvk::GetVkStencilOp(pipelineDescriptor.depthStencilState.backStencilPassOp);
		depthStencilState.back.compareOp = crvk::GetVkCompareOp(pipelineDescriptor.depthStencilState.backStencilCompareOp);
		depthStencilState.back.compareMask = pipelineDescriptor.depthStencilState.stencilReadMask;
		depthStencilState.back.writeMask = pipelineDescriptor.depthStencilState.stencilWriteMask;
		depthStencilState.back.reference = pipelineDescriptor.depthStencilState.reference;
		
		depthStencilState.minDepthBounds = 0.0f;
		depthStencilState.maxDepthBounds = 1.0f;
		
		// Viewport state
		VkPipelineViewportStateCreateInfo viewportState;
		viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
		viewportState.pNext = nullptr;
		viewportState.flags = 0;
		viewportState.viewportCount = 1; // One viewport
		viewportState.pViewports = nullptr;
		viewportState.scissorCount = 1; // One scissor rectangle
		viewportState.pScissors = nullptr;
		
		// Dynamic states can be set even after the pipeline has been created, so there is no need to create new pipelines just for changing a viewport dimension or a scissor box
		// The dynamic state properties themselves are stored in the command buffer
		crstl::array<VkDynamicState, 3> dynamicStateEnables =
		{
			VK_DYNAMIC_STATE_VIEWPORT,
			VK_DYNAMIC_STATE_SCISSOR,
			VK_DYNAMIC_STATE_STENCIL_REFERENCE
		};
		
		VkPipelineDynamicStateCreateInfo dynamicState;
		dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
		dynamicState.pNext = nullptr;
		dynamicState.flags = 0;
		dynamicState.pDynamicStates = dynamicStateEnables.data();
		dynamicState.dynamicStateCount = (uint32_t)dynamicStateEnables.size();
		
		VkResult vkResult;
		
		// Shader information
		VkPipelineShaderStageCreateInfo shaderStageCreateInfos[crgfx::ShaderStage::MeshStageCount] = {};
		VkPipelineShaderStageCreateInfo shaderStageCreateInfo = {};
		shaderStageCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		
		const crstl::span<const ShaderBytecodeHandle>& bytecodes = meshShaderBytecode.GetBytecodes();
		
		uint32_t usedShaderStages = 0;
		
		for (uint32_t i = 0; i < bytecodes.size(); ++i)
		{
			const crgfx::ShaderBytecodeHandle& bytecode = bytecodes[i];
			const VkShaderModule vkShaderModule = vkShaderModules[i];
		
			shaderStageCreateInfo.module = vkShaderModule;
			shaderStageCreateInfo.stage = crvk::GetVkShaderStage(shaderStages[i]);
			shaderStageCreateInfo.pName = bytecode->GetEntryPoint().c_str();
			shaderStageCreateInfos[usedShaderStages++] = shaderStageCreateInfo;
		}
		
		VkDescriptorSetLayout vkDescriptorSetLayouts[] = { m_vkDescriptorSetLayout };
		
		// Pipeline Resource Layout
		VkPipelineLayoutCreateInfo pipelineLayoutCreateInfo;
		pipelineLayoutCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		pipelineLayoutCreateInfo.pNext = nullptr;
		pipelineLayoutCreateInfo.flags = 0;
		pipelineLayoutCreateInfo.setLayoutCount = 1; // TODO Handle when we have more than one layout
		pipelineLayoutCreateInfo.pSetLayouts = vkDescriptorSetLayouts;
		pipelineLayoutCreateInfo.pushConstantRangeCount = 0;
		pipelineLayoutCreateInfo.pPushConstantRanges = nullptr;
		// TODO Push constants? Need to be part of the psoDescriptor?
		
		vkResult = vkCreatePipelineLayout(vulkanRenderDevice->GetVkDevice(), &pipelineLayoutCreateInfo, nullptr, &m_vkPipelineLayout);
		CrAssertMsg(vkResult == VK_SUCCESS, "Failed to create pipeline layout");
		
		crstl::fixed_vector<VkFormat, crgfx::MaxRenderTargets> colorAttachmentFormats;
		
		VkPipelineRenderingCreateInfoKHR vkPipelineRenderingInfo = {};
		vkPipelineRenderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
		vkPipelineRenderingInfo.viewMask = 0; // TODO Multi-viewport rendering
		
		for (size_t i = 0; i < colorBlendState.attachmentCount; ++i)
		{
			colorAttachmentFormats.push_back(crvk::GetVkFormat(pipelineDescriptor.renderTargets.colorFormats[i]));
		}
		
		vkPipelineRenderingInfo.pColorAttachmentFormats = colorAttachmentFormats.data();
		vkPipelineRenderingInfo.colorAttachmentCount = (uint32_t)colorAttachmentFormats.size();
		
		if (pipelineDescriptor.renderTargets.depthFormat != crgfx::DataFormat::Invalid)
		{
			vkPipelineRenderingInfo.depthAttachmentFormat = crvk::GetVkFormat(pipelineDescriptor.renderTargets.depthFormat);
		
			if (crgfx::IsDepthStencilFormat(pipelineDescriptor.renderTargets.depthFormat))
			{
				vkPipelineRenderingInfo.stencilAttachmentFormat = vkPipelineRenderingInfo.depthAttachmentFormat;
			}
			else
			{
				vkPipelineRenderingInfo.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;
			}
		}
		
		VkGraphicsPipelineCreateInfo meshPipelineCreateInfo = {};
		meshPipelineCreateInfo.sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
		meshPipelineCreateInfo.pNext               = &vkPipelineRenderingInfo;
		meshPipelineCreateInfo.stageCount          = (uint32_t)meshShaderBytecode.GetBytecodes().size();
		meshPipelineCreateInfo.pStages             = shaderStageCreateInfos;
		
		meshPipelineCreateInfo.layout              = m_vkPipelineLayout;
		meshPipelineCreateInfo.pVertexInputState   = nullptr;
		meshPipelineCreateInfo.pInputAssemblyState = nullptr;
		meshPipelineCreateInfo.pRasterizationState = &rasterizerState;
		meshPipelineCreateInfo.pColorBlendState    = &colorBlendState;
		meshPipelineCreateInfo.pMultisampleState   = &multisampleState;
		meshPipelineCreateInfo.pViewportState      = &viewportState;
		meshPipelineCreateInfo.pDepthStencilState  = &depthStencilState;
		meshPipelineCreateInfo.pDynamicState       = &dynamicState;
		
		vkResult = vkCreateGraphicsPipelines(vulkanRenderDevice->GetVkDevice(), vulkanRenderDevice->GetVkPipelineCache(), 1, &meshPipelineCreateInfo, nullptr, &m_vkPipeline);
		CrAssertMsg(vkResult == VK_SUCCESS, "Failed to create graphics pipeline");
		
		vulkanRenderDevice->SetVkObjectName((uint64_t)m_vkPipeline, VK_OBJECT_TYPE_PIPELINE, meshShaderBytecode.GetDebugName());
		
		for (VkShaderModule vkShaderModule : vkShaderModules)
		{
			vkDestroyShaderModule(vkDevice, vkShaderModule, nullptr);
		}
	}

	MeshPipelineVulkan::~MeshPipelineVulkan()
	{
		Deinitialize();
	}

	void MeshPipelineVulkan::Deinitialize()
	{
		VkDevice vkDevice = static_cast<crgfx::DeviceVulkan*>(m_renderDevice)->GetVkDevice();

		vkDestroyPipeline(vkDevice, m_vkPipeline, nullptr);

		vkDestroyPipelineLayout(vkDevice, m_vkPipelineLayout, nullptr);

		vkDestroyDescriptorSetLayout(vkDevice, m_vkDescriptorSetLayout, nullptr);
	}

#if !defined(CR_CONFIG_FINAL)

	void GraphicsPipelineVulkan::RecompilePS(crgfx::IDevice* renderDevice, const crgfx::GraphicsShaderBytecode& graphicsShaderBytecode)
	{
		Deinitialize();
		Initialize(static_cast<crgfx::DeviceVulkan*>(renderDevice), m_pipelineDescriptor, graphicsShaderBytecode, m_vertexDescriptor);
	}

	void ComputePipelineVulkan::RecompilePS(crgfx::IDevice* renderDevice, const crgfx::ComputeShaderBytecode& computeShaderBytecode)
	{
		Deinitialize();
		Initialize(static_cast<crgfx::DeviceVulkan*>(renderDevice), computeShaderBytecode);
	}

	void MeshPipelineVulkan::RecompilePS(crgfx::IDevice* renderDevice, const crgfx::MeshShaderBytecode& meshShaderBytecode)
	{
		Deinitialize();
		Initialize(static_cast<crgfx::DeviceVulkan*>(renderDevice), m_pipelineDescriptor, meshShaderBytecode);
	}

#endif
};