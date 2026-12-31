#include "Graphics/CrRendering_pch.h"

#include "GraphicsSystemD3D12.h"
#include "DeviceD3D12.h"
#include "CommandBufferD3D12.h"
#include "TextureD3D12.h"
#include "SamplerD3D12.h"
#include "SwapchainD3D12.h"
#include "GPUBufferD3D12.h"
#include "GPUSynchronizationD3D12.h"
#include "PipelineD3D12.h"
#include "CrD3D12.h"

#include "Core/CrMacros.h"

#include "GeneratedShaders/BuiltinShaders.h"

#if defined(CR_PLATFORM_WINDOWS)
#define USE_AGILITY_SDK
#endif

#if defined(USE_AGILITY_SDK)

// Let the application know we want to look for the Agility SDK
// https://devblogs.microsoft.com/directx/gettingstarted-dx12agility/#parametersa
extern "C" { __declspec(dllexport) extern const UINT D3D12SDKVersion = 614; }

extern "C" { __declspec(dllexport) extern const char* D3D12SDKPath = ".\\D3D12\\"; }

#endif

// Good documentation regarding how to create the device can be found here
// https://walbourn.github.io/anatomy-of-direct3d-12-create-device/

const char* GetD3DFeatureLevelString(D3D_FEATURE_LEVEL featureLevel)
{
	switch (featureLevel)
	{
		case D3D_FEATURE_LEVEL_12_0: return "12.0";
		case D3D_FEATURE_LEVEL_12_1: return "12.1";
		case D3D_FEATURE_LEVEL_12_2: return "12.2";
		default: return "";
	}
}

namespace crgfx
{
	DeviceD3D12::DeviceD3D12(IGraphicsSystem* renderSystem, const DeviceDescriptor& descriptor) : IDevice(renderSystem, descriptor)
	{
		GraphicsSystemD3D12* d3d12RenderSystem = static_cast<GraphicsSystemD3D12*>(renderSystem);
		IDXGIFactory4* dxgiFactory4 = d3d12RenderSystem->GetDXGIFactory4();

		struct PriorityKey
		{
			uint64_t deviceMemory = 0;
			uint32_t priority = 0;

			bool operator < (const PriorityKey& other)
			{
				return (deviceMemory < other.deviceMemory) ? true : (priority < other.priority) ? true : false;
			}
		};

		struct SelectedDevice
		{
			PriorityKey priorityKey;
			IDXGIAdapter1* dxgiAdapter = nullptr;
			DXGI_ADAPTER_DESC3 descriptor;
		};

		SelectedDevice maxPriorityDevice;
		SelectedDevice maxPriorityPreferredDevice;

		crgfx::GraphicsVendor::T preferredVendor = descriptor.preferredVendor;

		IDXGIAdapter1* dxgiAdapter1 = nullptr;
		IDXGIAdapter2* dxgiAdapter2 = nullptr;
		IDXGIAdapter4* dxgiAdapter4 = nullptr;

		for (UINT i = 0; dxgiFactory4->EnumAdapters1(i, &dxgiAdapter1) != DXGI_ERROR_NOT_FOUND; ++i)
		{
			// Provide a union here as they are incremental
			union
			{
				DXGI_ADAPTER_DESC1 adapterDescriptor1;
				DXGI_ADAPTER_DESC2 adapterDescriptor2;
				DXGI_ADAPTER_DESC3 adapterDescriptor3 = {};
			};

			if (dxgiAdapter1->QueryInterface(IID_PPV_ARGS(&dxgiAdapter4)) == S_OK)
			{
				dxgiAdapter4->GetDesc3(&adapterDescriptor3);
			}
			else if (dxgiAdapter1->QueryInterface(IID_PPV_ARGS(&dxgiAdapter2)) == S_OK)
			{
				dxgiAdapter2->GetDesc2(&adapterDescriptor2);
			}
			else
			{
				dxgiAdapter1->GetDesc1(&adapterDescriptor1);
			}

			crgfx::GraphicsVendor::T graphicsVendor = crgfx::GraphicsVendor::FromVendorID(adapterDescriptor3.VendorId);

			bool isSoftwareRenderer = adapterDescriptor3.Flags & DXGI_ADAPTER_FLAG3_SOFTWARE;

			PriorityKey priorityKey;
			priorityKey.priority |= !isSoftwareRenderer ? 1u << 31u : 0u;
			priorityKey.deviceMemory = adapterDescriptor3.DedicatedVideoMemory;

			if (maxPriorityDevice.priorityKey < priorityKey)
			{
				maxPriorityDevice.priorityKey = priorityKey;
				maxPriorityDevice.dxgiAdapter = dxgiAdapter1;
				maxPriorityDevice.descriptor = adapterDescriptor3;
			}

			if (graphicsVendor == preferredVendor)
			{
				if (maxPriorityPreferredDevice.priorityKey < priorityKey)
				{
					maxPriorityPreferredDevice.priorityKey = priorityKey;
					maxPriorityPreferredDevice.dxgiAdapter = dxgiAdapter1;
					maxPriorityPreferredDevice.descriptor = adapterDescriptor3;
				}
			}
		}

		DXGI_ADAPTER_DESC3 adapterDescriptor = {};

		if (maxPriorityPreferredDevice.dxgiAdapter != nullptr)
		{
			m_dxgiAdapter = maxPriorityPreferredDevice.dxgiAdapter;
			adapterDescriptor = maxPriorityPreferredDevice.descriptor;
		}
		else
		{
			m_dxgiAdapter = maxPriorityDevice.dxgiAdapter;
			adapterDescriptor = maxPriorityDevice.descriptor;
		}

		HRESULT hResult = S_OK;

		if (D3D12CreateDevice(m_dxgiAdapter, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&m_d3d12Device)) != S_OK)
		{
			CrAssertMsg(false, "Unable to create device");
		}

