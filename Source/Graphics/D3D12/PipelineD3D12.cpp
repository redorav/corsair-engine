#include "Graphics/CrRendering_pch.h"

#include "Graphics/IGraphicsSystem.h"

#include "PipelineD3D12.h"
#include "DeviceD3D12.h"
#include "CrD3D12.h"

#include "Graphics/IShader.inl"

#include "Graphics/Extensions/CrNVAPIHeader.h"

namespace crgfx
{
	// Auxiliary Functions
	void ProcessD3D12RasterizerDesc(const RasterizerStateDescriptor& rasterizerState, D3D12_RASTERIZER_DESC& d3d12RasterizerDesc)
	{
		d3d12RasterizerDesc.FillMode              = crd3d::GetD3D12PolygonFillMode(rasterizerState.fillMode);
		d3d12RasterizerDesc.CullMode              = crd3d::GetD3D12PolygonCullMode(rasterizerState.cullMode);
		d3d12RasterizerDesc.FrontCounterClockwise = rasterizerState.frontFace == crgfx::FrontFace::Clockwise ? false : true;
		d3d12RasterizerDesc.DepthBias             = *reinterpret_cast<const INT*>(&rasterizerState.depthBias);
		d3d12RasterizerDesc.DepthBiasClamp        = rasterizerState.depthBiasClamp;
		d3d12RasterizerDesc.SlopeScaledDepthBias  = rasterizerState.slopeScaledDepthBias;
		d3d12RasterizerDesc.DepthClipEnable       = rasterizerState.depthClipEnable;
		d3d12RasterizerDesc.MultisampleEnable     = rasterizerState.multisampleEnable;
		d3d12RasterizerDesc.AntialiasedLineEnable = rasterizerState.antialiasedLineEnable;
		d3d12RasterizerDesc.ForcedSampleCount     = 0;
		d3d12RasterizerDesc.ConservativeRaster    = rasterizerState.conservativeRasterization ? D3D12_CONSERVATIVE_RASTERIZATION_MODE_ON : D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
	}

	void ProcessD3D12RenderTargetsDesc
	(
		const crgfx::BlendStateDescriptor& blendState, const crgfx::RenderTargetFormatDescriptor& renderTargetState, 
		D3D12_BLEND_DESC& d3d12BlendDesc, DXGI_FORMAT(&RTVFormats)[8], UINT& numRenderTargets, DXGI_FORMAT& DSVFormat
	)
	{
		numRenderTargets = 0;

		d3d12BlendDesc = {};
		d3d12BlendDesc.AlphaToCoverageEnable = false;
		d3d12BlendDesc.IndependentBlendEnable = false;

		const crgfx::RenderTargetBlendDescriptor& firstBlendState = blendState.renderTargetBlends[0];

		for (uint32_t i = 0, end = crgfx::MaxRenderTargets; i < end; ++i)
		{
			D3D12_RENDER_TARGET_BLEND_DESC& renderTargetDesc = d3d12BlendDesc.RenderTarget[i];

			if (renderTargetState.colorFormats[i] != crgfx::DataFormat::Invalid)
			{
				const crgfx::RenderTargetBlendDescriptor& renderTargetBlend = blendState.renderTargetBlends[i];

				renderTargetDesc.BlendEnable = renderTargetBlend.enable;
				renderTargetDesc.LogicOpEnable = false;
				renderTargetDesc.LogicOp = D3D12_LOGIC_OP_NOOP;

				renderTargetDesc.BlendOp = crd3d::GetD3DBlendOp(renderTargetBlend.colorBlendOp);
				renderTargetDesc.SrcBlend = crd3d::GetD3DBlendFactor(renderTargetBlend.srcColorBlendFactor);
				renderTargetDesc.DestBlend = crd3d::GetD3DBlendFactor(renderTargetBlend.dstColorBlendFactor);

				renderTargetDesc.BlendOpAlpha = crd3d::GetD3DBlendOp(renderTargetBlend.alphaBlendOp);
				renderTargetDesc.SrcBlendAlpha = crd3d::GetD3DBlendFactor(renderTargetBlend.srcAlphaBlendFactor);
				renderTargetDesc.DestBlendAlpha = crd3d::GetD3DBlendFactor(renderTargetBlend.dstAlphaBlendFactor);

				renderTargetDesc.RenderTargetWriteMask = renderTargetBlend.colorWriteMask;

				RTVFormats[i] = crd3d::GetDXGIFormat(renderTargetState.colorFormats[i]);

				// If any blend state is different, turn on independent blend
				d3d12BlendDesc.IndependentBlendEnable = d3d12BlendDesc.IndependentBlendEnable || (firstBlendState != renderTargetBlend);
				numRenderTargets++;
			}
			else
			{
				RTVFormats[i] = DXGI_FORMAT_UNKNOWN;
			}
		}

		if (renderTargetState.depthFormat != crgfx::DataFormat::Invalid)
		{
			DSVFormat = crd3d::GetDXGIFormat(renderTargetState.depthFormat);
		}
		else
		{
			DSVFormat = DXGI_FORMAT_UNKNOWN;
		}
	}

