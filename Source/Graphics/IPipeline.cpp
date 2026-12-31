#include "Graphics/CrRendering_pch.h"

#include "Graphics/IPipeline.h"
#include "Graphics/IShader.h"
#include "Graphics/VertexDescriptor.h"

crgfx::RenderTargetBlendDescriptor CrStandardPipelineStates::OpaqueBlend
{
	crgfx::BlendFactor::One,
	crgfx::BlendFactor::One,
	crgfx::BlendFactor::One,
	crgfx::BlendFactor::One,
	crgfx::ColorWriteComponent::All,
	crgfx::BlendOp::Add,
	crgfx::BlendOp::Add,
	false
};

crgfx::RenderTargetBlendDescriptor CrStandardPipelineStates::AlphaBlend
{
	crgfx::BlendFactor::SrcAlpha,
	crgfx::BlendFactor::OneMinusSrcAlpha,
	crgfx::BlendFactor::One,
	crgfx::BlendFactor::Zero,
	crgfx::ColorWriteComponent::All,
	crgfx::BlendOp::Add,
	crgfx::BlendOp::Add,
	true
};

namespace crgfx
{
	IGraphicsPipeline::IGraphicsPipeline(crgfx::IDevice* renderDevice, const GraphicsPipelineDescriptor& pipelineDescriptor, const VertexDescriptor& vertexDescriptor)
		: GPUAutoDeletable(renderDevice)
#if !defined(CR_CONFIG_FINAL)
		, m_pipelineDescriptor(pipelineDescriptor)
		, m_vertexDescriptor(vertexDescriptor)
#endif
	{
		m_usedVertexStreamCount = vertexDescriptor.GetStreamCount();
	}

	IGraphicsPipeline::~IGraphicsPipeline() {}

#if !defined(CR_CONFIG_FINAL)

	void IGraphicsPipeline::Recompile(crgfx::IDevice* renderDevice, const crgfx::GraphicsShaderBytecode& graphicsShaderBytecode)
	{
		RecompilePS(renderDevice, graphicsShaderBytecode);
	}

#endif

	IComputePipeline::IComputePipeline(crgfx::IDevice* renderDevice, const crgfx::ComputeShaderBytecode& computeShaderBytecode) : GPUAutoDeletable(renderDevice)
	{
		const CrShaderReflectionHeader& reflection = computeShaderBytecode.GetBytecode()->GetReflection();
		m_threadGroupSizeX = reflection.threadGroupSizeX;
		m_threadGroupSizeY = reflection.threadGroupSizeY;
		m_threadGroupSizeZ = reflection.threadGroupSizeZ;
	}

	IComputePipeline::~IComputePipeline() {}

	IMeshPipeline::IMeshPipeline(crgfx::IDevice* renderDevice, const MeshPipelineDescriptor& pipelineDescriptor, const MeshShaderBytecode& meshShaderBytecode) : GPUAutoDeletable(renderDevice)
#if !defined(CR_CONFIG_FINAL)
		, m_pipelineDescriptor(pipelineDescriptor)
#endif
	{
		for (const ShaderBytecodeHandle& bytecode : meshShaderBytecode.GetBytecodes())
		{
			if (bytecode->GetShaderStage() == ShaderStage::Mesh)
			{
				const CrShaderReflectionHeader& reflection = bytecode->GetReflection();
				m_threadGroupSizeX = reflection.threadGroupSizeX;
				m_threadGroupSizeY = reflection.threadGroupSizeY;
				m_threadGroupSizeZ = reflection.threadGroupSizeZ;
				break;
			}
		}
	}

#if !defined(CR_CONFIG_FINAL)

	void IComputePipeline::Recompile(crgfx::IDevice* renderDevice, const crgfx::ComputeShaderBytecode& computeShaderBytecode)
	{
		RecompilePS(renderDevice, computeShaderBytecode);
	}

#endif
};