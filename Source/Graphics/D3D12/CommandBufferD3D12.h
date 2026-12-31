#pragma once

#include "Graphics/ICommandBuffer.h"
#include "Graphics/CrGraphics.h"
#include "GPUBufferD3D12.h"
#include "GPUQueryPoolD3D12.h"
#include "DescriptorHeapD3D12.h"
#include "CrD3D12.h"

#include "Core/CrMacros.h"

namespace crgfx
{
	class TextureD3D12;

	typedef crstl::fixed_vector<D3D12_TEXTURE_BARRIER, crgfx::RenderPassDescriptor::MaxTransitionCount + crgfx::MaxRenderTargets> TextureBarrierVectorD3D12;
	typedef crstl::fixed_vector<D3D12_BUFFER_BARRIER, crgfx::RenderPassDescriptor::MaxTransitionCount> BufferBarrierVectorD3D12;

	class CommandBufferD3D12 final : public ICommandBuffer
	{
	public:

		CommandBufferD3D12(crgfx::IDevice* renderDevice, const crgfx::CommandBufferDescriptor& descriptor);

		ID3D12GraphicsCommandList4* GetD3D12CommandList() const { return m_d3d12GraphicsCommandList; }

		ID3D12GraphicsCommandList7* GetD3D12CommandList7() const { return m_d3d12GraphicsCommandList7; }

	private:

		virtual void BeginPS() override;

		virtual void EndPS() override;

		virtual void ClearRenderTargetPS(const crgfx::ITexture* renderTarget, const float4& color, uint32_t mip, uint32_t slice, uint32_t mipCount, uint32_t sliceCount) override;

		virtual void DrawPS(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) override;

		virtual void DrawIndexedPS(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, uint32_t vertexOffset, uint32_t firstInstance) override;

		virtual void DispatchPS(uint32_t threadGroupCountX, uint32_t threadGroupCountY, uint32_t threadGroupCountZ) override;

		virtual void DrawIndirectPS(const IHardwareGPUBuffer* indirectBuffer, uint32_t offset, uint32_t count) override;

		virtual void DrawIndexedIndirectPS(const IHardwareGPUBuffer* indirectBuffer, uint32_t offset, uint32_t count) override;

		virtual void DispatchIndirectPS(const IHardwareGPUBuffer* indirectBuffer, uint32_t offset) override;

		virtual void DispatchMeshPS(uint32_t threadGroupCountX, uint32_t threadGroupCountY, uint32_t threadGroupCountZ) override;

		virtual void BeginDebugEventPS(const char* eventName, const float4& color) override;

		virtual void EndDebugEventPS() override;

		virtual void InsertDebugMarkerPS(const char* markerName, const float4& color) override;

		virtual void BeginTimestampQueryPS(const IGPUQueryPool* queryPool, CrGPUQueryID query) override;

		virtual void EndTimestampQueryPS(const IGPUQueryPool* queryPool, CrGPUQueryID query) override;

		virtual void ResetGPUQueriesPS(const IGPUQueryPool* queryPool, uint32_t start, uint32_t count) override;

		virtual void ResolveGPUQueriesPS(const IGPUQueryPool* queryPool, uint32_t start, uint32_t count) override;

		virtual void FlushGraphicsRenderStatePS() override;

		virtual void FlushComputeRenderStatePS() override;

		virtual void FlushMeshRenderStatePS() override;

		virtual void BeginRenderPassPS(const crgfx::RenderPassDescriptor& renderPassDescriptor) override;

		virtual void EndRenderPassPS() override;

		void ProcessTextureBarriers(const crgfx::RenderPassDescriptor::TextureTransitionVector& textures, TextureBarrierVectorD3D12& d3d12TextureBarriers);

		void ProcessBufferBarriers(const crgfx::RenderPassDescriptor::BufferTransitionVector& buffers, BufferBarrierVectorD3D12& d3d12BufferBarriers);