	void ProcessD3D12SampleDesc(crgfx::SampleCount sampleCount, DXGI_SAMPLE_DESC& sampleDesc)
	{
		sampleDesc.Count = crd3d::GetD3D12SampleCount(sampleCount);
		sampleDesc.Quality = 0;
	}

	void ProcessD3D12DepthStencilDesc(const crgfx::DepthStencilStateDescriptor& depthStencilState, D3D12_DEPTH_STENCIL_DESC& d3d12DepthStencilDesc)
	{
		d3d12DepthStencilDesc.DepthEnable                  = depthStencilState.depthTestEnable;
		d3d12DepthStencilDesc.DepthWriteMask               = depthStencilState.depthWriteEnable ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
		d3d12DepthStencilDesc.DepthFunc                    = crd3d::GetD3DCompareOp(depthStencilState.depthCompareOp);

		d3d12DepthStencilDesc.StencilEnable                = depthStencilState.stencilTestEnable;
		d3d12DepthStencilDesc.StencilReadMask              = depthStencilState.stencilReadMask;
		d3d12DepthStencilDesc.StencilWriteMask             = depthStencilState.stencilWriteMask;

		d3d12DepthStencilDesc.FrontFace.StencilFailOp      = crd3d::GetD3DStencilOp(depthStencilState.frontStencilFailOp);
		d3d12DepthStencilDesc.FrontFace.StencilDepthFailOp = crd3d::GetD3DStencilOp(depthStencilState.frontDepthFailOp);
		d3d12DepthStencilDesc.FrontFace.StencilPassOp      = crd3d::GetD3DStencilOp(depthStencilState.frontStencilPassOp);
		d3d12DepthStencilDesc.FrontFace.StencilFunc        = crd3d::GetD3DCompareOp(depthStencilState.frontStencilCompareOp);

		d3d12DepthStencilDesc.BackFace.StencilFailOp       = crd3d::GetD3DStencilOp(depthStencilState.backStencilFailOp);
		d3d12DepthStencilDesc.BackFace.StencilDepthFailOp  = crd3d::GetD3DStencilOp(depthStencilState.backDepthFailOp);
		d3d12DepthStencilDesc.BackFace.StencilPassOp       = crd3d::GetD3DStencilOp(depthStencilState.backStencilPassOp);
		d3d12DepthStencilDesc.BackFace.StencilFunc         = crd3d::GetD3DCompareOp(depthStencilState.backStencilCompareOp);
	}

	GraphicsPipelineD3D12::GraphicsPipelineD3D12
	(
		crgfx::DeviceD3D12* d3d12RenderDevice, const GraphicsPipelineDescriptor& pipelineDescriptor, const crgfx::GraphicsShaderBytecode& graphicsShaderBytecode, const VertexDescriptor& vertexDescriptor
	)
		: IGraphicsPipeline(d3d12RenderDevice, pipelineDescriptor, vertexDescriptor)
	{
		Initialize(d3d12RenderDevice, pipelineDescriptor, graphicsShaderBytecode, vertexDescriptor);
	}