		CrAssertMsg(m_d3d12Device != nullptr, "Error creating D3D12 device");

		D3D_FEATURE_LEVEL supportedFeatureLevels[] =
		{
			D3D_FEATURE_LEVEL_12_2,
			D3D_FEATURE_LEVEL_12_1,
			D3D_FEATURE_LEVEL_12_0
		};

		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device1));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device2));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device3));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device4));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device5));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device6));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device7));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device8));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device9));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device10));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device11));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device12));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device13));
		m_d3d12Device->QueryInterface(IID_PPV_ARGS(&m_d3d12Device14));

		D3D12_FEATURE_DATA_FEATURE_LEVELS featureLevels = {};
		featureLevels.NumFeatureLevels = (UINT)crstl::array_size(supportedFeatureLevels);
		featureLevels.pFeatureLevelsRequested = supportedFeatureLevels;
		m_d3d12Device->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &featureLevels, sizeof(featureLevels));

#if defined(USE_AGILITY_SDK)

		bool usingAgility = false;

		CrFixedPath agilityPath;

		HMODULE hModule = GetModuleHandle(L"D3D12Core.dll");
		if (hModule)
		{
			TCHAR dllPath[260];
			GetModuleFileName(hModule, dllPath, 260);
			agilityPath.append_convert(dllPath);
		}

		usingAgility = agilityPath != "D3D12Core.dll";

#endif

		// Parse render device properties
		m_deviceProperties.vendor = crgfx::GraphicsVendor::FromVendorID(adapterDescriptor.VendorId);
		m_deviceProperties.graphicsApiDisplay.append_sprintf("%s %s", crgfx::GraphicsApi::ToString(m_deviceProperties.graphicsApi), GetD3DFeatureLevelString(featureLevels.MaxSupportedFeatureLevel));

#if defined(USE_AGILITY_SDK)
		if (usingAgility)
		{
			m_deviceProperties.graphicsApiDisplay.append_sprintf(", Agility SDK %i", D3D12SDKVersion);
		}
