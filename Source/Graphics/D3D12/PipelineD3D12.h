#pragma once

#include "Graphics/IPipeline.h"

namespace crgfx
{
	class DeviceD3D12;

	class GraphicsPipelineD3D12 final : public IGraphicsPipeline
	{
	public:

		GraphicsPipelineD3D12(crgfx::DeviceD3D12* d3d12RenderDevice, const GraphicsPipelineDescriptor& pipelineDescriptor, const crgfx::GraphicsShaderBytecode& graphicsShaderBytecode, const VertexDescriptor& vertexDescriptor);

		~GraphicsPipelineD3D12();

		ID3D12PipelineState* GetD3D12PipelineState() const { return m_d3d12PipelineState; }

		ID3D12RootSignature* GetD3D12RootSignature() const { return m_d3d12RootSignature; }

		D3D12_PRIMITIVE_TOPOLOGY GetD3D12PrimitiveTopologyType() const { return m_d3d12PrimitiveTopology; }

#if !defined(CR_CONFIG_FINAL)

		virtual void RecompilePS(crgfx::IDevice* renderDevice, const crgfx::GraphicsShaderBytecode& graphicsShaderBytecode) override;

#endif

	private:

		void Initialize(crgfx::DeviceD3D12* d3d12RenderDevice, const GraphicsPipelineDescriptor& pipelineDescriptor, const crgfx::GraphicsShaderBytecode& graphicsShaderBytecode, const VertexDescriptor& vertexDescriptor);

		void Deinitialize();

		D3D12_PRIMITIVE_TOPOLOGY m_d3d12PrimitiveTopology;

		ID3D12RootSignature* m_d3d12RootSignature;

		ID3D12PipelineState* m_d3d12PipelineState;
	};

	class ComputePipelineD3D12 final : public IComputePipeline
	{
	public:

		ComputePipelineD3D12(crgfx::DeviceD3D12* d3d12RenderDevice, const crgfx::ComputeShaderBytecode& computeShaderBytecode);

		~ComputePipelineD3D12();

		ID3D12PipelineState* GetD3D12PipelineState() const { return m_d3d12PipelineState; }

		ID3D12RootSignature* GetD3D12RootSignature() const { return m_d3d12RootSignature; }

#if !defined(CR_CONFIG_FINAL)

		virtual void RecompilePS(IDevice* renderDevice, const ComputeShaderBytecode& computeShaderBytecode) override;

#endif

	private:

		void Initialize(DeviceD3D12* d3d12RenderDevice, const ComputeShaderBytecode& computeShaderBytecode);

		void Deinitialize();

		ID3D12RootSignature* m_d3d12RootSignature;

		ID3D12PipelineState* m_d3d12PipelineState;
	};

	class MeshPipelineD3D12 final : public IMeshPipeline
	{
	public:

		MeshPipelineD3D12(DeviceD3D12* d3d12RenderDevice, const MeshPipelineDescriptor& pipelineDescriptor, const MeshShaderBytecode& meshShaderBytecode);

		~MeshPipelineD3D12();

		ID3D12PipelineState* GetD3D12PipelineState() const { return m_d3d12PipelineState; }

		ID3D12RootSignature* GetD3D12RootSignature() const { return m_d3d12RootSignature; }

#if !defined(CR_CONFIG_FINAL)

		virtual void RecompilePS(IDevice* renderDevice, const MeshShaderBytecode& meshShaderBytecode) override;

#endif

	private:

		void Initialize(DeviceD3D12* d3d12RenderDevice, const MeshPipelineDescriptor& pipelineDescriptor, const MeshShaderBytecode& meshShaderBytecode);

		void Deinitialize();

		ID3D12RootSignature* m_d3d12RootSignature;

		ID3D12PipelineState* m_d3d12PipelineState;
	};
};