	void GraphicsPipelineD3D12::Initialize(crgfx::DeviceD3D12* d3d12RenderDevice, const GraphicsPipelineDescriptor& pipelineDescriptor, const crgfx::GraphicsShaderBytecode& graphicsShaderBytecode, const VertexDescriptor& vertexDescriptor)
	{
		ShaderBindingLayoutResources resources;

		// Create the shader modules and parse reflection information
		for (const ShaderBytecodeHandle& shaderBytecode : graphicsShaderBytecode.GetBytecodes())
		{
			const CrShaderReflectionHeader& reflectionHeader = shaderBytecode->GetReflection();
			ShaderBindingLayout::AddResources(reflectionHeader, resources, [](crgfx::ShaderStage::T, const CrShaderReflectionResource&) {});
		}

		m_bindingLayout = ShaderBindingLayout(resources);

		D3D12_GRAPHICS_PIPELINE_STATE_DESC d3d12PipelineStateDescriptor;

		d3d12PipelineStateDescriptor.SampleMask = 0xffffffff;
		d3d12PipelineStateDescriptor.PrimitiveTopologyType = crd3d::GetD3D12PrimitiveTopologyType(pipelineDescriptor.primitiveTopology);
		d3d12PipelineStateDescriptor.NodeMask = 0;

		m_d3d12PrimitiveTopology = crd3d::GetD3D12PrimitiveTopology(pipelineDescriptor.primitiveTopology);

		ProcessD3D12RasterizerDesc(pipelineDescriptor.rasterizerState, d3d12PipelineStateDescriptor.RasterizerState);

		ProcessD3D12RenderTargetsDesc
		(
			pipelineDescriptor.blendState, pipelineDescriptor.renderTargets, 
			d3d12PipelineStateDescriptor.BlendState, d3d12PipelineStateDescriptor.RTVFormats, d3d12PipelineStateDescriptor.NumRenderTargets, d3d12PipelineStateDescriptor.DSVFormat
		);

		ProcessD3D12SampleDesc(pipelineDescriptor.sampleCount, d3d12PipelineStateDescriptor.SampleDesc);

		ProcessD3D12DepthStencilDesc(pipelineDescriptor.depthStencilState, d3d12PipelineStateDescriptor.DepthStencilState);

		d3d12PipelineStateDescriptor.StreamOutput = {};

		// Only useful for triangle strips
		d3d12PipelineStateDescriptor.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;

		d3d12PipelineStateDescriptor.CachedPSO = {};
		d3d12PipelineStateDescriptor.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

		const crstl::span<const ShaderBytecodeHandle>& bytecodes = graphicsShaderBytecode.GetBytecodes();

		d3d12PipelineStateDescriptor.VS = {};
		d3d12PipelineStateDescriptor.PS = {};
		d3d12PipelineStateDescriptor.HS = {};
		d3d12PipelineStateDescriptor.DS = {};
		d3d12PipelineStateDescriptor.GS = {};

		for (uint32_t i = 0; i < bytecodes.size(); ++i)
		{
			const crgfx::ShaderBytecodeHandle& bytecode = bytecodes[i];

			switch (bytecode->GetShaderStage())
			{
				case crgfx::ShaderStage::Vertex: d3d12PipelineStateDescriptor.VS = { bytecode->GetBytecode().data(), bytecode->GetBytecode().size() }; break;
				case crgfx::ShaderStage::Pixel: d3d12PipelineStateDescriptor.PS = { bytecode->GetBytecode().data(), bytecode->GetBytecode().size() }; break;
				case crgfx::ShaderStage::Hull: d3d12PipelineStateDescriptor.HS = { bytecode->GetBytecode().data(), bytecode->GetBytecode().size() }; break;
				case crgfx::ShaderStage::Domain: d3d12PipelineStateDescriptor.DS = { bytecode->GetBytecode().data(), bytecode->GetBytecode().size() }; break;
				case crgfx::ShaderStage::Geometry: d3d12PipelineStateDescriptor.GS = { bytecode->GetBytecode().data(), bytecode->GetBytecode().size() }; break;
				default: break;
			}
		}

		D3D12_INPUT_LAYOUT_DESC& inputLayoutDescriptor = d3d12PipelineStateDescriptor.InputLayout;

		crstl::array<D3D12_INPUT_ELEMENT_DESC, crgfx::MaxVertexAttributes> inputElementDescriptors;
		crstl::array<crstl::fixed_string16, crgfx::MaxVertexAttributes> renamedAttributes;

		for (uint32_t i = 0; i < vertexDescriptor.GetAttributeCount(); ++i)
		{
			D3D12_INPUT_ELEMENT_DESC& inputElementDescriptor = inputElementDescriptors[i];
			const VertexAttribute& vertexAttribute = vertexDescriptor.GetAttribute(i);
			const VertexSemantic::Data& semanticData = VertexSemantic::GetData((VertexSemantic::T)vertexAttribute.semantic);

			// D3D12 doesn't like semantics with names at the end, instead it expects the index as an integer in SemanticIndex
			// Deal with this case by copying the semantic name and removing the index
			if (semanticData.indexOffset == 0xffffffff)
			{
				inputElementDescriptor.SemanticName = semanticData.semanticName.c_str();
				inputElementDescriptor.SemanticIndex = 0;
			}
			else
			{
				crstl::fixed_string16& semanticNameCopy = renamedAttributes[i];
				semanticNameCopy = semanticData.semanticName.c_str();
				semanticNameCopy[semanticData.indexOffset] = 0;
				inputElementDescriptor.SemanticName = semanticNameCopy.c_str();
				inputElementDescriptor.SemanticIndex = semanticData.index;
			}

			crgfx::DataFormat::T semanticFormat = (crgfx::DataFormat::T)vertexAttribute.format;
			inputElementDescriptor.Format = crd3d::GetDXGIFormat(semanticFormat);
			inputElementDescriptor.InputSlot = vertexAttribute.streamId;
			inputElementDescriptor.AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;
			inputElementDescriptor.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA; // Per-instance vertex data
			inputElementDescriptor.InstanceDataStepRate = 0;
		}

		inputLayoutDescriptor.pInputElementDescs = inputElementDescriptors.data();
		inputLayoutDescriptor.NumElements = vertexDescriptor.GetAttributeCount();

		// Get root signature from the global root signature repository
		m_d3d12RootSignature = d3d12PipelineStateDescriptor.pRootSignature = d3d12RenderDevice->GetD3D12GraphicsRootSignature();

		HRESULT hResult = d3d12RenderDevice->GetD3D12Device()->CreateGraphicsPipelineState(&d3d12PipelineStateDescriptor, IID_PPV_ARGS(&m_d3d12PipelineState));
		CrAssertMsg(hResult == S_OK, "Failed to create graphics pipeline");

		d3d12RenderDevice->SetD3D12ObjectName(m_d3d12PipelineState, graphicsShaderBytecode.GetDebugName());
	}