#endif

		m_deviceProperties.description.append_convert<wchar_t>(adapterDescriptor.Description);
		m_deviceProperties.gpuMemoryBytes = adapterDescriptor.DedicatedVideoMemory;

		// Check architecture
		D3D12_FEATURE_DATA_ARCHITECTURE d3d12Architecture;
		d3d12Architecture.NodeIndex = 0;
		if (m_d3d12Device->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE, &d3d12Architecture, sizeof(d3d12Architecture)) == S_OK)
		{
			m_deviceProperties.isUMA = d3d12Architecture.UMA;
		}

		D3D12_FEATURE_DATA_D3D12_OPTIONS d3d12Options = {};
		if (m_d3d12Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &d3d12Options, sizeof(d3d12Options)) == S_OK)
		{
			m_deviceProperties.features.conservativeRasterization = d3d12Options.ConservativeRasterizationTier >= D3D12_CONSERVATIVE_RASTERIZATION_TIER_1;
		}

		D3D12_FEATURE_DATA_D3D12_OPTIONS5 d3d12Options5 = {};
		if (m_d3d12Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &d3d12Options5, sizeof(d3d12Options5)) == S_OK)
		{
			m_deviceProperties.features.raytracing = d3d12Options5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_0;
		}

		D3D12_FEATURE_DATA_D3D12_OPTIONS6 d3d12Options6 = {};
		if (m_d3d12Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6, &d3d12Options6, sizeof(d3d12Options6)) == S_OK)
		{
		}

		D3D12_FEATURE_DATA_D3D12_OPTIONS7 d3d12Options7 = {};
		if (m_d3d12Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &d3d12Options7, sizeof(d3d12Options7)) == S_OK)
		{
			m_deviceProperties.features.meshShaders = d3d12Options7.MeshShaderTier >= D3D12_MESH_SHADER_TIER_1;
		}

		D3D12_FEATURE_DATA_D3D12_OPTIONS12 d3d12Options12 = {};
		if (m_d3d12Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &d3d12Options12, sizeof(d3d12Options12)) == S_OK)
		{
			CrAssertMsg(d3d12Options12.EnhancedBarriersSupported, "Enhanced barriers are a requirement for D3D12");

			m_deviceProperties.features.textureFormatCasting = d3d12Options12.RelaxedFormatCastingSupported;
		}

		D3D12_COMMAND_QUEUE_DESC queueDesc = {};
		queueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
		queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		hResult = m_d3d12Device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_d3d12GraphicsCommandQueue));
		CrAssertMsg(SUCCEEDED(hResult), "Error creating command queue");

		if (crgfx::GetIsValidationEnabled())
		{
			ID3D12InfoQueue* d3d12InfoQueue = NULL;
			if (SUCCEEDED(m_d3d12Device->QueryInterface(__uuidof(ID3D12InfoQueue), (void**)&d3d12InfoQueue)))
			{
				d3d12InfoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, true);
				d3d12InfoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, true);
				//d3d12InfoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_WARNING, true);

				D3D12_MESSAGE_ID blockedIds[] =
				{
					D3D12_MESSAGE_ID_RESOURCE_BARRIER_MISMATCHING_COMMAND_LIST_TYPE, // https://stackoverflow.com/questions/69805245/directx-12-application-is-crashing-in-windows-11
				};

				D3D12_INFO_QUEUE_FILTER filter = {};
				filter.DenyList.pIDList = blockedIds;
				filter.DenyList.NumIDs = sizeof_array(blockedIds);
				d3d12InfoQueue->AddRetrievalFilterEntries(&filter);
				d3d12InfoQueue->AddStorageFilterEntries(&filter);
				d3d12InfoQueue->Release();
			}
		}

		// Descriptor pool for render target views
		{
			DescriptorHeapDescriptorD3D12 rtvDescriptorHeapDescriptor;
			rtvDescriptorHeapDescriptor.name = "RTV Descriptor Heap";
			rtvDescriptorHeapDescriptor.numDescriptors = 1024;
			rtvDescriptorHeapDescriptor.type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
			m_rtvPool.Initialize(this, rtvDescriptorHeapDescriptor);
		}

		// Descriptor pool for depth stencil views
		{
			DescriptorHeapDescriptorD3D12 dsvDescriptorHeapDescriptor;
			dsvDescriptorHeapDescriptor.name = "DSV Descriptor Heap";
			dsvDescriptorHeapDescriptor.numDescriptors = 512;
			dsvDescriptorHeapDescriptor.type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
			m_dsvPool.Initialize(this, dsvDescriptorHeapDescriptor);
		}

		// Descriptor pool for samplers
		{
			DescriptorHeapDescriptorD3D12 samplerDescriptorHeapDescriptor;
			samplerDescriptorHeapDescriptor.name = "Sampler Descriptor Heap";
			samplerDescriptorHeapDescriptor.numDescriptors = 2048;
			samplerDescriptorHeapDescriptor.type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
			m_samplerPool.Initialize(this, samplerDescriptorHeapDescriptor);
		}

		// Descriptor pool for shader resources
		{
			DescriptorHeapDescriptorD3D12 shaderResourceDescriptorHeapDescriptor;
			shaderResourceDescriptorHeapDescriptor.name = "Shader Resource Heap";
			shaderResourceDescriptorHeapDescriptor.numDescriptors = 16384;
			shaderResourceDescriptorHeapDescriptor.type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
			m_shaderResourcePool.Initialize(this, shaderResourceDescriptorHeapDescriptor);
		}

		// Create root signatures

		const ShaderBytecodeHandle& graphicsRootSignatureBytecode = renderSystem->GetBuiltinShaderBytecode(CrBuiltinShaders::RootSignatureGraphics);
		hResult = m_d3d12Device->CreateRootSignature(0, graphicsRootSignatureBytecode->GetBytecode().data(), graphicsRootSignatureBytecode->GetBytecode().size(),
			__uuidof(ID3D12RootSignature), (void**)&m_d3d12GraphicsRootSignature);
		CrAssertMsg(SUCCEEDED(hResult), "Error creating graphics root signature");

		const ShaderBytecodeHandle& computeRootSignatureBytecode = renderSystem->GetBuiltinShaderBytecode(CrBuiltinShaders::RootSignatureCompute);
		hResult = m_d3d12Device->CreateRootSignature(0, computeRootSignatureBytecode->GetBytecode().data(), computeRootSignatureBytecode->GetBytecode().size(),
			__uuidof(ID3D12RootSignature), (void**)&m_d3d12ComputeRootSignature);
		CrAssertMsg(SUCCEEDED(hResult), "Error creating compute root signature");

		if (m_deviceProperties.features.meshShaders)
		{
			const ShaderBytecodeHandle& meshRootSignatureBytecode = renderSystem->GetBuiltinShaderBytecode(CrBuiltinShaders::RootSignatureMesh);
			hResult = m_d3d12Device->CreateRootSignature(0, meshRootSignatureBytecode->GetBytecode().data(), meshRootSignatureBytecode->GetBytecode().size(),
				__uuidof(ID3D12RootSignature), (void**)&m_d3d12MeshRootSignature);
			CrAssertMsg(SUCCEEDED(hResult), "Error creating mesh root signature");
		}

		// Create command signatures

		// DrawIndirect
		{
			D3D12_INDIRECT_ARGUMENT_DESC indirectArgument;
			indirectArgument.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;

			D3D12_COMMAND_SIGNATURE_DESC commandSignatureDescriptor = {};
			commandSignatureDescriptor.ByteStride = sizeof(D3D12_DRAW_ARGUMENTS);
			commandSignatureDescriptor.NumArgumentDescs = 1;
			commandSignatureDescriptor.pArgumentDescs = &indirectArgument;

			hResult = m_d3d12Device->CreateCommandSignature(&commandSignatureDescriptor, nullptr, __uuidof(ID3D12CommandSignature), (void**)&m_d3d12DrawIndirectCommandSignature);
			CrAssertMsg(hResult == S_OK, "Error creating command signature");
		}

		// DrawIndexedIndirect
		{
			D3D12_INDIRECT_ARGUMENT_DESC indirectArgument;
			indirectArgument.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;

			D3D12_COMMAND_SIGNATURE_DESC commandSignatureDescriptor = {};
			commandSignatureDescriptor.ByteStride = sizeof(D3D12_DRAW_INDEXED_ARGUMENTS);
			commandSignatureDescriptor.NumArgumentDescs = 1;
			commandSignatureDescriptor.pArgumentDescs = &indirectArgument;

			hResult = m_d3d12Device->CreateCommandSignature(&commandSignatureDescriptor, nullptr, __uuidof(ID3D12CommandSignature), (void**)&m_d3d12DrawIndexedIndirectCommandSignature);
			CrAssertMsg(hResult == S_OK, "Error creating command signature");
		}

		// DispatchIndirect
		{
			D3D12_INDIRECT_ARGUMENT_DESC indirectArgument;
			indirectArgument.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;

			D3D12_COMMAND_SIGNATURE_DESC commandSignatureDescriptor = {};
			commandSignatureDescriptor.ByteStride = sizeof(D3D12_DISPATCH_ARGUMENTS);
			commandSignatureDescriptor.NumArgumentDescs = 1;
			commandSignatureDescriptor.pArgumentDescs = &indirectArgument;

			hResult = m_d3d12Device->CreateCommandSignature(&commandSignatureDescriptor, nullptr, __uuidof(ID3D12CommandSignature), (void**)&m_d3d12DispatchIndirectCommandSignature);
			CrAssertMsg(hResult == S_OK, "Error creating command signature");
		}

		m_waitIdleFence = CreateGPUFence();

		// Get the frequency for the timestamp queries
		m_d3d12GraphicsCommandQueue->GetTimestampFrequency(&m_d3d12TimestampFrequency);
	}

	DeviceD3D12::~DeviceD3D12()
	{

	}

	void DeviceD3D12::SetD3D12ObjectName(ID3D12Object* object, const char* name)
	{
#if !defined(CR_CONFIG_FINAL)
		if (name && name[0] != 0)
		{
			crstl::fixed_wstring128 wName;
			wName.append_convert<char>(name);
			object->SetName(wName.c_str());
		}
#endif
	}

	crgfx::ICommandBuffer* DeviceD3D12::CreateCommandBufferPS(const crgfx::CommandBufferDescriptor& descriptor)
	{
		return new CommandBufferD3D12(this, descriptor);
	}

	IGPUFence* DeviceD3D12::CreateGPUFencePS(bool signaled)
	{
		return new GPUFenceD3D12(this, signaled);
	}

	IGPUSemaphore* DeviceD3D12::CreateGPUSemaphorePS()
	{
		CrAssertMsg(false, "Not implemented");
		return nullptr;
	}

	IHardwareGPUBuffer* DeviceD3D12::CreateHardwareGPUBufferPS(const HardwareGPUBufferDescriptor& descriptor)
	{
		return new HardwareGPUBufferD3D12(this, descriptor);
	}

	ISampler* DeviceD3D12::CreateSamplerPS(const crgfx::SamplerDescriptor& descriptor)
	{
		return new SamplerD3D12(this, descriptor);
	}

	ISwapchain* DeviceD3D12::CreateSwapchainPS(const crgfx::SwapchainDescriptor& swapchainDescriptor)
	{
		return new SwapchainD3D12(this, swapchainDescriptor);
	}

	ITexture* DeviceD3D12::CreateTexturePS(const crgfx::TextureDescriptor& params)
	{
		return new TextureD3D12(this, params);
	}

	IGraphicsPipeline* DeviceD3D12::CreateGraphicsPipelinePS(const GraphicsPipelineDescriptor& pipelineDescriptor, const crgfx::GraphicsShaderBytecode& graphicsShaderBytecode, const VertexDescriptor& vertexDescriptor)
	{
		return new GraphicsPipelineD3D12(this, pipelineDescriptor, graphicsShaderBytecode, vertexDescriptor);
	}

	IComputePipeline* DeviceD3D12::CreateComputePipelinePS(const ComputeShaderBytecode& computeShaderBytecode)
	{
		return new ComputePipelineD3D12(this, computeShaderBytecode);
	}

	IMeshPipeline* DeviceD3D12::CreateMeshPipelinePS(const MeshPipelineDescriptor& pipelineDescriptor, const crgfx::MeshShaderBytecode& meshShaderBytecode)
	{
		return new MeshPipelineD3D12(this, pipelineDescriptor, meshShaderBytecode);
	}

	IGPUQueryPool* DeviceD3D12::CreateGPUQueryPoolPS(const GPUQueryPoolDescriptor& queryPoolDescriptor)
	{
		return new GPUQueryPoolD3D12(this, queryPoolDescriptor);
	}

	void DeviceD3D12::FinalizeDeletionPS()
	{
		m_waitIdleFence = nullptr;
	}

	crgfx::GPUFenceResult DeviceD3D12::WaitForFencePS(const IGPUFence* fence, uint64_t timeoutNanoseconds)
	{
		const GPUFenceD3D12* d3dFence = static_cast<const GPUFenceD3D12*>(fence);
		ID3D12Fence* d3d12Fence = d3dFence->GetD3D12Fence();

		DWORD waitResult = 0;
		UINT64 currentValue = d3d12Fence->GetCompletedValue();

		if (currentValue < 1)
		{
			HRESULT hResult = d3d12Fence->SetEventOnCompletion(1, d3dFence->GetFenceEvent());
			CrAssertMsg(SUCCEEDED(hResult), "Failed SetEventOnCompletion");
			waitResult = WaitForSingleObjectEx(d3dFence->GetFenceEvent(), (DWORD)timeoutNanoseconds, FALSE);
		}

		if (waitResult == 0)
		{
			return crgfx::GPUFenceResult::Success;
		}
		else
		{
			return crgfx::GPUFenceResult::TimeoutOrNotReady;
		}
	}

	crgfx::GPUFenceResult DeviceD3D12::GetFenceStatusPS(const IGPUFence* fence) const
	{
		const GPUFenceD3D12* d3dFence = static_cast<const GPUFenceD3D12*>(fence);

		if (d3dFence->GetD3D12Fence()->GetCompletedValue() == 1)
		{
			return crgfx::GPUFenceResult::Success;
		}
		else
		{
			return crgfx::GPUFenceResult::TimeoutOrNotReady;
		}
	}

	void DeviceD3D12::SignalFencePS(crgfx::CommandQueueType::T queueType, const IGPUFence* fence)
	{
		const GPUFenceD3D12* d3dFence = static_cast<const GPUFenceD3D12*>(fence);

		// To signal a fence, we set its value to 1. Note that we're using fences like Vulkan
		// uses fences, there are no values
		if (queueType == crgfx::CommandQueueType::Graphics)
		{
			m_d3d12GraphicsCommandQueue->Signal(d3dFence->GetD3D12Fence(), 1);
		}
		else
		{
			CrAssertMsg(false, "Not implemented");
		}
	}

	void DeviceD3D12::ResetFencePS(const IGPUFence* fence)
	{
		// To reset the fence we signal it on the CPU side back to 0, and also
		// manually reset the event. This is manual so we can wait for the same
		// fence in multiple sites
		const GPUFenceD3D12* d3dFence = static_cast<const GPUFenceD3D12*>(fence);
		d3dFence->GetD3D12Fence()->Signal(0);
		ResetEvent(d3dFence->GetFenceEvent());
	}

	void DeviceD3D12::WaitIdlePS()
	{
		// Reset wait idle fence
		ResetFence(m_waitIdleFence.get());

		// Signal a fence and immediately wait for it
		SignalFence(crgfx::CommandQueueType::Graphics, m_waitIdleFence.get());

		WaitForFence(m_waitIdleFence.get(), UINT64_MAX);
	}

	uint8_t* DeviceD3D12::BeginTextureUploadPS(const crgfx::ITexture* texture)
	{
		const TextureD3D12* d3d12Texture = static_cast<const TextureD3D12*>(texture);

		D3D12_RESOURCE_DESC resourceDescriptor = d3d12Texture->GetD3D12Resource()->GetDesc();

		UINT64 stagingBufferSizeBytes;
		m_d3d12Device->GetCopyableFootprints(&resourceDescriptor, 0, d3d12Texture->GetD3D12SubresourceCount(), 0, nullptr, nullptr, nullptr, &stagingBufferSizeBytes);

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

		return (uint8_t*)static_cast<HardwareGPUBufferD3D12*>(textureUpload.stagingBuffer.get())->Lock();
	}

	void DeviceD3D12::EndTextureUploadPS(const crgfx::ITexture* destinationTexture)
	{
		CrHash textureHash(&destinationTexture, sizeof(destinationTexture));
		const auto textureUploadIter = m_openTextureUploads.find(textureHash);
		CrAssertMsg(textureUploadIter != m_openTextureUploads.end(), "Tried ending texture upload with no begin");

		const TextureUpload& textureUpload = textureUploadIter->second;

		const TextureD3D12* d3d12DestinationTexture = static_cast<const TextureD3D12*>(destinationTexture);
		HardwareGPUBufferD3D12* d3d12StagingBuffer = static_cast<HardwareGPUBufferD3D12*>(textureUpload.stagingBuffer.get());

		d3d12StagingBuffer->Unlock();

		CommandBufferD3D12* d3d12CommandBuffer = static_cast<CommandBufferD3D12*>(GetAuxiliaryCommandBuffer().get());
		{
			D3D12_TEXTURE_BARRIER d3d12TextureBarrier;
			d3d12TextureBarrier.pResource = d3d12DestinationTexture->GetD3D12Resource();
			d3d12TextureBarrier.Subresources.IndexOrFirstMipLevel = 0;
			d3d12TextureBarrier.Subresources.NumMipLevels = d3d12DestinationTexture->GetMipmapCount();
			d3d12TextureBarrier.Subresources.FirstArraySlice = 0;
			d3d12TextureBarrier.Subresources.NumArraySlices = d3d12DestinationTexture->GetSliceCount();
			d3d12TextureBarrier.Subresources.FirstPlane = 0;
			d3d12TextureBarrier.Subresources.NumPlanes = 1;
			d3d12TextureBarrier.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE; // TODO Handle discard when we have transient resources

			{

				d3d12TextureBarrier.SyncBefore = D3D12_BARRIER_SYNC_NONE;
				d3d12TextureBarrier.SyncAfter = D3D12_BARRIER_SYNC_COPY;
				d3d12TextureBarrier.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
				d3d12TextureBarrier.AccessAfter = D3D12_BARRIER_ACCESS_COPY_DEST;
				d3d12TextureBarrier.LayoutBefore = D3D12_BARRIER_LAYOUT_UNDEFINED;
				d3d12TextureBarrier.LayoutAfter = D3D12_BARRIER_LAYOUT_COPY_DEST;

				D3D12_BARRIER_GROUP textureBarrierGroup;
				textureBarrierGroup.Type = D3D12_BARRIER_TYPE_TEXTURE;
				textureBarrierGroup.NumBarriers = 1;
				textureBarrierGroup.pTextureBarriers = &d3d12TextureBarrier;
				d3d12CommandBuffer->GetD3D12CommandList7()->Barrier(1, &textureBarrierGroup);
			}

			crgfx::DataFormat::T format = destinationTexture->GetFormat();

			uint32_t blockWidth = crgfx::DataFormats[format].blockWidth;
			uint32_t blockHeight = crgfx::DataFormats[format].blockHeight;

			for (uint32_t slice = textureUpload.sliceStart; slice < textureUpload.sliceCount; ++slice)
			{
				for (uint32_t mip = textureUpload.mipmapStart; mip < textureUpload.mipmapCount; ++mip)
				{
					crgfx::MipmapLayout mipmapLayout = destinationTexture->GetHardwareMipSliceLayout(mip, slice);

					D3D12_TEXTURE_COPY_LOCATION textureCopySource = {};
					textureCopySource.pResource = d3d12StagingBuffer->GetD3D12Resource();
					textureCopySource.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
					textureCopySource.PlacedFootprint.Offset = mipmapLayout.offsetBytes;
					textureCopySource.PlacedFootprint.Footprint.Format = crd3d::GetDXGIFormat(format);
					textureCopySource.PlacedFootprint.Footprint.Width = max(blockWidth, destinationTexture->GetWidth() >> mip);
					textureCopySource.PlacedFootprint.Footprint.Height = max(blockHeight, destinationTexture->GetHeight() >> mip);
					textureCopySource.PlacedFootprint.Footprint.Depth = max(1u, destinationTexture->GetDepth() >> mip);
					textureCopySource.PlacedFootprint.Footprint.RowPitch = mipmapLayout.rowPitchBytes;

					D3D12_TEXTURE_COPY_LOCATION textureCopyDestination = {};
					textureCopyDestination.pResource = d3d12DestinationTexture->GetD3D12Resource();
					textureCopyDestination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
					textureCopyDestination.SubresourceIndex = crd3d::CalculateSubresource(mip, slice, 0, destinationTexture->GetMipmapCount(), destinationTexture->GetSliceCount());

					d3d12CommandBuffer->GetD3D12CommandList()->CopyTextureRegion(&textureCopyDestination, 0, 0, 0, &textureCopySource, nullptr);
				}
			}

			{
				d3d12TextureBarrier.SyncBefore = D3D12_BARRIER_SYNC_COPY;
				d3d12TextureBarrier.SyncAfter = D3D12_BARRIER_SYNC_ALL;
				d3d12TextureBarrier.AccessBefore = D3D12_BARRIER_ACCESS_COPY_DEST;
				d3d12TextureBarrier.AccessAfter = D3D12_BARRIER_ACCESS_COMMON;
				d3d12TextureBarrier.LayoutBefore = D3D12_BARRIER_LAYOUT_COPY_DEST;
				d3d12TextureBarrier.LayoutAfter = d3d12DestinationTexture->GetD3D12DefaultTextureLayout();

				D3D12_BARRIER_GROUP textureBarrierGroup;
				textureBarrierGroup.Type = D3D12_BARRIER_TYPE_TEXTURE;
				textureBarrierGroup.NumBarriers = 1;
				textureBarrierGroup.pTextureBarriers = &d3d12TextureBarrier;

				d3d12CommandBuffer->GetD3D12CommandList7()->Barrier(1, &textureBarrierGroup);
			}
		}

		m_openTextureUploads.erase(textureUploadIter);
	}

	uint8_t* DeviceD3D12::BeginBufferUploadPS(const IHardwareGPUBuffer* destinationBuffer)
	{
		uint32_t stagingBufferSizeBytes = destinationBuffer->GetSizeBytes();

		HardwareGPUBufferDescriptor stagingBufferDescriptor(crgfx::BufferUsage::TransferSrc, crgfx::MemoryAccess::StagingUpload, stagingBufferSizeBytes);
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

		return (uint8_t*)static_cast<HardwareGPUBufferD3D12*>(bufferUpload.stagingBuffer.get())->Lock();
	}

	void DeviceD3D12::EndBufferUploadPS(const IHardwareGPUBuffer* destinationBuffer)
	{
		CrHash bufferHash(&destinationBuffer, sizeof(destinationBuffer));
		const auto bufferUploadIter = m_openBufferUploads.find(bufferHash);
		CrAssertMsg(bufferUploadIter != m_openBufferUploads.end(), "Tried ending buffer upload with no begin");

		const BufferUpload& bufferUpload = bufferUploadIter->second;

		const HardwareGPUBufferD3D12* d3d12DestinationBuffer = static_cast<const HardwareGPUBufferD3D12*>(destinationBuffer);
		HardwareGPUBufferD3D12* d3d12StagingBuffer = static_cast<HardwareGPUBufferD3D12*>(bufferUpload.stagingBuffer.get());

		d3d12StagingBuffer->Unlock();

		CommandBufferD3D12* d3d12CommandBuffer = static_cast<CommandBufferD3D12*>(GetAuxiliaryCommandBuffer().get());
		{
			// TODO Consider using CopyResource when copying the entire resource

			d3d12CommandBuffer->GetD3D12CommandList()->CopyBufferRegion
			(
				d3d12DestinationBuffer->GetD3D12Resource(), bufferUpload.destinationOffsetBytes,
				d3d12StagingBuffer->GetD3D12Resource(), bufferUpload.sourceOffsetBytes,
				bufferUpload.sizeBytes
			);
		}

		m_openBufferUploads.erase(bufferUploadIter);
	}

	HardwareGPUBufferHandle DeviceD3D12::DownloadBufferPS(const IHardwareGPUBuffer* sourceBuffer)
	{
		const HardwareGPUBufferD3D12* d3d12SourceBuffer = static_cast<const HardwareGPUBufferD3D12*>(sourceBuffer);

		D3D12_RESOURCE_DESC resourceDescriptor = d3d12SourceBuffer->GetD3D12Resource()->GetDesc();

		// If a resource contains a buffer, then it simply contains one subresource with an index of 0

		UINT64 stagingBufferSizeBytes;
		m_d3d12Device->GetCopyableFootprints(&resourceDescriptor, 0, 1, 0, nullptr, nullptr, nullptr, &stagingBufferSizeBytes);

		HardwareGPUBufferDescriptor stagingBufferDescriptor(crgfx::BufferUsage::TransferDst, crgfx::MemoryAccess::StagingDownload, (uint32_t)stagingBufferSizeBytes);
		HardwareGPUBufferHandle stagingBuffer = CreateHardwareGPUBuffer(stagingBufferDescriptor);
		HardwareGPUBufferD3D12* d3d12StagingBuffer = static_cast<HardwareGPUBufferD3D12*>(stagingBuffer.get());

		CommandBufferD3D12* d3d12CommandBuffer = static_cast<CommandBufferD3D12*>(GetAuxiliaryCommandBuffer().get());
		{
			// We assume the staging buffer is in the copy destination state, as we've created it in here

			D3D12_BUFFER_BARRIER barrier;
			barrier.pResource = d3d12SourceBuffer->GetD3D12Resource();
			barrier.Offset = 0;
			barrier.Size = stagingBufferSizeBytes;

			D3D12_BARRIER_GROUP barrierGroup;
			barrierGroup.Type = D3D12_BARRIER_TYPE_BUFFER;
			barrierGroup.NumBarriers = 1;
			barrierGroup.pBufferBarriers = &barrier;

			barrier.SyncBefore = D3D12_BARRIER_SYNC_NONE;
			barrier.SyncAfter = D3D12_BARRIER_SYNC_COPY;
			barrier.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
			barrier.AccessAfter = D3D12_BARRIER_ACCESS_COPY_DEST;
			d3d12CommandBuffer->GetD3D12CommandList7()->Barrier(1, &barrierGroup);

			d3d12CommandBuffer->GetD3D12CommandList()->CopyBufferRegion
			(
				d3d12StagingBuffer->GetD3D12Resource(), 0,
				d3d12SourceBuffer->GetD3D12Resource(), 0,
				stagingBufferSizeBytes
			);

			barrier.SyncBefore = D3D12_BARRIER_SYNC_COPY;
			barrier.SyncAfter = D3D12_BARRIER_SYNC_NONE;
			barrier.AccessBefore = D3D12_BARRIER_ACCESS_COPY_DEST;
			barrier.AccessAfter = D3D12_BARRIER_ACCESS_NO_ACCESS;
			d3d12CommandBuffer->GetD3D12CommandList7()->Barrier(1, &barrierGroup);
		}

		return stagingBuffer;
	}

	void DeviceD3D12::SubmitCommandBufferPS(const crgfx::ICommandBuffer* commandBuffer, const IGPUSemaphore* waitSemaphore, const IGPUSemaphore* signalSemaphore, const IGPUFence* signalFence)
	{
		unused_parameter(waitSemaphore);
		unused_parameter(signalSemaphore);

		const CommandBufferD3D12* d3d12CommandBuffer = static_cast<const CommandBufferD3D12*>(commandBuffer);

		ID3D12CommandList* d3d12CommandList = { d3d12CommandBuffer->GetD3D12CommandList() };
		m_d3d12GraphicsCommandQueue->ExecuteCommandLists(1, &d3d12CommandList);

		// Signal fence so we can wait for it on next use
		SignalFencePS(crgfx::CommandQueueType::Graphics, signalFence);
	}
};