		void ProcessRenderTargetBarrier
		(
			const RenderTargetDescriptor& renderTargetDescriptor,
			const crgfx::TextureState& initialState,
			const crgfx::TextureState& finalState,
			TextureBarrierVectorD3D12& textureBarriers
		);

		void WriteCBV(const ConstantBufferBinding& binding, D3D12_CPU_DESCRIPTOR_HANDLE& cpuDescriptorHandle);

		void WriteTextureSRV(const TextureBinding& textureBinding, D3D12_CPU_DESCRIPTOR_HANDLE& srvHandle);

		void WriteSamplerView(const crgfx::ISampler* sampler, D3D12_CPU_DESCRIPTOR_HANDLE& samplerHandle);

		void WriteRWTextureUAV(const RWTextureBinding& rwTextureBinding, D3D12_CPU_DESCRIPTOR_HANDLE& uavHandle);

		void WriteStorageBufferSRV(const StorageBufferBinding& binding, D3D12_CPU_DESCRIPTOR_HANDLE& srvHandle);

		void WriteRWStorageBufferUAV(const StorageBufferBinding& binding, D3D12_CPU_DESCRIPTOR_HANDLE& uavHandle);

		// Graphics and Mesh pipelines share state like viewport, scissor or stencil ref so extract it here
		void FlushGraphicsMeshCommonRenderState();

		D3D12_PRIMITIVE_TOPOLOGY m_primitiveTopology;

		DescriptorStreamD3D12 m_shaderResourceShaderVisibleDescriptorStream;

		DescriptorStreamD3D12 m_samplerShaderVisibleDescriptorStream;

		// Allocate dynamic descriptors from here. This typically applies to buffers
		DescriptorStreamD3D12 m_dynamicDescriptorStream;

		// Descriptors used for this command buffer before submitting. They are a copy of either the static descriptor coming from a resource (samplers, textures, RW textures)
		// or a dynamic descriptor generated for buffers via an offset
		CPUDescriptorScratchD3D12 m_shaderResourceCPUDescriptors;

		CPUDescriptorScratchD3D12 m_samplerCPUDescriptors;

		ID3D12DescriptorHeap* m_shaderResourceDescriptorHeap;

		ID3D12DescriptorHeap* m_samplerDescriptorHeap;

		ID3D12CommandAllocator* m_d3d12CommandAllocator;

		ID3D12GraphicsCommandList6* m_d3d12GraphicsCommandList;

		ID3D12GraphicsCommandList7* m_d3d12GraphicsCommandList7;
	};

	inline void CommandBufferD3D12::DrawPS(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance)
	{
		m_d3d12GraphicsCommandList->DrawInstanced(vertexCount, instanceCount, firstVertex, firstInstance);
	}

	inline void CommandBufferD3D12::DrawIndexedPS(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, uint32_t vertexOffset, uint32_t firstInstance)
	{
		m_d3d12GraphicsCommandList->DrawIndexedInstanced(indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
	}

	inline void CommandBufferD3D12::DispatchPS(uint32_t threadGroupCountX, uint32_t threadGroupCountY, uint32_t threadGroupCountZ)
	{
		m_d3d12GraphicsCommandList->Dispatch(threadGroupCountX, threadGroupCountY, threadGroupCountZ);
	}

	inline void CommandBufferD3D12::BeginTimestampQueryPS(const IGPUQueryPool* queryPool, CrGPUQueryID query)
	{
		const GPUQueryPoolD3D12* d3d12QueryPool = static_cast<const GPUQueryPoolD3D12*>(queryPool);
		m_d3d12GraphicsCommandList->EndQuery(d3d12QueryPool->GetD3D12QueryHeap(), D3D12_QUERY_TYPE_TIMESTAMP, query.id);
	}

	inline void CommandBufferD3D12::EndTimestampQueryPS(const IGPUQueryPool* queryPool, CrGPUQueryID query)
	{
		BeginTimestampQueryPS(queryPool, query);
	}
};