	GraphicsPipelineD3D12::~GraphicsPipelineD3D12()
	{
		Deinitialize();
	}

	void GraphicsPipelineD3D12::Deinitialize()
	{
		m_d3d12PipelineState->Release();
	}

	ComputePipelineD3D12::ComputePipelineD3D12(crgfx::DeviceD3D12* d3d12RenderDevice, const crgfx::ComputeShaderBytecode& computeShaderBytecode)
		: IComputePipeline(d3d12RenderDevice, computeShaderBytecode)
	{
		Initialize(d3d12RenderDevice, computeShaderBytecode);
	}

	void ComputePipelineD3D12::Initialize(crgfx::DeviceD3D12* d3d12RenderDevice, const crgfx::ComputeShaderBytecode& computeShaderBytecode)
	{
		ShaderBindingLayoutResources resources;

		// Create the shader modules and parse reflection information
		const ShaderBytecodeHandle& shaderBytecode = computeShaderBytecode.GetBytecode();
		const CrShaderReflectionHeader& reflectionHeader = shaderBytecode->GetReflection();
		ShaderBindingLayout::AddResources(reflectionHeader, resources, [](crgfx::ShaderStage::T, const CrShaderReflectionResource&) {});

		m_bindingLayout = ShaderBindingLayout(resources);

		D3D12_COMPUTE_PIPELINE_STATE_DESC d3d12PipelineStateDescriptor;
		d3d12PipelineStateDescriptor.NodeMask = 0;
		d3d12PipelineStateDescriptor.CachedPSO = {};
		d3d12PipelineStateDescriptor.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

		d3d12PipelineStateDescriptor.CS = { shaderBytecode->GetBytecode().data(), shaderBytecode->GetBytecode().size() };

		m_d3d12RootSignature = d3d12PipelineStateDescriptor.pRootSignature = d3d12RenderDevice->GetD3D12ComputeRootSignature();

		HRESULT hResult = d3d12RenderDevice->GetD3D12Device()->CreateComputePipelineState(&d3d12PipelineStateDescriptor, IID_PPV_ARGS(&m_d3d12PipelineState));
		CrAssertMsg(hResult == S_OK, "Failed to create compute pipeline");

		d3d12RenderDevice->SetD3D12ObjectName(m_d3d12PipelineState, computeShaderBytecode.GetDebugName());
	}

