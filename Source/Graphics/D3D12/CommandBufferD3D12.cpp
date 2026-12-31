#include "Graphics/CrRendering_pch.h"

#include "CommandBufferD3D12.h"
#include "DeviceD3D12.h"
#include "PipelineD3D12.h"
#include "TextureD3D12.h"
#include "SamplerD3D12.h"

#include "Graphics/Extensions/CrPIXHeader.h"

#include "Core/CrAlignment.h"
#include "Core/Logging/ICrDebug.h"

namespace crgfx
{
	CommandBufferD3D12::CommandBufferD3D12(crgfx::IDevice* renderDevice, const crgfx::CommandBufferDescriptor& descriptor)
		: crgfx::ICommandBuffer(renderDevice, descriptor)
		, m_primitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST)
		, m_shaderResourceDescriptorHeap(nullptr)
		, m_samplerDescriptorHeap(nullptr)
	{
		crgfx::DeviceD3D12* d3d12RenderDevice = static_cast<crgfx::DeviceD3D12*>(renderDevice);

		D3D12_COMMAND_LIST_TYPE d3d12CommandListType = crd3d::GetD3D12CommandQueueType(descriptor.queueType);

		ID3D12Device* d3dDevice = d3d12RenderDevice->GetD3D12Device();

		d3dDevice->CreateCommandAllocator(d3d12CommandListType, IID_PPV_ARGS(&m_d3d12CommandAllocator));

		d3dDevice->CreateCommandList(0, d3d12CommandListType, m_d3d12CommandAllocator, nullptr, IID_PPV_ARGS(&m_d3d12GraphicsCommandList));

		d3d12RenderDevice->SetD3D12ObjectName(m_d3d12GraphicsCommandList, descriptor.name.c_str());

		m_d3d12GraphicsCommandList->QueryInterface(IID_PPV_ARGS(&m_d3d12GraphicsCommandList7));

		m_d3d12GraphicsCommandList->Close();

		{
			DescriptorHeapDescriptorD3D12 dynamicDescriptorHeapDescriptor;
			dynamicDescriptorHeapDescriptor.name = "Dynamic Descriptor Heap";
			dynamicDescriptorHeapDescriptor.numDescriptors = 16 * 1024;
			dynamicDescriptorHeapDescriptor.type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
			m_dynamicDescriptorStream.Initialize(d3d12RenderDevice, dynamicDescriptorHeapDescriptor);
		}

		{
			DescriptorHeapDescriptorD3D12 shaderResourceShaderVisibleDescriptorHeapDescriptor;
			shaderResourceShaderVisibleDescriptorHeapDescriptor.name = "Shader Resource Shader Visible Streaming Heap";
			shaderResourceShaderVisibleDescriptorHeapDescriptor.numDescriptors = 32 * 1024;
			shaderResourceShaderVisibleDescriptorHeapDescriptor.type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
			shaderResourceShaderVisibleDescriptorHeapDescriptor.flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
			m_shaderResourceShaderVisibleDescriptorStream.Initialize(d3d12RenderDevice, shaderResourceShaderVisibleDescriptorHeapDescriptor);
		}

		{
			DescriptorHeapDescriptorD3D12 samplerShaderVisibleDescriptorHeapDescriptor;
			samplerShaderVisibleDescriptorHeapDescriptor.name = "Sampler Shader Visible Streaming Heap";
			samplerShaderVisibleDescriptorHeapDescriptor.numDescriptors = 2048;
			samplerShaderVisibleDescriptorHeapDescriptor.type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
			samplerShaderVisibleDescriptorHeapDescriptor.flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
			m_samplerShaderVisibleDescriptorStream.Initialize(d3d12RenderDevice, samplerShaderVisibleDescriptorHeapDescriptor);
		}

		m_shaderResourceCPUDescriptors.Initialize(32 * 1024);

		m_samplerCPUDescriptors.Initialize(2048);
	}

	void CommandBufferD3D12::ProcessTextureBarriers
	(
		const crgfx::RenderPassDescriptor::TextureTransitionVector& textures,
		TextureBarrierVectorD3D12& d3d12TextureBarriers
	)
	{
		for (const RenderPassTextureDescriptor& descriptor : textures)
		{
			const crgfx::TextureD3D12* d3d12Texture = static_cast<const crgfx::TextureD3D12*>(descriptor.texture);

			crd3d::TextureBarrierInfoD3D12 sourceTextureBarrierInfo = crd3d::GetD3D12TextureBarrierInfo(descriptor.sourceState);
			crd3d::TextureBarrierInfoD3D12 destinationTextureBarrierInfo = crd3d::GetD3D12TextureBarrierInfo(descriptor.destinationState);

			D3D12_TEXTURE_BARRIER& d3d12TextureBarrier = d3d12TextureBarriers.push_back_uninitialized();
			d3d12TextureBarrier.SyncBefore = sourceTextureBarrierInfo.sync;
			d3d12TextureBarrier.SyncAfter = destinationTextureBarrierInfo.sync;
			d3d12TextureBarrier.AccessBefore = sourceTextureBarrierInfo.access;
			d3d12TextureBarrier.AccessAfter = destinationTextureBarrierInfo.access;
			d3d12TextureBarrier.LayoutBefore = crd3d::GetD3D12BarrierTextureLayout(descriptor.sourceState.layout);
			d3d12TextureBarrier.LayoutAfter = crd3d::GetD3D12BarrierTextureLayout(descriptor.destinationState.layout);
			d3d12TextureBarrier.pResource = d3d12Texture->GetD3D12Resource();
			d3d12TextureBarrier.Subresources.IndexOrFirstMipLevel = descriptor.mipmapStart;
			d3d12TextureBarrier.Subresources.NumMipLevels = min(descriptor.mipmapCount, descriptor.texture->GetMipmapCount());
			d3d12TextureBarrier.Subresources.FirstArraySlice = descriptor.sliceStart;
			d3d12TextureBarrier.Subresources.NumArraySlices = min(descriptor.sliceCount, descriptor.texture->GetSliceCount());
			d3d12TextureBarrier.Subresources.FirstPlane = descriptor.texturePlane;
			d3d12TextureBarrier.Subresources.NumPlanes = 1;
			d3d12TextureBarrier.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE; // TODO Handle discard when we have transient resources
			CrAssertMsg(d3d12TextureBarrier.LayoutBefore != d3d12TextureBarrier.LayoutAfter, "Layouts cannot be the same");
		}
	}

	void CommandBufferD3D12::ProcessBufferBarriers(const crgfx::RenderPassDescriptor::BufferTransitionVector& buffers, BufferBarrierVectorD3D12& d3d12BufferBarriers)
	{
		for (const RenderPassBufferDescriptor& descriptor : buffers)
		{
			const HardwareGPUBufferD3D12* d3d12Buffer = static_cast<const HardwareGPUBufferD3D12*>(descriptor.hardwareBuffer);

			crd3d::BufferBarrierInfoD3D12 sourceBufferBarrierInfo = crd3d::GetD3D12BufferBarrierInfo(descriptor.sourceState, descriptor.sourceShaderStages);
			crd3d::BufferBarrierInfoD3D12 destinationBufferBarrierInfo = crd3d::GetD3D12BufferBarrierInfo(descriptor.destinationState, descriptor.destinationShaderStages);

			D3D12_BUFFER_BARRIER& d3d12BufferBarrier = d3d12BufferBarriers.push_back_uninitialized();
			d3d12BufferBarrier.SyncBefore = sourceBufferBarrierInfo.sync;
			d3d12BufferBarrier.SyncAfter = destinationBufferBarrierInfo.sync;
			d3d12BufferBarrier.AccessBefore = sourceBufferBarrierInfo.access;
			d3d12BufferBarrier.AccessAfter = destinationBufferBarrierInfo.access;
			d3d12BufferBarrier.pResource = d3d12Buffer->GetD3D12Resource();
			d3d12BufferBarrier.Offset = 0;
			d3d12BufferBarrier.Size = d3d12Buffer->GetSizeBytes();
		}
	}

	void CommandBufferD3D12::ProcessRenderTargetBarrier
	(
		const RenderTargetDescriptor& renderTargetDescriptor,
		const crgfx::TextureState& initialState,
		const crgfx::TextureState& finalState,
		TextureBarrierVectorD3D12& d3d12TextureBarriers
	)
	{
		const crgfx::TextureD3D12* d3d12Texture = static_cast<const crgfx::TextureD3D12*>(renderTargetDescriptor.texture);

		crd3d::TextureBarrierInfoD3D12 sourceTextureBarrierInfo = crd3d::GetD3D12TextureBarrierInfo(initialState);
		crd3d::TextureBarrierInfoD3D12 destinationTextureBarrierInfo = crd3d::GetD3D12TextureBarrierInfo(finalState);

		D3D12_TEXTURE_BARRIER d3d12TextureBarrier = {};
		d3d12TextureBarrier.SyncBefore = sourceTextureBarrierInfo.sync;
		d3d12TextureBarrier.SyncAfter = destinationTextureBarrierInfo.sync;
		d3d12TextureBarrier.AccessBefore = sourceTextureBarrierInfo.access;
		d3d12TextureBarrier.AccessAfter = destinationTextureBarrierInfo.access;
		d3d12TextureBarrier.LayoutBefore = crd3d::GetD3D12BarrierTextureLayout(initialState.layout);
		d3d12TextureBarrier.LayoutAfter = crd3d::GetD3D12BarrierTextureLayout(finalState.layout);
		d3d12TextureBarrier.pResource = d3d12Texture->GetD3D12Resource();
		d3d12TextureBarrier.Subresources.IndexOrFirstMipLevel = renderTargetDescriptor.mipmap;
		d3d12TextureBarrier.Subresources.NumMipLevels = 1;
		d3d12TextureBarrier.Subresources.FirstArraySlice = renderTargetDescriptor.slice;
		d3d12TextureBarrier.Subresources.NumArraySlices = 1;
		d3d12TextureBarrier.Subresources.FirstPlane = 0;
		d3d12TextureBarrier.Subresources.NumPlanes = 1;
		d3d12TextureBarrier.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE; // TODO Handle discard when we have transient resources
		CrAssertMsg(d3d12TextureBarrier.LayoutBefore != d3d12TextureBarrier.LayoutAfter, "Layouts cannot be the same");

		d3d12TextureBarriers.push_back(d3d12TextureBarrier);
	}

	void CommandBufferD3D12::BeginRenderPassPS(const crgfx::RenderPassDescriptor& renderPassDescriptor)
	{
		TextureBarrierVectorD3D12 textureBarriers;
		BufferBarrierVectorD3D12 bufferBarriers;

		const RenderTargetDescriptor& depthDescriptor = renderPassDescriptor.depth;

		ProcessTextureBarriers(renderPassDescriptor.beginTextures, textureBarriers);

		ProcessBufferBarriers(renderPassDescriptor.beginBuffers, bufferBarriers);

		for (const RenderTargetDescriptor& renderTargetDescriptor : renderPassDescriptor.color)
		{
			if (renderTargetDescriptor.initialState != renderTargetDescriptor.usageState)
			{
				ProcessRenderTargetBarrier(renderTargetDescriptor, renderTargetDescriptor.initialState, renderTargetDescriptor.usageState, textureBarriers);
			}
		}

		if (depthDescriptor.texture && (depthDescriptor.initialState != depthDescriptor.usageState))
		{
			ProcessRenderTargetBarrier(depthDescriptor, depthDescriptor.initialState, depthDescriptor.usageState, textureBarriers);
		}

		crstl::array<D3D12_BARRIER_GROUP, 3> barrierGroups = {};
		size_t barrierGroupCount = 0;

		if (textureBarriers.size() > 0)
		{
			barrierGroups[barrierGroupCount].Type = D3D12_BARRIER_TYPE_TEXTURE;
			barrierGroups[barrierGroupCount].NumBarriers = (UINT32)textureBarriers.size();
			barrierGroups[barrierGroupCount].pTextureBarriers = textureBarriers.data();
			barrierGroupCount++;
		}

		if (bufferBarriers.size() > 0)
		{
			barrierGroups[barrierGroupCount].Type = D3D12_BARRIER_TYPE_BUFFER;
			barrierGroups[barrierGroupCount].NumBarriers = (UINT32)bufferBarriers.size();
			barrierGroups[barrierGroupCount].pBufferBarriers = bufferBarriers.data();
			barrierGroupCount++;
		}

		if (barrierGroupCount)
		{
			m_d3d12GraphicsCommandList7->Barrier((UINT)barrierGroupCount, barrierGroups.data());
		}

		if (renderPassDescriptor.type == crgfx::RenderPassType::Graphics)
		{
			D3D12_RENDER_PASS_RENDER_TARGET_DESC d3d12RenderTargets[crgfx::MaxRenderTargets] = {};
			D3D12_RENDER_PASS_DEPTH_STENCIL_DESC d3d12DepthStencil = {};

			for (uint32_t i = 0, renderTargetCount = (uint32_t)renderPassDescriptor.color.size(); i < renderTargetCount; ++i)
			{
				const RenderTargetDescriptor& renderTargetDescriptor = renderPassDescriptor.color[i];
				D3D12_RENDER_PASS_RENDER_TARGET_DESC& renderTargetDesc = d3d12RenderTargets[i];
				const crgfx::TextureD3D12* d3d12Texture = static_cast<const crgfx::TextureD3D12*>(renderTargetDescriptor.texture);
				renderTargetDesc.cpuDescriptor = d3d12Texture->GetD3D12RenderTargetView(renderTargetDescriptor.mipmap, renderTargetDescriptor.slice);

				// Render Target Load Operation
				renderTargetDesc.BeginningAccess.Type = crd3d::GetD3D12BeginningAccessType(renderTargetDescriptor.loadOp);
				renderTargetDesc.BeginningAccess.Clear.ClearValue.Format = crd3d::GetDXGIFormat(d3d12Texture->GetFormat());
				store(renderTargetDesc.BeginningAccess.Clear.ClearValue.Color, renderTargetDescriptor.clearColor);

				// Render Target Store Operation
				renderTargetDesc.EndingAccess.Type = crd3d::GetD3D12EndingAccessType(renderTargetDescriptor.storeOp);
			}

			if (depthDescriptor.texture)
			{
				const crgfx::TextureD3D12* d3d12Texture = static_cast<const crgfx::TextureD3D12*>(depthDescriptor.texture);
				d3d12DepthStencil.cpuDescriptor = d3d12Texture->GetD3D12DepthStencilView();

				// Depth Load Operation
				d3d12DepthStencil.DepthBeginningAccess.Type = crd3d::GetD3D12BeginningAccessType(depthDescriptor.loadOp);
				d3d12DepthStencil.DepthBeginningAccess.Clear.ClearValue.Format = crd3d::GetDXGIFormat(d3d12Texture->GetFormat());
				d3d12DepthStencil.DepthBeginningAccess.Clear.ClearValue.DepthStencil.Depth = depthDescriptor.depthClearValue;
				d3d12DepthStencil.DepthBeginningAccess.Clear.ClearValue.DepthStencil.Stencil = depthDescriptor.stencilClearValue;

				// Depth Store Operation
				d3d12DepthStencil.DepthEndingAccess.Type = crd3d::GetD3D12EndingAccessType(depthDescriptor.storeOp);

				// Stencil Load Operation
				d3d12DepthStencil.StencilBeginningAccess.Type = crd3d::GetD3D12BeginningAccessType(depthDescriptor.loadOp);
				d3d12DepthStencil.StencilBeginningAccess.Clear.ClearValue.Format = crd3d::GetDXGIFormat(d3d12Texture->GetFormat());
				d3d12DepthStencil.StencilBeginningAccess.Clear.ClearValue.DepthStencil.Depth = depthDescriptor.depthClearValue;
				d3d12DepthStencil.StencilBeginningAccess.Clear.ClearValue.DepthStencil.Stencil = depthDescriptor.stencilClearValue;

				// Stencil Store Operation
				d3d12DepthStencil.StencilEndingAccess.Type = crd3d::GetD3D12EndingAccessType(depthDescriptor.storeOp);
			}

			m_d3d12GraphicsCommandList->BeginRenderPass
			(
				(UINT)renderPassDescriptor.color.size(),
				d3d12RenderTargets,
				renderPassDescriptor.depth.texture ? &d3d12DepthStencil : nullptr,
				D3D12_RENDER_PASS_FLAG_NONE // TODO Handle flags
			);
		}
	}

	void CommandBufferD3D12::EndRenderPassPS()
	{
		TextureBarrierVectorD3D12 textureBarriers;
		BufferBarrierVectorD3D12 bufferBarriers;
		const crgfx::RenderPassDescriptor& renderPassDescriptor = m_currentState.m_currentRenderPass;

		if (renderPassDescriptor.type == crgfx::RenderPassType::Graphics)
		{
			m_d3d12GraphicsCommandList->EndRenderPass();

			const RenderTargetDescriptor& depthDescriptor = renderPassDescriptor.depth;

			for (const RenderTargetDescriptor& renderTargetDescriptor : renderPassDescriptor.color)
			{
				if (renderTargetDescriptor.usageState != renderTargetDescriptor.finalState)
				{
					ProcessRenderTargetBarrier(renderTargetDescriptor, renderTargetDescriptor.usageState, renderTargetDescriptor.finalState, textureBarriers);
				}
			}

			if (depthDescriptor.texture && (depthDescriptor.usageState != depthDescriptor.finalState))
			{
				ProcessRenderTargetBarrier(depthDescriptor, depthDescriptor.usageState, depthDescriptor.finalState, textureBarriers);
			}
		}

		ProcessTextureBarriers(renderPassDescriptor.endTextures, textureBarriers);

		ProcessBufferBarriers(renderPassDescriptor.endBuffers, bufferBarriers);

		crstl::array<D3D12_BARRIER_GROUP, 3> barrierGroups = {};
		size_t barrierGroupCount = 0;

		if (textureBarriers.size() > 0)
		{
			barrierGroups[barrierGroupCount].Type = D3D12_BARRIER_TYPE_TEXTURE;
			barrierGroups[barrierGroupCount].NumBarriers = (UINT32)textureBarriers.size();
			barrierGroups[barrierGroupCount].pTextureBarriers = textureBarriers.data();
			barrierGroupCount++;
		}

		if (bufferBarriers.size() > 0)
		{
			barrierGroups[barrierGroupCount].Type = D3D12_BARRIER_TYPE_BUFFER;
			barrierGroups[barrierGroupCount].NumBarriers = (UINT32)bufferBarriers.size();
			barrierGroups[barrierGroupCount].pBufferBarriers = bufferBarriers.data();
			barrierGroupCount++;
		}

		if (barrierGroupCount)
		{
			m_d3d12GraphicsCommandList7->Barrier((UINT)barrierGroupCount, barrierGroups.data());
		}
	}

	void CommandBufferD3D12::ResetGPUQueriesPS(const IGPUQueryPool* queryPool, uint32_t start, uint32_t count)
	{
		unused_parameter(queryPool);
		unused_parameter(start);
		unused_parameter(count);
	}

	void CommandBufferD3D12::ResolveGPUQueriesPS(const IGPUQueryPool* queryPool, uint32_t start, uint32_t count)
	{
		const GPUQueryPoolD3D12* d3d12QueryPool = static_cast<const GPUQueryPoolD3D12*>(queryPool);
		const HardwareGPUBufferD3D12* d3d12GPUBuffer = static_cast<const HardwareGPUBufferD3D12*>(d3d12QueryPool->GetResultsBuffer());

		m_d3d12GraphicsCommandList->ResolveQueryData(d3d12QueryPool->GetD3D12QueryHeap(), D3D12_QUERY_TYPE_TIMESTAMP, start, count, d3d12GPUBuffer->GetD3D12Resource(), start * sizeof(uint64_t));
	}

	void CommandBufferD3D12::WriteCBV(const ConstantBufferBinding& binding, D3D12_CPU_DESCRIPTOR_HANDLE& cbvHandle)
	{
		crgfx::DeviceD3D12* d3d12RenderDevice = static_cast<crgfx::DeviceD3D12*>(m_renderDevice);
		const HardwareGPUBufferD3D12* d3d12GPUBuffer = static_cast<const HardwareGPUBufferD3D12*>(binding.buffer);

		// Allocate a single temporary descriptor from the stream. We don't store persistent constant buffer views due to the offset
		crd3d::DescriptorD3D12 cbvDescriptorD3D12 = m_dynamicDescriptorStream.Allocate(1);

		D3D12_CONSTANT_BUFFER_VIEW_DESC cbvDescriptor;
		cbvDescriptor.BufferLocation = d3d12GPUBuffer->GetD3D12Resource()->GetGPUVirtualAddress() + binding.offsetBytes;
		cbvDescriptor.SizeInBytes = CrAlignUp256(binding.sizeBytes); // Align to 256 bytes as required by the spec
		d3d12RenderDevice->GetD3D12Device()->CreateConstantBufferView(&cbvDescriptor, cbvDescriptorD3D12.cpuHandle);

		cbvHandle = cbvDescriptorD3D12.cpuHandle;
	}

	void CommandBufferD3D12::WriteTextureSRV(const TextureBinding& textureBinding, D3D12_CPU_DESCRIPTOR_HANDLE& srvHandle)
	{
		const crgfx::TextureD3D12* d3d12Texture = static_cast<const crgfx::TextureD3D12*>(textureBinding.texture);
		D3D12_CPU_DESCRIPTOR_HANDLE srvDescriptor{};

		if (textureBinding.view == crgfx::TextureView())
		{
			srvDescriptor = d3d12Texture->GetD3D12SRVDescriptor();
		}
		else if (textureBinding.view == crgfx::TextureView(crgfx::TexturePlane::Stencil))
		{
			srvDescriptor = d3d12Texture->GetD3D12StencilSRVDescriptor();
		}
		else
		{
			srvDescriptor = d3d12Texture->GetCustomD3D12View(textureBinding.view);
		}

		CrAssertMsg(srvDescriptor.ptr != (SIZE_T)-1, "Invalid image view");

		srvHandle = srvDescriptor;
	}

	void CommandBufferD3D12::WriteSamplerView(const crgfx::ISampler* sampler, D3D12_CPU_DESCRIPTOR_HANDLE& samplerHandle)
	{
		const crgfx::SamplerD3D12* d3d12Sampler = static_cast<const crgfx::SamplerD3D12*>(sampler);
		samplerHandle = d3d12Sampler->GetD3D12Descriptor();
	}

	void CommandBufferD3D12::WriteRWTextureUAV(const RWTextureBinding& rwTextureBinding, D3D12_CPU_DESCRIPTOR_HANDLE& uavHandle)
	{
		const crgfx::TextureD3D12* d3d12Texture = static_cast<const crgfx::TextureD3D12*>(rwTextureBinding.texture);
		uavHandle = d3d12Texture->GetD3D12UAVDescriptor(rwTextureBinding.mip);
	}

	void CommandBufferD3D12::WriteStorageBufferSRV(const StorageBufferBinding& binding, D3D12_CPU_DESCRIPTOR_HANDLE& srvHandle)
	{
		crgfx::DeviceD3D12* d3d12RenderDevice = static_cast<crgfx::DeviceD3D12*>(m_renderDevice);
		const HardwareGPUBufferD3D12* d3d12GPUBuffer = static_cast<const HardwareGPUBufferD3D12*>(binding.buffer);

		crd3d::DescriptorD3D12 srvDescriptorD3D12 = m_dynamicDescriptorStream.Allocate(1);

		D3D12_SHADER_RESOURCE_VIEW_DESC srvDescriptor = {};
		srvDescriptor.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
		srvDescriptor.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		srvDescriptor.Buffer.NumElements = binding.numElements;
		srvDescriptor.Buffer.FirstElement = binding.offsetBytes / binding.strideBytes;

		if (d3d12GPUBuffer->HasUsage(crgfx::BufferUsage::Byte))
		{
			srvDescriptor.Format = DXGI_FORMAT_R32_TYPELESS;
			srvDescriptor.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
		}
		else
		{
			srvDescriptor.Format = DXGI_FORMAT_UNKNOWN;
			srvDescriptor.Buffer.StructureByteStride = binding.strideBytes;
		}

		d3d12RenderDevice->GetD3D12Device()->CreateShaderResourceView(d3d12GPUBuffer->GetD3D12Resource(), &srvDescriptor, srvDescriptorD3D12.cpuHandle);
		srvHandle = srvDescriptorD3D12.cpuHandle;
	}

	void CommandBufferD3D12::WriteRWStorageBufferUAV(const StorageBufferBinding& binding, D3D12_CPU_DESCRIPTOR_HANDLE& uavHandle)
	{
		crgfx::DeviceD3D12* d3d12RenderDevice = static_cast<crgfx::DeviceD3D12*>(m_renderDevice);
		const HardwareGPUBufferD3D12* d3d12GPUBuffer = static_cast<const HardwareGPUBufferD3D12*>(binding.buffer);

		crd3d::DescriptorD3D12 uavDescriptorD3D12 = m_dynamicDescriptorStream.Allocate(1);

		D3D12_UNORDERED_ACCESS_VIEW_DESC uavDescriptor = {};
		uavDescriptor.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;

		if (d3d12GPUBuffer->HasUsage(crgfx::BufferUsage::Byte))
		{
			uavDescriptor.Format = DXGI_FORMAT_R32_TYPELESS;
			uavDescriptor.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
			uavDescriptor.Buffer.FirstElement = 0;
		}
		else
		{
			uavDescriptor.Format = DXGI_FORMAT_UNKNOWN;
			uavDescriptor.Buffer.FirstElement = binding.offsetBytes / binding.strideBytes;
			uavDescriptor.Buffer.StructureByteStride = binding.strideBytes;
		}

		uavDescriptor.Buffer.NumElements = binding.numElements;

		d3d12RenderDevice->GetD3D12Device()->CreateUnorderedAccessView(d3d12GPUBuffer->GetD3D12Resource(), nullptr, &uavDescriptor, uavDescriptorD3D12.cpuHandle);
		uavHandle = uavDescriptorD3D12.cpuHandle;
	}

	void CommandBufferD3D12::FlushGraphicsMeshCommonRenderState()
	{
		if (m_currentState.m_scissorDirty)
		{
			const crgfx::Rectangle& scissor = m_currentState.m_scissor;
			D3D12_RECT d3d12Rect = { (LONG)scissor.x, (LONG)scissor.y, (LONG)(scissor.x + scissor.width), (LONG)(scissor.y + scissor.height) };
			m_d3d12GraphicsCommandList->RSSetScissorRects(1, &d3d12Rect);
			m_currentState.m_scissorDirty = false;
		}

		if (m_currentState.m_viewportDirty)
		{
			const crgfx::Viewport& viewport = m_currentState.m_viewport;

			D3D12_VIEWPORT d3d12Viewport =
			{
				viewport.x,
				viewport.y,
				viewport.width,
				viewport.height,
				viewport.minDepth,
				viewport.maxDepth
			};

			m_d3d12GraphicsCommandList->RSSetViewports(1, &d3d12Viewport);

			m_currentState.m_viewportDirty = false;
		}

		if (m_currentState.m_stencilRefDirty)
		{
			m_d3d12GraphicsCommandList->OMSetStencilRef(m_currentState.m_stencilRef);
			m_currentState.m_stencilRefDirty = false;
		}
	}

	void CommandBufferD3D12::FlushGraphicsRenderStatePS()
	{
		const GraphicsPipelineD3D12* d3d12GraphicsPipeline = static_cast<const GraphicsPipelineD3D12*>(m_currentState.m_graphicsPipeline);

		if (m_currentState.m_indexBufferDirty)
		{
			const HardwareGPUBufferD3D12* d3d12GPUBuffer = static_cast<const HardwareGPUBufferD3D12*>(m_currentState.m_indexBuffer);
			ID3D12Resource* d3d12Resource = d3d12GPUBuffer->GetD3D12Resource();

			D3D12_INDEX_BUFFER_VIEW d3d12IndexBufferView;
			d3d12IndexBufferView.BufferLocation = d3d12Resource->GetGPUVirtualAddress() + m_currentState.m_indexBufferOffset;
			d3d12IndexBufferView.SizeInBytes = m_currentState.m_indexBufferSize;
			d3d12IndexBufferView.Format = crd3d::GetDXGIFormat(m_currentState.m_indexBufferFormat);

			m_d3d12GraphicsCommandList->IASetIndexBuffer(&d3d12IndexBufferView);
			m_currentState.m_indexBufferDirty = false;
		}

		if (m_currentState.m_vertexBufferDirty)
		{
			if (d3d12GraphicsPipeline->GetVertexStreamCount() > 0)
			{
				D3D12_VERTEX_BUFFER_VIEW d3d12Views[crgfx::MaxVertexStreams];

				uint32_t usedVertexStreamCount = d3d12GraphicsPipeline->GetVertexStreamCount();

				for (uint32_t streamId = 0; streamId < usedVertexStreamCount; ++streamId)
				{
					const VertexBufferBinding& binding = m_currentState.m_vertexBuffers[streamId];
					const HardwareGPUBufferD3D12* d3d12GPUBuffer = static_cast<const HardwareGPUBufferD3D12*>(binding.vertexBuffer);
					ID3D12Resource* d3d12Resource = d3d12GPUBuffer->GetD3D12Resource();
					d3d12Views[streamId].BufferLocation = d3d12Resource->GetGPUVirtualAddress() + binding.offset;
					d3d12Views[streamId].SizeInBytes = binding.vertexCount * binding.stride;
					d3d12Views[streamId].StrideInBytes = binding.stride;
				}

				m_d3d12GraphicsCommandList->IASetVertexBuffers(0, usedVertexStreamCount, d3d12Views);
			}

			m_currentState.m_vertexBufferDirty = false;
		}

		FlushGraphicsMeshCommonRenderState();

		const GraphicsPipelineD3D12* d3dGraphicsPipeline = static_cast<const GraphicsPipelineD3D12*>(m_currentState.m_graphicsPipeline);

		if (m_currentState.m_graphicsPipelineDirty)
		{
			m_d3d12GraphicsCommandList->SetPipelineState(d3dGraphicsPipeline->GetD3D12PipelineState());
			m_d3d12GraphicsCommandList->SetGraphicsRootSignature(d3dGraphicsPipeline->GetD3D12RootSignature()); // TODO Cache

			D3D12_PRIMITIVE_TOPOLOGY primitiveTopology = d3dGraphicsPipeline->GetD3D12PrimitiveTopologyType();
			if (m_primitiveTopology != primitiveTopology)
			{
				m_d3d12GraphicsCommandList->IASetPrimitiveTopology(primitiveTopology);
				m_primitiveTopology = primitiveTopology;
			}

			m_currentState.m_graphicsPipelineDirty = false;
		}

		const ShaderBindingLayout& bindingLayout = d3dGraphicsPipeline->GetBindingLayout();

		// Samplers go in a different descriptor heap
		uint32_t totalShaderResourceCount = bindingLayout.GetTotalResourceCount() - bindingLayout.GetSamplerCount();
		uint32_t totalSamplerCount = bindingLayout.GetSamplerCount();

		// Allocate the necessary number of descriptors and take note of the start of the tables to start offsetting based on the binding number
		crd3d::DescriptorD3D12 shaderResourceShaderVisibleTableStart = m_shaderResourceShaderVisibleDescriptorStream.Allocate(totalShaderResourceCount);
		crd3d::DescriptorD3D12 samplerShaderVisibleTableStart = m_samplerShaderVisibleDescriptorStream.Allocate(totalSamplerCount);

		uint32_t shaderResourceDescriptorSize = m_shaderResourceShaderVisibleDescriptorStream.GetDescriptorHeap().GetDescriptorStride();
		uint32_t samplerDescriptorSize = m_samplerShaderVisibleDescriptorStream.GetDescriptorHeap().GetDescriptorStride();

		uint32_t cbvCount[crgfx::ShaderStage::GraphicsStageCount] = {};
		uint32_t srvCount[crgfx::ShaderStage::GraphicsStageCount] = {};
		uint32_t uavCount[crgfx::ShaderStage::GraphicsStageCount] = {};
		uint32_t samplerCount[crgfx::ShaderStage::GraphicsStageCount] = {};

		// TODO Precompute in some way
		for (crgfx::ShaderStage::T shaderStage = crgfx::ShaderStage::Vertex; shaderStage < crgfx::ShaderStage::GraphicsStageCount; ++shaderStage)
		{
			cbvCount[shaderStage] = bindingLayout.GetConstantBufferCount(shaderStage);
			srvCount[shaderStage] = bindingLayout.GetTextureCount(shaderStage) + bindingLayout.GetStorageBufferCount(shaderStage);
			uavCount[shaderStage] = bindingLayout.GetRWTextureCount(shaderStage) + bindingLayout.GetRWStorageBufferCount(shaderStage);
			samplerCount[shaderStage] = bindingLayout.GetSamplerCount(shaderStage);
		}

		// Handle non-shader-visible tables
		size_t cbvOffsets[crgfx::ShaderStage::GraphicsStageCount] = {};
		size_t srvOffsets[crgfx::ShaderStage::GraphicsStageCount] = {};
		size_t uavOffsets[crgfx::ShaderStage::GraphicsStageCount] = {};
		size_t samplerOffsets[crgfx::ShaderStage::GraphicsStageCount] = {};

		size_t shaderResourceOffset = m_shaderResourceCPUDescriptors.Allocate(totalShaderResourceCount);
		size_t samplerOffset = m_samplerCPUDescriptors.Allocate(totalSamplerCount);

		cbvOffsets[crgfx::ShaderStage::Vertex] = shaderResourceOffset; shaderResourceOffset += cbvCount[crgfx::ShaderStage::Vertex];
		srvOffsets[crgfx::ShaderStage::Vertex] = shaderResourceOffset; shaderResourceOffset += srvCount[crgfx::ShaderStage::Vertex];
		uavOffsets[crgfx::ShaderStage::Vertex] = shaderResourceOffset; shaderResourceOffset += uavCount[crgfx::ShaderStage::Vertex];

		cbvOffsets[crgfx::ShaderStage::Pixel] = shaderResourceOffset; shaderResourceOffset += cbvCount[crgfx::ShaderStage::Pixel];
		srvOffsets[crgfx::ShaderStage::Pixel] = shaderResourceOffset; shaderResourceOffset += srvCount[crgfx::ShaderStage::Pixel];
		uavOffsets[crgfx::ShaderStage::Pixel] = shaderResourceOffset; shaderResourceOffset += uavCount[crgfx::ShaderStage::Pixel];

		samplerOffsets[crgfx::ShaderStage::Vertex] = samplerOffset; samplerOffset += samplerCount[crgfx::ShaderStage::Vertex];
		samplerOffsets[crgfx::ShaderStage::Pixel] = samplerOffset;

		bindingLayout.ForEachConstantBuffer([=](crgfx::ShaderStage::T stage, ConstantBuffers::T id, bindpoint_t bindPoint)
		{
			WriteCBV(m_currentState.m_constantBuffers[id], m_shaderResourceCPUDescriptors[cbvOffsets[stage] + bindPoint]);
		});

		bindingLayout.ForEachSampler([=](crgfx::ShaderStage::T stage, Samplers::T id, bindpoint_t bindPoint)
		{
			WriteSamplerView(m_currentState.m_samplers[id], m_samplerCPUDescriptors[samplerOffsets[stage] + bindPoint]);
		});

		bindingLayout.ForEachTexture([=](crgfx::ShaderStage::T stage, Textures::T id, bindpoint_t bindPoint)
		{
			WriteTextureSRV(m_currentState.m_textures[id], m_shaderResourceCPUDescriptors[srvOffsets[stage] + bindPoint]);
		});

		bindingLayout.ForEachRWTexture([=](crgfx::ShaderStage::T stage, RWTextures::T id, bindpoint_t bindPoint)
		{
			WriteRWTextureUAV(m_currentState.m_rwTextures[id], m_shaderResourceCPUDescriptors[uavOffsets[stage] + bindPoint]);
		});

		bindingLayout.ForEachStorageBuffer([=](crgfx::ShaderStage::T stage, StorageBuffers::T id, bindpoint_t bindPoint)
		{
			WriteStorageBufferSRV(m_currentState.m_storageBuffers[id], m_shaderResourceCPUDescriptors[srvOffsets[stage] + bindPoint]);
		});

		bindingLayout.ForEachRWStorageBuffer([=](crgfx::ShaderStage::T stage, RWStorageBuffers::T id, bindpoint_t bindPoint)
		{
			WriteRWStorageBufferUAV(m_currentState.m_rwStorageBuffers[id], m_shaderResourceCPUDescriptors[uavOffsets[stage] + bindPoint]);
		});

		// Bind shader visible heaps to the command buffer
		ID3D12DescriptorHeap* shaderResourceShaderVisibleDescriptorHeap = m_shaderResourceShaderVisibleDescriptorStream.GetDescriptorHeap().GetD3D12DescriptorHeap();
		ID3D12DescriptorHeap* samplerShaderVisibleDescriptorHeap = m_samplerShaderVisibleDescriptorStream.GetDescriptorHeap().GetD3D12DescriptorHeap();

		if (m_shaderResourceDescriptorHeap != shaderResourceShaderVisibleDescriptorHeap || m_samplerDescriptorHeap != samplerShaderVisibleDescriptorHeap)
		{
			// One of CBV_SRV_UAV and one of samplers
			ID3D12DescriptorHeap* descriptorHeaps[] = { shaderResourceShaderVisibleDescriptorHeap, samplerShaderVisibleDescriptorHeap };
			m_d3d12GraphicsCommandList->SetDescriptorHeaps(2, descriptorHeaps);

			m_shaderResourceDescriptorHeap = shaderResourceShaderVisibleDescriptorHeap;
			m_samplerDescriptorHeap = samplerShaderVisibleDescriptorHeap;
		}

		// Handle shader-visible tables
		crd3d::DescriptorD3D12 cbvShaderVisibleTables[crgfx::ShaderStage::GraphicsStageCount] = {};
		crd3d::DescriptorD3D12 srvShaderVisibleTables[crgfx::ShaderStage::GraphicsStageCount] = {};
		crd3d::DescriptorD3D12 uavShaderVisibleTables[crgfx::ShaderStage::GraphicsStageCount] = {};
		crd3d::DescriptorD3D12 samplerShaderVisibleTables[crgfx::ShaderStage::GraphicsStageCount] = {};

		crd3d::DescriptorD3D12 shaderResourceShaderVisibleOffset = shaderResourceShaderVisibleTableStart;
		cbvShaderVisibleTables[crgfx::ShaderStage::Vertex] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += cbvCount[crgfx::ShaderStage::Vertex] * shaderResourceDescriptorSize;
		srvShaderVisibleTables[crgfx::ShaderStage::Vertex] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += srvCount[crgfx::ShaderStage::Vertex] * shaderResourceDescriptorSize;
		uavShaderVisibleTables[crgfx::ShaderStage::Vertex] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += uavCount[crgfx::ShaderStage::Vertex] * shaderResourceDescriptorSize;

		cbvShaderVisibleTables[crgfx::ShaderStage::Pixel] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += cbvCount[crgfx::ShaderStage::Pixel] * shaderResourceDescriptorSize;
		srvShaderVisibleTables[crgfx::ShaderStage::Pixel] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += srvCount[crgfx::ShaderStage::Pixel] * shaderResourceDescriptorSize;
		uavShaderVisibleTables[crgfx::ShaderStage::Pixel] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += uavCount[crgfx::ShaderStage::Pixel] * shaderResourceDescriptorSize;

		crd3d::DescriptorD3D12 samplerShaderVisibleOffset = samplerShaderVisibleTableStart;
		samplerShaderVisibleTables[crgfx::ShaderStage::Vertex] = samplerShaderVisibleOffset; samplerShaderVisibleOffset += samplerCount[crgfx::ShaderStage::Vertex] * samplerDescriptorSize;
		samplerShaderVisibleTables[crgfx::ShaderStage::Pixel] = samplerShaderVisibleOffset;

		// Vertex shader resources
		if (cbvCount[crgfx::ShaderStage::Vertex])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(0, cbvShaderVisibleTables[crgfx::ShaderStage::Vertex].gpuHandle);
		}

		if (srvCount[crgfx::ShaderStage::Vertex])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(1, srvShaderVisibleTables[crgfx::ShaderStage::Vertex].gpuHandle);
		}

		if (uavCount[crgfx::ShaderStage::Vertex])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(2, uavShaderVisibleTables[crgfx::ShaderStage::Vertex].gpuHandle);
		}

		if (samplerCount[crgfx::ShaderStage::Vertex])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(3, samplerShaderVisibleTables[crgfx::ShaderStage::Vertex].gpuHandle);
		}

		// Pixel shader resources

		if (cbvCount[crgfx::ShaderStage::Pixel])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(4, cbvShaderVisibleTables[crgfx::ShaderStage::Pixel].gpuHandle);
		}

		if (srvCount[crgfx::ShaderStage::Pixel])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(5, srvShaderVisibleTables[crgfx::ShaderStage::Pixel].gpuHandle);
		}

		if (uavCount[crgfx::ShaderStage::Pixel])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(6, uavShaderVisibleTables[crgfx::ShaderStage::Pixel].gpuHandle);
		}

		if (samplerCount[crgfx::ShaderStage::Pixel])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(7, samplerShaderVisibleTables[crgfx::ShaderStage::Pixel].gpuHandle);
		}
	}

	void CommandBufferD3D12::FlushComputeRenderStatePS()
	{
		const ComputePipelineD3D12* d3dComputePipeline = static_cast<const ComputePipelineD3D12*>(m_currentState.m_computePipeline);

		if (m_currentState.m_computePipelineDirty)
		{
			m_d3d12GraphicsCommandList->SetPipelineState(d3dComputePipeline->GetD3D12PipelineState());
			m_d3d12GraphicsCommandList->SetComputeRootSignature(d3dComputePipeline->GetD3D12RootSignature()); // TODO Cache
			m_currentState.m_computePipelineDirty = false;
		}

		const ShaderBindingLayout& bindingLayout = d3dComputePipeline->GetBindingLayout();

		// Samplers go in a different descriptor heap
		uint32_t shaderResourceCount = bindingLayout.GetTotalResourceCount() - bindingLayout.GetSamplerCount();
		uint32_t samplerCount = bindingLayout.GetSamplerCount();

		uint32_t constantBufferCount = bindingLayout.GetConstantBufferCount();
		uint32_t storageBufferCount = bindingLayout.GetStorageBufferCount();
		uint32_t textureCount = bindingLayout.GetTextureCount();

		// Allocate the necessary number of descriptors and take note of the start of the tables to start offsetting based on the binding number
		crd3d::DescriptorD3D12 shaderResourceShaderVisibleTableStart = m_shaderResourceShaderVisibleDescriptorStream.Allocate(shaderResourceCount);
		crd3d::DescriptorD3D12 samplerShaderVisibleTableStart = m_samplerShaderVisibleDescriptorStream.Allocate(samplerCount);

		uint32_t shaderResourceDescriptorSize = m_shaderResourceShaderVisibleDescriptorStream.GetDescriptorHeap().GetDescriptorStride();

		size_t shaderResourceOffset = m_shaderResourceCPUDescriptors.Allocate(shaderResourceCount);
		size_t samplerOffset = m_samplerCPUDescriptors.Allocate(samplerCount);

		size_t cbvOffset = shaderResourceOffset; shaderResourceOffset += constantBufferCount;
		size_t srvOffset = shaderResourceOffset; shaderResourceOffset += (textureCount + storageBufferCount);
		size_t uavOffset = shaderResourceOffset;

		bindingLayout.ForEachConstantBuffer([&](crgfx::ShaderStage::T, ConstantBuffers::T id, bindpoint_t bindPoint)
		{
			WriteCBV(m_currentState.m_constantBuffers[id], m_shaderResourceCPUDescriptors[cbvOffset + bindPoint]);
		});

		bindingLayout.ForEachSampler([&](crgfx::ShaderStage::T, Samplers::T id, bindpoint_t bindPoint)
		{
			WriteSamplerView(m_currentState.m_samplers[id], m_samplerCPUDescriptors[samplerOffset + bindPoint]);
		});

		bindingLayout.ForEachTexture([&](crgfx::ShaderStage::T, Textures::T id, bindpoint_t bindPoint)
		{
			WriteTextureSRV(m_currentState.m_textures[id], m_shaderResourceCPUDescriptors[srvOffset + bindPoint]);
		});

		bindingLayout.ForEachRWTexture([&](crgfx::ShaderStage::T, RWTextures::T id, bindpoint_t bindPoint)
		{
			WriteRWTextureUAV(m_currentState.m_rwTextures[id], m_shaderResourceCPUDescriptors[uavOffset + bindPoint]);
		});

		bindingLayout.ForEachStorageBuffer([&](crgfx::ShaderStage::T, StorageBuffers::T id, bindpoint_t bindPoint)
		{
			WriteStorageBufferSRV(m_currentState.m_storageBuffers[id], m_shaderResourceCPUDescriptors[srvOffset + bindPoint]);
		});

		bindingLayout.ForEachRWStorageBuffer([&](crgfx::ShaderStage::T, RWStorageBuffers::T id, bindpoint_t bindPoint)
		{
			WriteRWStorageBufferUAV(m_currentState.m_rwStorageBuffers[id], m_shaderResourceCPUDescriptors[uavOffset + bindPoint]);
		});

		// Bind shader visible heaps to the command buffer
		ID3D12DescriptorHeap* shaderResourceShaderVisibleDescriptorHeap = m_shaderResourceShaderVisibleDescriptorStream.GetDescriptorHeap().GetD3D12DescriptorHeap();
		ID3D12DescriptorHeap* samplerShaderVisibleDescriptorHeap = m_samplerShaderVisibleDescriptorStream.GetDescriptorHeap().GetD3D12DescriptorHeap();

		if (m_shaderResourceDescriptorHeap != shaderResourceShaderVisibleDescriptorHeap || m_samplerDescriptorHeap != samplerShaderVisibleDescriptorHeap)
		{
			// One of CBV_SRV_UAV and one of samplers
			ID3D12DescriptorHeap* descriptorHeaps[] = { shaderResourceShaderVisibleDescriptorHeap, samplerShaderVisibleDescriptorHeap };
			m_d3d12GraphicsCommandList->SetDescriptorHeaps(2, descriptorHeaps);

			m_shaderResourceDescriptorHeap = shaderResourceShaderVisibleDescriptorHeap;
			m_samplerDescriptorHeap = samplerShaderVisibleDescriptorHeap;
		}

		// Handle shader-visible tables
		crd3d::DescriptorD3D12 shaderResourceShaderVisibleOffset = shaderResourceShaderVisibleTableStart;
		crd3d::DescriptorD3D12 cbvShaderVisibleTable = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += constantBufferCount * shaderResourceDescriptorSize;
		crd3d::DescriptorD3D12 srvShaderVisibleTable = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += (textureCount + storageBufferCount) * shaderResourceDescriptorSize;
		crd3d::DescriptorD3D12 uavShaderVisibleTable = shaderResourceShaderVisibleOffset;
		crd3d::DescriptorD3D12 samplerShaderVisibleTable = samplerShaderVisibleTableStart;

		// Compute shader resources
		m_d3d12GraphicsCommandList->SetComputeRootDescriptorTable(0, cbvShaderVisibleTable.gpuHandle);
		m_d3d12GraphicsCommandList->SetComputeRootDescriptorTable(1, srvShaderVisibleTable.gpuHandle);
		m_d3d12GraphicsCommandList->SetComputeRootDescriptorTable(2, uavShaderVisibleTable.gpuHandle);
		m_d3d12GraphicsCommandList->SetComputeRootDescriptorTable(3, samplerShaderVisibleTable.gpuHandle);
	}

	void CommandBufferD3D12::FlushMeshRenderStatePS()
	{
		const MeshPipelineD3D12* d3d12MeshPipeline = static_cast<const MeshPipelineD3D12*>(m_currentState.m_meshPipeline);

		FlushGraphicsMeshCommonRenderState();

		if (m_currentState.m_meshPipelineDirty)
		{
			m_d3d12GraphicsCommandList->SetPipelineState(d3d12MeshPipeline->GetD3D12PipelineState());
			m_d3d12GraphicsCommandList->SetGraphicsRootSignature(d3d12MeshPipeline->GetD3D12RootSignature()); // TODO Cache
			m_currentState.m_meshPipelineDirty = false;
		}

		const ShaderBindingLayout& bindingLayout = d3d12MeshPipeline->GetBindingLayout();

		// Samplers go in a different descriptor heap
		uint32_t totalShaderResourceCount = bindingLayout.GetTotalResourceCount() - bindingLayout.GetSamplerCount();
		uint32_t totalSamplerCount = bindingLayout.GetSamplerCount();

		// Allocate the necessary number of descriptors and take note of the start of the tables to start offsetting based on the binding number
		crd3d::DescriptorD3D12 shaderResourceShaderVisibleTableStart = m_shaderResourceShaderVisibleDescriptorStream.Allocate(totalShaderResourceCount);
		crd3d::DescriptorD3D12 samplerShaderVisibleTableStart = m_samplerShaderVisibleDescriptorStream.Allocate(totalSamplerCount);

		uint32_t shaderResourceDescriptorSize = m_shaderResourceShaderVisibleDescriptorStream.GetDescriptorHeap().GetDescriptorStride();
		uint32_t samplerDescriptorSize = m_samplerShaderVisibleDescriptorStream.GetDescriptorHeap().GetDescriptorStride();

		uint32_t cbvCount[crgfx::ShaderStage::MeshStageCount] = {};
		uint32_t srvCount[crgfx::ShaderStage::MeshStageCount] = {};
		uint32_t uavCount[crgfx::ShaderStage::MeshStageCount] = {};
		uint32_t samplerCount[crgfx::ShaderStage::MeshStageCount] = {};

		crgfx::ShaderStage::T orderedStages[crgfx::ShaderStage::MeshStageCount] = { crgfx::ShaderStage::Mesh, crgfx::ShaderStage::Pixel, crgfx::ShaderStage::Amplification };

		// TODO Precompute in some way
		for (uint32_t i = 0; i < crgfx::ShaderStage::MeshStageCount; ++i)
		{
			crgfx::ShaderStage::T shaderStage = orderedStages[i];
			cbvCount[i] = bindingLayout.GetConstantBufferCount(shaderStage);
			srvCount[i] = bindingLayout.GetTextureCount(shaderStage) + bindingLayout.GetStorageBufferCount(shaderStage);
			uavCount[i] = bindingLayout.GetRWTextureCount(shaderStage) + bindingLayout.GetRWStorageBufferCount(shaderStage);
			samplerCount[i] = bindingLayout.GetSamplerCount(shaderStage);
		}

		// Handle non-shader-visible tables
		size_t cbvOffsets[crgfx::ShaderStage::MeshStageCount] = {};
		size_t srvOffsets[crgfx::ShaderStage::MeshStageCount] = {};
		size_t uavOffsets[crgfx::ShaderStage::MeshStageCount] = {};
		size_t samplerOffsets[crgfx::ShaderStage::MeshStageCount] = {};

		size_t shaderResourceOffset = m_shaderResourceCPUDescriptors.Allocate(totalShaderResourceCount);
		size_t samplerOffset = m_samplerCPUDescriptors.Allocate(totalSamplerCount);

		const uint32_t meshShaderEntry = 0;
		const uint32_t pixelShaderEntry = 1;

		cbvOffsets[meshShaderEntry] = shaderResourceOffset; shaderResourceOffset += cbvCount[meshShaderEntry];
		srvOffsets[meshShaderEntry] = shaderResourceOffset; shaderResourceOffset += srvCount[meshShaderEntry];
		uavOffsets[meshShaderEntry] = shaderResourceOffset; shaderResourceOffset += uavCount[meshShaderEntry];

		cbvOffsets[pixelShaderEntry] = shaderResourceOffset; shaderResourceOffset += cbvCount[pixelShaderEntry];
		srvOffsets[pixelShaderEntry] = shaderResourceOffset; shaderResourceOffset += srvCount[pixelShaderEntry];
		uavOffsets[pixelShaderEntry] = shaderResourceOffset; shaderResourceOffset += uavCount[pixelShaderEntry];

		samplerOffsets[meshShaderEntry] = samplerOffset; samplerOffset += samplerCount[meshShaderEntry];
		samplerOffsets[pixelShaderEntry] = samplerOffset;

		bindingLayout.ForEachConstantBuffer([=](crgfx::ShaderStage::T stage, ConstantBuffers::T id, bindpoint_t bindPoint)
		{
			uint32_t index = stage == crgfx::ShaderStage::Mesh ? 0 : 1; // TODO REWORK
			WriteCBV(m_currentState.m_constantBuffers[id], m_shaderResourceCPUDescriptors[cbvOffsets[index] + bindPoint]);
		});

		bindingLayout.ForEachSampler([=](crgfx::ShaderStage::T stage, Samplers::T id, bindpoint_t bindPoint)
		{
			uint32_t index = stage == crgfx::ShaderStage::Mesh ? 0 : 1; // TODO REWORK
			WriteSamplerView(m_currentState.m_samplers[id], m_samplerCPUDescriptors[samplerOffsets[index] + bindPoint]);
		});

		bindingLayout.ForEachTexture([=](crgfx::ShaderStage::T stage, Textures::T id, bindpoint_t bindPoint)
		{
			uint32_t index = stage == crgfx::ShaderStage::Mesh ? 0 : 1; // TODO REWORK
			WriteTextureSRV(m_currentState.m_textures[id], m_shaderResourceCPUDescriptors[srvOffsets[index] + bindPoint]);
		});

		bindingLayout.ForEachRWTexture([=](crgfx::ShaderStage::T stage, RWTextures::T id, bindpoint_t bindPoint)
		{
			uint32_t index = stage == crgfx::ShaderStage::Mesh ? 0 : 1; // TODO REWORK
			WriteRWTextureUAV(m_currentState.m_rwTextures[id], m_shaderResourceCPUDescriptors[uavOffsets[index] + bindPoint]);
		});

		bindingLayout.ForEachStorageBuffer([=](crgfx::ShaderStage::T stage, StorageBuffers::T id, bindpoint_t bindPoint)
		{
			uint32_t index = stage == crgfx::ShaderStage::Mesh ? 0 : 1; // TODO REWORK
			WriteStorageBufferSRV(m_currentState.m_storageBuffers[id], m_shaderResourceCPUDescriptors[srvOffsets[index] + bindPoint]);
		});

		bindingLayout.ForEachRWStorageBuffer([=](crgfx::ShaderStage::T stage, RWStorageBuffers::T id, bindpoint_t bindPoint)
		{
			uint32_t index = stage == crgfx::ShaderStage::Mesh ? 0 : 1; // TODO REWORK
			WriteRWStorageBufferUAV(m_currentState.m_rwStorageBuffers[id], m_shaderResourceCPUDescriptors[uavOffsets[index] + bindPoint]);
		});

		// Bind shader visible heaps to the command buffer
		ID3D12DescriptorHeap* shaderResourceShaderVisibleDescriptorHeap = m_shaderResourceShaderVisibleDescriptorStream.GetDescriptorHeap().GetD3D12DescriptorHeap();
		ID3D12DescriptorHeap* samplerShaderVisibleDescriptorHeap = m_samplerShaderVisibleDescriptorStream.GetDescriptorHeap().GetD3D12DescriptorHeap();

		if (m_shaderResourceDescriptorHeap != shaderResourceShaderVisibleDescriptorHeap || m_samplerDescriptorHeap != samplerShaderVisibleDescriptorHeap)
		{
			// One of CBV_SRV_UAV and one of samplers
			ID3D12DescriptorHeap* descriptorHeaps[] = { shaderResourceShaderVisibleDescriptorHeap, samplerShaderVisibleDescriptorHeap };
			m_d3d12GraphicsCommandList->SetDescriptorHeaps(2, descriptorHeaps);

			m_shaderResourceDescriptorHeap = shaderResourceShaderVisibleDescriptorHeap;
			m_samplerDescriptorHeap = samplerShaderVisibleDescriptorHeap;
		}

		// Handle shader-visible tables
		crd3d::DescriptorD3D12 cbvShaderVisibleTables[crgfx::ShaderStage::MeshStageCount] = {};
		crd3d::DescriptorD3D12 srvShaderVisibleTables[crgfx::ShaderStage::MeshStageCount] = {};
		crd3d::DescriptorD3D12 uavShaderVisibleTables[crgfx::ShaderStage::MeshStageCount] = {};
		crd3d::DescriptorD3D12 samplerShaderVisibleTables[crgfx::ShaderStage::MeshStageCount] = {};

		crd3d::DescriptorD3D12 shaderResourceShaderVisibleOffset = shaderResourceShaderVisibleTableStart;
		cbvShaderVisibleTables[meshShaderEntry] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += cbvCount[meshShaderEntry] * shaderResourceDescriptorSize;
		srvShaderVisibleTables[meshShaderEntry] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += srvCount[meshShaderEntry] * shaderResourceDescriptorSize;
		uavShaderVisibleTables[meshShaderEntry] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += uavCount[meshShaderEntry] * shaderResourceDescriptorSize;

		cbvShaderVisibleTables[pixelShaderEntry] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += cbvCount[pixelShaderEntry] * shaderResourceDescriptorSize;
		srvShaderVisibleTables[pixelShaderEntry] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += srvCount[pixelShaderEntry] * shaderResourceDescriptorSize;
		uavShaderVisibleTables[pixelShaderEntry] = shaderResourceShaderVisibleOffset; shaderResourceShaderVisibleOffset += uavCount[pixelShaderEntry] * shaderResourceDescriptorSize;

		crd3d::DescriptorD3D12 samplerShaderVisibleOffset = samplerShaderVisibleTableStart;
		samplerShaderVisibleTables[meshShaderEntry] = samplerShaderVisibleOffset; samplerShaderVisibleOffset += samplerCount[meshShaderEntry] * samplerDescriptorSize;
		samplerShaderVisibleTables[pixelShaderEntry] = samplerShaderVisibleOffset;

		// Vertex shader resources
		if (cbvCount[meshShaderEntry])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(0, cbvShaderVisibleTables[meshShaderEntry].gpuHandle);
		}

		if (srvCount[meshShaderEntry])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(1, srvShaderVisibleTables[meshShaderEntry].gpuHandle);
		}

		if (uavCount[meshShaderEntry])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(2, uavShaderVisibleTables[meshShaderEntry].gpuHandle);
		}

		if (samplerCount[meshShaderEntry])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(3, samplerShaderVisibleTables[meshShaderEntry].gpuHandle);
		}

		// Pixel shader resources

		if (cbvCount[pixelShaderEntry])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(4, cbvShaderVisibleTables[pixelShaderEntry].gpuHandle);
		}

		if (srvCount[pixelShaderEntry])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(5, srvShaderVisibleTables[pixelShaderEntry].gpuHandle);
		}

		if (uavCount[pixelShaderEntry])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(6, uavShaderVisibleTables[pixelShaderEntry].gpuHandle);
		}

		if (samplerCount[pixelShaderEntry])
		{
			m_d3d12GraphicsCommandList->SetGraphicsRootDescriptorTable(7, samplerShaderVisibleTables[pixelShaderEntry].gpuHandle);
		}
	}

	void CommandBufferD3D12::BeginPS()
	{
		m_d3d12CommandAllocator->Reset();
		m_d3d12GraphicsCommandList->Reset(m_d3d12CommandAllocator, nullptr);

		m_shaderResourceShaderVisibleDescriptorStream.Reset();
		m_samplerShaderVisibleDescriptorStream.Reset();

		m_dynamicDescriptorStream.Reset();

		m_shaderResourceCPUDescriptors.Reset();
		m_samplerCPUDescriptors.Reset();

		m_shaderResourceDescriptorHeap = nullptr;
		m_samplerDescriptorHeap = nullptr;

		m_primitiveTopology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
	}

	void CommandBufferD3D12::ClearRenderTargetPS(const crgfx::ITexture* renderTarget, const float4& color, uint32_t mip, uint32_t slice, uint32_t mipCount, uint32_t sliceCount)
	{
		unused_parameter(renderTarget);
		unused_parameter(color);
		unused_parameter(mip);
		unused_parameter(slice);
		unused_parameter(mipCount);
		unused_parameter(sliceCount);
	}

	void CommandBufferD3D12::DrawIndirectPS(const IHardwareGPUBuffer* indirectBuffer, uint32_t offset, uint32_t count)
	{
		ID3D12CommandSignature* commandSignature = static_cast<const crgfx::DeviceD3D12*>(m_renderDevice)->GetD3D12DrawIndirectCommandSignature();
		ID3D12Resource* resource = static_cast<const HardwareGPUBufferD3D12*>(indirectBuffer)->GetD3D12Resource();
		m_d3d12GraphicsCommandList->ExecuteIndirect(commandSignature, count, resource, offset, nullptr, 0);
	}

	void CommandBufferD3D12::DrawIndexedIndirectPS(const IHardwareGPUBuffer* indirectBuffer, uint32_t offset, uint32_t count)
	{
		ID3D12CommandSignature* commandSignature = static_cast<const crgfx::DeviceD3D12*>(m_renderDevice)->GetD3D12DrawIndexedIndirectCommandSignature();
		ID3D12Resource* resource = static_cast<const HardwareGPUBufferD3D12*>(indirectBuffer)->GetD3D12Resource();
		m_d3d12GraphicsCommandList->ExecuteIndirect(commandSignature, count, resource, offset, nullptr, 0);
	}

	void CommandBufferD3D12::DispatchIndirectPS(const IHardwareGPUBuffer* indirectBuffer, uint32_t offset)
	{
		ID3D12CommandSignature* commandSignature = static_cast<const crgfx::DeviceD3D12*>(m_renderDevice)->GetD3D12DispatchIndirectCommandSignature();
		ID3D12Resource* resource = static_cast<const HardwareGPUBufferD3D12*>(indirectBuffer)->GetD3D12Resource();
		m_d3d12GraphicsCommandList->ExecuteIndirect(commandSignature, 1, resource, offset, nullptr, 0);
	}

	void CommandBufferD3D12::DispatchMeshPS(uint32_t threadGroupCountX, uint32_t threadGroupCountY, uint32_t threadGroupCountZ)
	{
		m_d3d12GraphicsCommandList->DispatchMesh(threadGroupCountX, threadGroupCountY, threadGroupCountZ);
	}

	void CommandBufferD3D12::BeginDebugEventPS(const char* eventName, const float4& color)
	{
		float4 color255 = color * 255.0f;
		BYTE r = (BYTE)(color255.r);
		BYTE g = (BYTE)(color255.g);
		BYTE b = (BYTE)(color255.b);

		PIXBeginEvent(m_d3d12GraphicsCommandList, PIX_COLOR(r, g, b), eventName);
	}

	void CommandBufferD3D12::EndDebugEventPS()
	{
		PIXEndEvent(m_d3d12GraphicsCommandList);
	}

	void CommandBufferD3D12::InsertDebugMarkerPS(const char* markerName, const float4& color)
	{
		float4 color255 = color * 255.0f;
		BYTE r = (BYTE)(color255.r);
		BYTE g = (BYTE)(color255.g);
		BYTE b = (BYTE)(color255.b);

		PIXSetMarker(m_d3d12GraphicsCommandList, PIX_COLOR(r, g, b), markerName);
	}

	void CommandBufferD3D12::EndPS()
	{
		m_d3d12GraphicsCommandList->Close();

		ID3D12Device* d3d12Device = static_cast<crgfx::DeviceD3D12*>(m_renderDevice)->GetD3D12Device();

		// Copy shader resource descriptors
		{
			CrCommandBufferAssertMsg(m_shaderResourceCPUDescriptors.Size() == m_shaderResourceShaderVisibleDescriptorStream.GetNumDescriptors(), "Didn't allocate same descriptors");

			D3D12_CPU_DESCRIPTOR_HANDLE shaderResourceShaderVisibleHeap = m_shaderResourceShaderVisibleDescriptorStream.GetDescriptorHeap().GetHeapStartCPU();
			uint32_t shaderResourceDescriptorStride = m_shaderResourceShaderVisibleDescriptorStream.GetDescriptorHeap().GetDescriptorStride();

			for (uint32_t i = 0; i < m_shaderResourceCPUDescriptors.Size(); ++i)
			{
				D3D12_CPU_DESCRIPTOR_HANDLE shaderVisibleDescriptor = shaderResourceShaderVisibleHeap;
				shaderVisibleDescriptor.ptr += i * shaderResourceDescriptorStride;

				d3d12Device->CopyDescriptorsSimple(1, shaderVisibleDescriptor, m_shaderResourceCPUDescriptors[i], D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
			}
		}

		{
			CrCommandBufferAssertMsg(m_samplerCPUDescriptors.Size() == m_samplerShaderVisibleDescriptorStream.GetNumDescriptors(), "Didn't allocate same descriptors");

			D3D12_CPU_DESCRIPTOR_HANDLE samplerShaderVisibleHeap = m_samplerShaderVisibleDescriptorStream.GetDescriptorHeap().GetHeapStartCPU();
			uint32_t samplerDescriptorStride = m_samplerShaderVisibleDescriptorStream.GetDescriptorHeap().GetDescriptorStride();

			for (uint32_t i = 0; i < m_samplerCPUDescriptors.Size(); ++i)
			{
				D3D12_CPU_DESCRIPTOR_HANDLE shaderVisibleDescriptor = samplerShaderVisibleHeap;
				shaderVisibleDescriptor.ptr += i * samplerDescriptorStride;

				d3d12Device->CopyDescriptorsSimple(1, shaderVisibleDescriptor, m_samplerCPUDescriptors[i], D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
			}
		}
	}
};