	ComputePipelineD3D12::~ComputePipelineD3D12()
	{
		Deinitialize();
	}

	void ComputePipelineD3D12::Deinitialize()
	{
		m_d3d12PipelineState->Release();
	}

	MeshPipelineD3D12::MeshPipelineD3D12(DeviceD3D12* d3d12RenderDevice, const MeshPipelineDescriptor& pipelineDescriptor, const MeshShaderBytecode& meshShaderBytecode) : IMeshPipeline(d3d12RenderDevice, pipelineDescriptor, meshShaderBytecode)
	{
		Initialize(d3d12RenderDevice, pipelineDescriptor, meshShaderBytecode);
	}

	MeshPipelineD3D12::~MeshPipelineD3D12()
	{
		Deinitialize();
	}

	template <D3D12_PIPELINE_STATE_SUBOBJECT_TYPE Type>
	struct D3D12_PIPELINE_SUBOBJECT_TYPE
	{
		D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type = Type;
	};

	// We want it to feel as natural to assign to these sub-objects as possible just like the original pipeline object used to be
	template <D3D12_PIPELINE_STATE_SUBOBJECT_TYPE Type, typename T>
	struct alignas(void*) D3D12_PIPELINE_SUBOBJECT
	{
		T& operator = (const T& v)
		{
			value = v;
			return value;
		}
	
		operator T& ()
		{
			return value;
		}
	
	private:
	
		D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type = Type;
	
		T value = {};
	};

// TODO Abstract away
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

	// Modern shaders use the stream API
	struct crstl_alignas(void*) D3D12_MESH_PIPELINE_STATE_DESC
	{
		D3D12_MESH_PIPELINE_STATE_DESC() {}

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE, ID3D12RootSignature*> RootSignature;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS, D3D12_SHADER_BYTECODE> AS;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS, D3D12_SHADER_BYTECODE> MS;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, D3D12_SHADER_BYTECODE> PS;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND, D3D12_BLEND_DESC> BlendState;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK, UINT> SampleMask;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER, D3D12_RASTERIZER_DESC> RasterizerState;
		
		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL, D3D12_DEPTH_STENCIL_DESC> DepthStencilState;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS, D3D12_RT_FORMAT_ARRAY> RenderTargetFormats;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT, DXGI_FORMAT> DSVFormat;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC, DXGI_SAMPLE_DESC> SampleDesc;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_NODE_MASK, UINT> NodeMask;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO, D3D12_CACHED_PIPELINE_STATE> CachedPSO;

		D3D12_PIPELINE_SUBOBJECT<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS, D3D12_PIPELINE_STATE_FLAGS> Flags;
	};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

	void MeshPipelineD3D12::Initialize(DeviceD3D12* d3d12RenderDevice, const MeshPipelineDescriptor& pipelineDescriptor, const MeshShaderBytecode& meshShaderBytecode)
	{
		(void)d3d12RenderDevice;
		(void)pipelineDescriptor;
		(void)meshShaderBytecode;

		ShaderBindingLayoutResources resources;
		
		// Create the shader modules and parse reflection information
		for (const ShaderBytecodeHandle& shaderBytecode : meshShaderBytecode.GetBytecodes())
		{
			const CrShaderReflectionHeader& reflectionHeader = shaderBytecode->GetReflection();
			ShaderBindingLayout::AddResources(reflectionHeader, resources, [](crgfx::ShaderStage::T, const CrShaderReflectionResource&) {});
		}
		
		m_bindingLayout = ShaderBindingLayout(resources);
		
		D3D12_MESH_PIPELINE_STATE_DESC d3d12PipelineStateDescriptor;
		
		d3d12PipelineStateDescriptor.SampleMask = 0xffffffff;
		d3d12PipelineStateDescriptor.NodeMask = 0;

		ProcessD3D12RasterizerDesc(pipelineDescriptor.rasterizerState, d3d12PipelineStateDescriptor.RasterizerState);

		D3D12_RT_FORMAT_ARRAY& d3d12RTFormatArray = d3d12PipelineStateDescriptor.RenderTargetFormats;

		ProcessD3D12RenderTargetsDesc
		(
			pipelineDescriptor.blendState, pipelineDescriptor.renderTargets,
			d3d12PipelineStateDescriptor.BlendState, d3d12RTFormatArray.RTFormats, d3d12RTFormatArray.NumRenderTargets, d3d12PipelineStateDescriptor.DSVFormat
		);

		ProcessD3D12SampleDesc(pipelineDescriptor.sampleCount, d3d12PipelineStateDescriptor.SampleDesc);

		ProcessD3D12DepthStencilDesc(pipelineDescriptor.depthStencilState, d3d12PipelineStateDescriptor.DepthStencilState);
		
		d3d12PipelineStateDescriptor.CachedPSO = {};
		d3d12PipelineStateDescriptor.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
		
		const crstl::span<const ShaderBytecodeHandle>& bytecodes = meshShaderBytecode.GetBytecodes();
		
		d3d12PipelineStateDescriptor.AS = {};
		d3d12PipelineStateDescriptor.MS = {};
		d3d12PipelineStateDescriptor.PS = {};
		
		for (uint32_t i = 0; i < bytecodes.size(); ++i)
		{
			const crgfx::ShaderBytecodeHandle& bytecode = bytecodes[i];
		
			switch (bytecode->GetShaderStage())
			{
				case crgfx::ShaderStage::Amplification: d3d12PipelineStateDescriptor.AS = { bytecode->GetBytecode().data(), bytecode->GetBytecode().size() }; break;
				case crgfx::ShaderStage::Mesh:          d3d12PipelineStateDescriptor.MS = { bytecode->GetBytecode().data(), bytecode->GetBytecode().size() }; break;
				case crgfx::ShaderStage::Pixel:         d3d12PipelineStateDescriptor.PS = { bytecode->GetBytecode().data(), bytecode->GetBytecode().size() }; break;
				default: break;
			}
		}
		
		// Get root signature from the global root signature repository
		m_d3d12RootSignature = d3d12PipelineStateDescriptor.RootSignature = d3d12RenderDevice->GetD3D12MeshRootSignature();
		
		D3D12_PIPELINE_STATE_STREAM_DESC pipelineDesc = {};
		pipelineDesc.SizeInBytes = sizeof(D3D12_MESH_PIPELINE_STATE_DESC);
		pipelineDesc.pPipelineStateSubobjectStream = &d3d12PipelineStateDescriptor;

		HRESULT hResult = d3d12RenderDevice->GetD3D12Device10()->CreatePipelineState(&pipelineDesc, IID_PPV_ARGS(&m_d3d12PipelineState));
		CrAssertMsg(hResult == S_OK, "Failed to create mesh pipeline");
		
		d3d12RenderDevice->SetD3D12ObjectName(m_d3d12PipelineState, meshShaderBytecode.GetDebugName());
	}

	void MeshPipelineD3D12::Deinitialize()
	{
		m_d3d12PipelineState->Release();
	}

	#if !defined(CR_CONFIG_FINAL)

	void GraphicsPipelineD3D12::RecompilePS(IDevice* renderDevice, const GraphicsShaderBytecode& graphicsShaderBytecode)
	{
		Deinitialize();
		Initialize(static_cast<DeviceD3D12*>(renderDevice), m_pipelineDescriptor, graphicsShaderBytecode, m_vertexDescriptor);
	}

	void ComputePipelineD3D12::RecompilePS(IDevice* renderDevice, const ComputeShaderBytecode& computeShaderBytecode)
	{
		Deinitialize();
		Initialize(static_cast<DeviceD3D12*>(renderDevice), computeShaderBytecode);
	}

	void MeshPipelineD3D12::RecompilePS(IDevice* renderDevice, const MeshShaderBytecode& meshShaderBytecode)
	{
		Deinitialize();
		Initialize(static_cast<DeviceD3D12*>(renderDevice), m_pipelineDescriptor, meshShaderBytecode);
	}

	#endif
};