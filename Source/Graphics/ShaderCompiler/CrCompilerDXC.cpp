#include "Graphics/ShaderCompiler/CrShaderCompiler_pch.h"

#include "CrCompilerDXC.h"

// SPIR-V Reflection
#include <spirv_reflect.h>

// DXIL Reflection
#pragma warning(push)
#pragma warning(disable : 5204)
#include <atlbase.h> // Common COM helpers.

// Make sure we use version in dependencies of these two files
#include "inc/dxcapi.h"
#include "inc/d3d12shader.h"
#pragma warning(pop)

#include "CrShaderCompiler.h"

#include "Graphics/CrGraphics.h"
#include "Graphics/CrShaderReflectionHeader.h"

#include "Core/Streams/CrFileStream.h"
#include "Core/CrHash.h"

#include "CrShaderCompilerUtilities.h"

#include "crstl/atomic.h"
#include "crstl/open_hashmap.h"

// DXC Argument handling
static const wchar_t* DXCArgumentWarningsAsErrors  = L"-WX";
static const wchar_t* DXCArgumentOptimization0     = L"-O0";
static const wchar_t* DXCArgumentOptimization1     = L"-O1";
static const wchar_t* DXCArgumentOptimization2     = L"-O2";
static const wchar_t* DXCArgumentOptimization3     = L"-O3";
static const wchar_t* DXCArgumentEnableDebug       = L"-Zi";

//static const wchar_t* DXCArgumentSkipValidation    = L"-Vd";
static const wchar_t* DXCArgumentSkipOptimizations = L"-Od";

static const wchar_t* DXCArgumentEntryPoint        = L"-E";
static const wchar_t* DXCArgumentShaderProfile     = L"-T";
static const wchar_t* DXCArgumentDefine            = L"-D";
static const wchar_t* DXCArgumentAllResourcesBound = L"-all-resources-bound";

const wchar_t* GetDXCShaderProfile(crgfx::ShaderStage::T shaderStage)
{
	switch (shaderStage)
	{
		case crgfx::ShaderStage::Vertex:         return L"vs_6_6";
		case crgfx::ShaderStage::Geometry:       return L"gs_6_6";
		case crgfx::ShaderStage::Hull:           return L"hs_6_6";
		case crgfx::ShaderStage::Domain:         return L"ds_6_6";
		case crgfx::ShaderStage::Pixel:          return L"ps_6_6";
		case crgfx::ShaderStage::Compute:        return L"cs_6_6";
		case crgfx::ShaderStage::Amplification:  return L"as_6_6";
		case crgfx::ShaderStage::Mesh:           return L"ms_6_6";
		case crgfx::ShaderStage::RootSignature:  return L"rootsig_1_0";
		default: return L"";
	}
}

// We assign a number of bind points to each shader stage
// We do a tight packing later so the values on them don't matter
// Bindpoints cannot exceed 256 as we store them in 8 bits
static uint32_t GetShaderStageBindpointNamespace(crgfx::ShaderStage::T shaderStage)
{
	// We can have up to 64 simultaneous resources in each stage
	switch (shaderStage)
	{
		case crgfx::ShaderStage::Vertex:   return 0; // 64
		case crgfx::ShaderStage::Pixel:    return 64; // 64
		case crgfx::ShaderStage::Geometry: return 128; // 32
		case crgfx::ShaderStage::Hull:     return 160; // 32
		case crgfx::ShaderStage::Domain:   return 192; // 32
		case crgfx::ShaderStage::Compute:  return 0; // Doesn't clash with any namespace
		default: return 0;
	}
}

class CrDxcIncludeHandler : public IDxcIncludeHandler
{
public:

	CrDxcIncludeHandler(CComPtr<IDxcUtils> dxcUtils) : m_dxcUtils(dxcUtils) {}

	virtual ~CrDxcIncludeHandler() {}

	ULONG STDMETHODCALLTYPE AddRef() override
	{
		return (ULONG)++m_dwRef;
	}

	ULONG STDMETHODCALLTYPE Release() override
	{
		ULONG result = (ULONG)--m_dwRef;
		if (result == 0)
		{
			delete this;
		}

		return result;
	}

	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID /*iid*/, void** /*ppvObject*/) override
	{
		//return DoBasicQueryInterface<IDxcIncludeHandler>(this, iid, ppvObject);
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE LoadSource(LPCWSTR pFilename, IDxcBlob** ppIncludeSource) override
	{
		auto includeFileIter = m_includeFiles.find(crstl::wstring(pFilename));
		if (includeFileIter == m_includeFiles.end())
		{
			crstl::string filename;
			filename.append_convert<wchar_t>(pFilename);

			if (crstl::file file = crstl::file(filename.c_str(), crstl::file_flags::read))
			{
				crstl::string includeString;
				includeString.resize(file.get_size());
				file.read(includeString.data(), (uint32_t)includeString.size());

				CComPtr<IDxcBlobEncoding> dxcIncludeBlob;
				m_dxcUtils->CreateBlob(includeString.data(), (uint32_t)includeString.size(), 0, &dxcIncludeBlob);
				m_includeFiles.insert(crstl::wstring(pFilename), dxcIncludeBlob);

				*ppIncludeSource = dxcIncludeBlob;
				(*ppIncludeSource)->AddRef();
			}
			else
			{
				return E_FAIL;
			}
		}
		else
		{
			*ppIncludeSource = includeFileIter->second;
			(*ppIncludeSource)->AddRef();
		}

		return S_OK;
	}

private:

	crstl::open_hashmap<crstl::wstring, CComPtr<IDxcBlobEncoding>> m_includeFiles;

	CComPtr<IDxcUtils> m_dxcUtils;

	crstl::atomic<uint32_t> m_dwRef = 0;
};

// This code was adapted from spirv_reflect utils/stripper.cpp
// Removes the PDB instructions
bool SpvStripDebugData(crstl::vector<uint32_t>& spirvData)
{
	// https://www.khronos.org/registry/SPIR-V/specs/unified1/SPIRV.pdf
	const uint32_t kHeaderLength = 5;
	const uint32_t kMagicNumber = 0x07230203u;
	const uint32_t kExtensionOpcode = 10;
	const uint32_t kSourceContinuedOpcode = 2;
	const uint32_t kSourceOpcode = 3;
	const uint32_t kStringOpcode = 7;
	const uint32_t kLineOpcode = 8;
	const uint32_t kModuleProcessedOpcode = 330;
	const uint32_t kDecorateIdOpcode = 332;
	const uint32_t kDecorateStringOpcode = 5632;
	const uint32_t kMemberDecorateStringOpcode = 5633;
	const uint32_t kCounterBufferDecoration = 5634;
	const uint32_t kUserTypeGOOGLEDecoration = 5636;

	// Treat original data as uint32_t as that is more natural for SPIR-V handling
	uint32_t* data = (uint32_t*)spirvData.data();
	size_t length = spirvData.size();

	// Make sure we at least have a header and the magic number is correct
	if (!data || length < kHeaderLength || data[0] != kMagicNumber)
	{
		return false;
	}

	crstl::vector<uint32_t> intermediateSpirv;
	intermediateSpirv.reserve(length);

	for (uint32_t i = 0; i < kHeaderLength; ++i)
	{
		intermediateSpirv.push_back(data[i]);
	}

	for (uint32_t pos = kHeaderLength; pos < length;)
	{
		const uint32_t inst_len = (data[pos] >> 16);
		const uint32_t opcode = data[pos] & 0x0000ffffu;

		bool skip = false;
		if
		(
			opcode == kDecorateStringOpcode ||
			opcode == kMemberDecorateStringOpcode ||
			opcode == kSourceContinuedOpcode ||
			opcode == kSourceOpcode ||
			opcode == kStringOpcode ||
			opcode == kLineOpcode ||
			opcode == kModuleProcessedOpcode
		)
		{
			skip = true;
		}
		else if (opcode == kDecorateIdOpcode)
		{
			if (pos + 2 >= length)
			{
				return false;
			}
		
			if (data[pos + 2] == kCounterBufferDecoration || data[pos + 2] == kUserTypeGOOGLEDecoration)
			{
				skip = true;
			}
		}
		else if (opcode == kExtensionOpcode)
		{
			if (pos + 1 >= length)
			{
				return false;
			}
		
			const char* ext_name = reinterpret_cast<const char*>(&data[pos + 1]);
			if (0 == std::strcmp(ext_name, "SPV_GOOGLE_decorate_string") ||
				0 == std::strcmp(ext_name, "SPV_GOOGLE_hlsl_functionality1") ||
				0 == std::strcmp(ext_name, "SPV_GOOGLE_user_type"))
			{
				skip = true;
			}
		}

		if (!skip)
		{
			for (uint32_t i = 0; i < inst_len; ++i)
			{
				intermediateSpirv.push_back(data[pos + i]);
			}
		}

		pos += inst_len;
	}

	spirvData = intermediateSpirv;

	return true;
}

// Compile a given shader using the dxcompiler API
bool CompileShaderDXC
(
	const CompilationDescriptor& compilationDescriptor,
	const CComPtr<IDxcCompiler3>& dxcCompiler,
	const CComPtr<CrDxcIncludeHandler>& dxcIncludeHandler,
	CComPtr<IDxcResult>& dxcCompilationResult,
	crstl::string& compilationStatus
)
{
	if (crstl::file sourceCodeFile = crstl::file(compilationDescriptor.inputPath.c_str(), crstl::file_flags::read))
	{
		// Read in source code
		crstl::vector<uint8_t> sourceCode;

		sourceCode.resize(sourceCodeFile.get_size());
		sourceCodeFile.read(sourceCode.data(), sourceCode.size());

		DxcBuffer sourceCodeBuffer = { sourceCode.data(), (uint32_t)sourceCode.size(), 0 };

		// Add command line parameters. These are the same as the ones DXC uses
		crstl::wstring wInputPath;
		wInputPath.append_convert(compilationDescriptor.inputPath.c_str());
		crstl::wstring wEntryPoint;
		wEntryPoint.append_convert(compilationDescriptor.entryPoint.c_str());

		crstl::vector<const wchar_t*> arguments =
		{
			DXCArgumentWarningsAsErrors, // Warnings as errors
			DXCArgumentEnableDebug, // Add debug data (for PDBs)
			DXCArgumentAllResourcesBound, // Assume all resources are bound correctly
			wInputPath.c_str(),
			DXCArgumentShaderProfile,
			GetDXCShaderProfile(compilationDescriptor.shaderStage),
			DXCArgumentEntryPoint,
			wEntryPoint.c_str()
		};

		switch (compilationDescriptor.optimization)
		{
			case OptimizationLevel::O3:
				arguments.push_back(DXCArgumentOptimization3); break;
			case OptimizationLevel::O2:
				arguments.push_back(DXCArgumentOptimization2); break;
			case OptimizationLevel::O1:
				arguments.push_back(DXCArgumentOptimization1); break;
			case OptimizationLevel::O0:
				arguments.push_back(DXCArgumentOptimization0); break;
			case OptimizationLevel::None:
				arguments.push_back(DXCArgumentSkipOptimizations); break;
			default:
				arguments.push_back(DXCArgumentOptimization3);
		}

		// Set Vulkan-specific options here
		if (compilationDescriptor.graphicsApi == crgfx::GraphicsApi::Vulkan)
		{
			arguments.push_back(L"-spirv");
			arguments.push_back(L"-fspv-target-env=vulkan1.3");

			// Simplify our lives by assuming an unknown format for storage images. Revisit if we come across hardware that doesn't support or benefits greatly from specifying these formats manually
			arguments.push_back(L"-fspv-use-unknown-image-format");

			// Sometimes DXC decides that a resource declaration is malformed and drops all resources from the compiled shader. What's worse, it doesn't error out or produce any meaningful message, but
			// now we cannot extract metadata from it, and the build fails due to it. This prevents all that and produces useful metadata, so only an actual compilation error can fail
			if (compilationDescriptor.metadata)
			{
				arguments.push_back(L"-fspv-preserve-bindings");
			}

			if (compilationDescriptor.shaderStage == crgfx::ShaderStage::Mesh || compilationDescriptor.shaderStage == crgfx::ShaderStage::Amplification)
			{
				arguments.push_back(L"-fspv-extension=SPV_EXT_mesh_shader");
			}
		}

		arguments.push_back(L"-Wno-effects-syntax");

		// Include defines here
		crstl::vector<crstl::wstring> wDefines;
		wDefines.resize(compilationDescriptor.defines.size());

		for (uint32_t i = 0; i < compilationDescriptor.defines.size(); ++i)
		{
			wDefines[i].append_convert(compilationDescriptor.defines[i]);
			arguments.push_back(DXCArgumentDefine);
			arguments.push_back(wDefines[i].c_str());
		}

		HRESULT compileHResult = dxcCompiler->Compile(&sourceCodeBuffer, arguments.data(), (uint32_t)arguments.size(), dxcIncludeHandler, IID_PPV_ARGS(&dxcCompilationResult));

		if (dxcCompilationResult)
		{
			HRESULT statusHResult;
			dxcCompilationResult->GetStatus(&statusHResult);

			if (compileHResult != S_OK || statusHResult != S_OK)
			{
				IDxcBlobUtf8* errorMessage = nullptr;
				dxcCompilationResult->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errorMessage), nullptr);

				if (errorMessage)
				{
					compilationStatus += errorMessage->GetStringPointer();
				}

				if (compilationStatus.find("missing entry point") != crstl::string::npos)
				{
					compilationStatus.erase_all('\n');
					compilationStatus.append_sprintf(" (%s)", compilationDescriptor.entryPoint.c_str());
				}

				return false;
			}
			else
			{
				return true;
			}
		}
		else
		{
			compilationStatus.append("Unknown compilation error\n");
			return false;
		}
	}
	else
	{
		compilationStatus.append_sprintf("Error: Could not find file %s\n", compilationDescriptor.inputPath.c_str());
		return false;
	}
}

crgfx::ShaderResourceType::T GetShaderResourceType(const SpvReflectDescriptorBinding& spvDescriptorBinding)
{
	switch (spvDescriptorBinding.descriptor_type)
	{
		case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
			return crgfx::ShaderResourceType::ConstantBuffer;
		case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
			return crgfx::ShaderResourceType::Texture;
		case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER:
			return crgfx::ShaderResourceType::Sampler;
		case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER:
		{
			if (spvDescriptorBinding.resource_type == SPV_REFLECT_RESOURCE_FLAG_UAV)
			{
				return crgfx::ShaderResourceType::RWStorageBuffer;
			}
			else
			{
				return crgfx::ShaderResourceType::StorageBuffer;
			}
		}
		case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE:
			return crgfx::ShaderResourceType::RWTexture;
		case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
			return crgfx::ShaderResourceType::TypedBuffer;
		case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
			return crgfx::ShaderResourceType::RWTypedBuffer;
		default:
			return crgfx::ShaderResourceType::Count;
	}
}

crgfx::ShaderInterfaceBuiltinType::T GetShaderInterfaceType(const SpvReflectInterfaceVariable& spvInterfaceVariable)
{
	switch (spvInterfaceVariable.built_in)
	{
		case SpvBuiltIn::SpvBuiltInPosition: return crgfx::ShaderInterfaceBuiltinType::Position;
		case SpvBuiltIn::SpvBuiltInFragCoord: return crgfx::ShaderInterfaceBuiltinType::Position;
		case SpvBuiltIn::SpvBuiltInBaseInstance: return crgfx::ShaderInterfaceBuiltinType::BaseInstance;
		case SpvBuiltIn::SpvBuiltInInstanceIndex: return crgfx::ShaderInterfaceBuiltinType::InstanceId;
		case SpvBuiltIn::SpvBuiltInVertexIndex: return crgfx::ShaderInterfaceBuiltinType::VertexId;
		case SpvBuiltIn::SpvBuiltInFragDepth: return crgfx::ShaderInterfaceBuiltinType::Depth;
		case SpvBuiltIn::SpvBuiltInFrontFacing: return crgfx::ShaderInterfaceBuiltinType::IsFrontFace;

		case SpvBuiltIn::SpvBuiltInWorkgroupId: return crgfx::ShaderInterfaceBuiltinType::GroupId;
		case SpvBuiltIn::SpvBuiltInLocalInvocationId: return crgfx::ShaderInterfaceBuiltinType::GroupThreadId;
		case SpvBuiltIn::SpvBuiltInLocalInvocationIndex: return crgfx::ShaderInterfaceBuiltinType::GroupIndex;
		case SpvBuiltIn::SpvBuiltInGlobalInvocationId: return crgfx::ShaderInterfaceBuiltinType::DispatchThreadId;

		default:
			return crgfx::ShaderInterfaceBuiltinType::None;
	}
}

void InsertResourceIntoHeader(CrShaderReflectionHeader& reflectionHeader, const CrShaderReflectionResource& resource)
{
	switch (resource.type)
	{
		case crgfx::ShaderResourceType::ConstantBuffer:
			reflectionHeader.constantBuffers.push_back(resource);
			break;
		case crgfx::ShaderResourceType::Sampler:
			reflectionHeader.samplers.push_back(resource);
			break;
		case crgfx::ShaderResourceType::Texture:
			reflectionHeader.textures.push_back(resource);
			break;
		case crgfx::ShaderResourceType::RWTexture:
			reflectionHeader.rwTextures.push_back(resource);
			break;
		case crgfx::ShaderResourceType::StorageBuffer:
			reflectionHeader.storageBuffers.push_back(resource);
			break;
		case crgfx::ShaderResourceType::RWStorageBuffer:
			reflectionHeader.rwStorageBuffers.push_back(resource);
			break;
		case crgfx::ShaderResourceType::RWTypedBuffer:
			reflectionHeader.rwTypedBuffers.push_back(resource);
			break;
		default: // TODO Handle Data Buffers
			break;
	}
}

bool CrCompilerDXC::HLSLtoSPIRV(const CompilationDescriptor& compilationDescriptor, crstl::vector<uint32_t>& bytecode, crstl::string& compilationStatus)
{
	CComPtr<IDxcUtils> dxcUtils;
	DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&dxcUtils));

	CComPtr<IDxcCompiler3> dxcCompiler;
	DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&dxcCompiler));

	CComPtr<CrDxcIncludeHandler> dxcIncludeHandler = new CrDxcIncludeHandler(dxcUtils);

	CComPtr<IDxcResult> dxcCompilationResult;
	const_cast<CompilationDescriptor&>(compilationDescriptor).graphicsApi = crgfx::GraphicsApi::Vulkan;
	bool compilationResult = CompileShaderDXC(compilationDescriptor, dxcCompiler, dxcIncludeHandler, dxcCompilationResult, compilationStatus);

	if (compilationResult)
	{
		CComPtr<IDxcBlob> compilationResultBlob;
		dxcCompilationResult->GetResult(&compilationResultBlob);

		bytecode = crstl::vector<uint32_t>
		(
			(uint32_t*)compilationResultBlob->GetBufferPointer(),
			(uint32_t*)compilationResultBlob->GetBufferPointer() + compilationResultBlob->GetBufferSize() / 4
		);

		return true;
	}
	else
	{
		return false;
	}
}

bool CrCompilerDXC::HLSLtoSPIRV(const CompilationDescriptor& compilationDescriptor, crstl::string& compilationStatus)
{
	crstl::vector<uint32_t> spirvBytecode;
	if (CrCompilerDXC::HLSLtoSPIRV(compilationDescriptor, spirvBytecode, compilationStatus))
	{
		CrHash shaderHash = CrHash(spirvBytecode.data(), spirvBytecode.size_bytes());

		// Create platform-independent reflection data from the platform-specific reflection
		SpvReflectShaderModule shaderModule;
		SpvReflectResult reflectResult = spvReflectCreateShaderModule(spirvBytecode.size_bytes(), spirvBytecode.data(), &shaderModule);

		if (reflectResult != SPV_REFLECT_RESULT_SUCCESS)
		{
			compilationStatus += "Failed shader reflection";
			return false;
		}

		CrShaderReflectionHeader reflectionHeader;
		reflectionHeader.entryPoint = shaderModule.entry_point_name;
		reflectionHeader.shaderStage = compilationDescriptor.shaderStage;
		reflectionHeader.bytecodeHash = shaderHash.GetHash();

		// Remap the assigned binding points to the ones for each stage
		uint32_t currentBindPoint = GetShaderStageBindpointNamespace(compilationDescriptor.shaderStage);

		for (uint32_t i = 0; i < shaderModule.descriptor_binding_count; ++i)
		{
			const SpvReflectDescriptorBinding& binding = shaderModule.descriptor_bindings[i];

			if (binding.accessed)
			{
				uint32_t remappedBinding = currentBindPoint;

				CrShaderReflectionResource resource;
				resource.name = binding.name;
				resource.type = GetShaderResourceType(binding);

				// Register the binding and make sure the shader knows about it too
				resource.bindPoint = (uint8_t)remappedBinding;

				spirvBytecode[binding.word_offset.binding] = remappedBinding;

				InsertResourceIntoHeader(reflectionHeader, resource);

				currentBindPoint++;
			}
		}

		const auto ProcessInterfaceVariables = []
		(
			uint32_t variableCount,
			SpvReflectInterfaceVariable** variables,
			crstl::vector<CrShaderInterfaceVariable>& interfaceVariables)
		{
			for (uint32_t i = 0; i < variableCount; ++i)
			{
				const SpvReflectInterfaceVariable& spvInterfaceVariable = *variables[i];
				CrShaderInterfaceVariable interfaceVariable;
				if (spvInterfaceVariable.name)
				{
					const char* lastDot = strrchr(spvInterfaceVariable.name, '.');
					interfaceVariable.name = lastDot ? lastDot + 1 : spvInterfaceVariable.name;
				}
				interfaceVariable.type = GetShaderInterfaceType(spvInterfaceVariable);
				interfaceVariable.bindPoint = (uint8_t)spvInterfaceVariable.location;
				interfaceVariables.push_back(interfaceVariable);
			}
		};

		ProcessInterfaceVariables(shaderModule.input_variable_count, shaderModule.input_variables, reflectionHeader.stageInputs);

		ProcessInterfaceVariables(shaderModule.output_variable_count, shaderModule.output_variables, reflectionHeader.stageOutputs);

		// It's fine to do this all the time as they are properly initialized to 0 for shaders that don't care about it
		reflectionHeader.threadGroupSizeX = shaderModule.entry_points[0].local_size.x;
		reflectionHeader.threadGroupSizeY = shaderModule.entry_points[0].local_size.y;
		reflectionHeader.threadGroupSizeZ = shaderModule.entry_points[0].local_size.z;

		// The PDB mechanism for SPIR-V is not the same as DXIL because SPIR-V doesn't have a defined PDB format
		// Renderdoc recommends having two copies, one with debug information, the other without, and creating an
		// association at module load time
		{
			CrFixedPath pdbFilePath = CrShaderCompiler::GetPDBDirectory(compilationDescriptor.platform, compilationDescriptor.graphicsApi);
			pdbFilePath /= crstl::string(shaderHash.GetHash()).c_str();
			pdbFilePath.replace_extension(".pdb");

			if (crstl::file pdbFile = crstl::file(pdbFilePath.c_str(), crstl::file_flags::force_create | crstl::file_flags::write))
			{
				pdbFile.write(spirvBytecode.data(), spirvBytecode.size_bytes());
			}
		}

		// This doesn't strip the reflection data we need to create the reflection header
		SpvStripDebugData(spirvBytecode);

		// Write reflection header and shader bytecode
		CrWriteFileStream writeFileStream(compilationDescriptor.outputPath.c_str());
		writeFileStream << reflectionHeader;

		// Reinterpret our current vector as a uint8_t vector to serialize back in
		crstl::vector<uint8_t> uint8Bytecode(crstl_move(spirvBytecode));
		writeFileStream << uint8Bytecode;

		return true;
	}
	else
	{
		return false;
	}
}

crgfx::ShaderResourceType::T GetShaderResourceType(const D3D12_SHADER_INPUT_BIND_DESC& resourceBindingDescriptor)
{
	switch (resourceBindingDescriptor.Type)
	{
		case D3D_SIT_CBUFFER:
			return crgfx::ShaderResourceType::ConstantBuffer;
		case D3D_SIT_TEXTURE:
			if (resourceBindingDescriptor.Dimension == D3D_SRV_DIMENSION_BUFFER)
			{
				return crgfx::ShaderResourceType::TypedBuffer;
			}
			else
			{
				return crgfx::ShaderResourceType::Texture;
			}
		case D3D_SIT_SAMPLER:
			return crgfx::ShaderResourceType::Sampler;
		case D3D_SIT_UAV_RWTYPED:
			if (resourceBindingDescriptor.Dimension == D3D_SRV_DIMENSION_BUFFER)
			{
				return crgfx::ShaderResourceType::RWTypedBuffer;
			}
			else
			{
				return crgfx::ShaderResourceType::RWTexture;
			}
		case D3D_SIT_STRUCTURED:
		case D3D_SIT_BYTEADDRESS:
			return crgfx::ShaderResourceType::StorageBuffer;
		case D3D_SIT_UAV_RWSTRUCTURED:
		case D3D_SIT_UAV_RWBYTEADDRESS:
		case D3D_SIT_UAV_APPEND_STRUCTURED:
		case D3D_SIT_UAV_CONSUME_STRUCTURED:
		case D3D_SIT_UAV_RWSTRUCTURED_WITH_COUNTER:
			return crgfx::ShaderResourceType::RWStorageBuffer;
		default:
			return crgfx::ShaderResourceType::Count;
	}
}

crgfx::ShaderInterfaceBuiltinType::T GetShaderInterfaceType(const D3D12_SIGNATURE_PARAMETER_DESC& d3dSignatureParameter)
{
	switch (d3dSignatureParameter.SystemValueType)
	{
		case D3D_NAME_UNDEFINED: return crgfx::ShaderInterfaceBuiltinType::None;
		case D3D_NAME_POSITION: return crgfx::ShaderInterfaceBuiltinType::Position;
		case D3D_NAME_INSTANCE_ID: return crgfx::ShaderInterfaceBuiltinType::InstanceId;
		case D3D_NAME_VERTEX_ID: return crgfx::ShaderInterfaceBuiltinType::VertexId;
		case D3D_NAME_DEPTH: return crgfx::ShaderInterfaceBuiltinType::Depth;
		case D3D_NAME_IS_FRONT_FACE: return crgfx::ShaderInterfaceBuiltinType::IsFrontFace;

		default:
			return crgfx::ShaderInterfaceBuiltinType::None;
	}
}

bool CrCompilerDXC::HLSLtoDXIL(const CompilationDescriptor& compilationDescriptor, crstl::string& compilationStatus)
{
	CComPtr<IDxcUtils> dxcUtils;
	DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&dxcUtils));

	CComPtr<IDxcCompiler3> dxcCompiler;
	DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&dxcCompiler));
	
	CComPtr<CrDxcIncludeHandler> dxcIncludeHandler = new CrDxcIncludeHandler(dxcUtils);
	
	CComPtr<IDxcResult> dxcCompilationResult;
	bool compilationResult = CompileShaderDXC(compilationDescriptor, dxcCompiler, dxcIncludeHandler, dxcCompilationResult, compilationStatus);

	if(compilationResult)
	{
		CComPtr<IDxcBlob> shaderBlob = nullptr;
		CComPtr<IDxcBlobUtf16> shaderName = nullptr;
		dxcCompilationResult->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&shaderBlob), &shaderName);

		crstl::vector<uint8_t> bytecode
		(
			(uint8_t*)shaderBlob->GetBufferPointer(),
			(uint8_t*)shaderBlob->GetBufferPointer() + shaderBlob->GetBufferSize()
		);

		CrShaderReflectionHeader reflectionHeader;
		reflectionHeader.entryPoint = compilationDescriptor.entryPoint;
		reflectionHeader.shaderStage = compilationDescriptor.shaderStage;
		//reflectionHeader.bytecodeHash = shaderHash.GetHash();

		if (compilationDescriptor.shaderStage != crgfx::ShaderStage::RootSignature)
		{
			// Store PDB in PDB directory assigned by DXC. It's a hash PIX and renderdoc know how to find
			CComPtr<IDxcBlob> pdbBlob = nullptr;
			CComPtr<IDxcBlobUtf16> pdbName = nullptr;
			dxcCompilationResult->GetOutput(DXC_OUT_PDB, IID_PPV_ARGS(&pdbBlob), &pdbName);

			if (pdbBlob)
			{
				IDxcBlobUtf8* pdbNameAsUtf8 = nullptr;
				dxcUtils->GetBlobAsUtf8(pdbName, &pdbNameAsUtf8);

				const CrFixedPath& pdbDirectory = CrShaderCompiler::GetPDBDirectory(compilationDescriptor.platform, compilationDescriptor.graphicsApi);
				CrFixedPath pdbFilePath = pdbDirectory / pdbNameAsUtf8->GetStringPointer();

				if (crstl::file pdbFile = crstl::file(pdbFilePath.c_str(), crstl::file_flags::force_create | crstl::file_flags::write))
				{
					pdbFile.write(pdbBlob->GetBufferPointer(), pdbBlob->GetBufferSize());
				}
			}

			DxcBuffer buffer = { bytecode.data(), bytecode.size(), 0 };

			CComPtr<ID3D12ShaderReflection> pReflection;
			HRESULT reflectionHResult = dxcUtils->CreateReflection(&buffer, IID_PPV_ARGS(&pReflection));

			if (reflectionHResult != S_OK)
			{
				compilationStatus += "Error creating reflection data\n";
				return false;
			}

			// Get reflection interface
			D3D12_SHADER_DESC shaderDescriptor;
			pReflection->GetDesc(&shaderDescriptor);

			for (uint32_t i = 0; i < shaderDescriptor.BoundResources; ++i)
			{
				D3D12_SHADER_INPUT_BIND_DESC resourceDescriptor;
				pReflection->GetResourceBindingDesc(i, &resourceDescriptor);

				CrShaderReflectionResource resource;
				resource.name = resourceDescriptor.Name;
				resource.type = GetShaderResourceType(resourceDescriptor);
				resource.bindPoint = (uint8_t)resourceDescriptor.BindPoint;

				InsertResourceIntoHeader(reflectionHeader, resource);
			}

			const auto ProcessInterfaceVariable = [](const D3D12_SIGNATURE_PARAMETER_DESC& parameterDescriptor, crstl::vector<CrShaderInterfaceVariable>& interfaceVariables)
			{
				if (parameterDescriptor.ReadWriteMask)
				{
					CrShaderInterfaceVariable interfaceVariable;
					if (parameterDescriptor.SystemValueType == D3D_NAME_UNDEFINED)
					{
						interfaceVariable.name = parameterDescriptor.SemanticName;
					}

					interfaceVariable.type = GetShaderInterfaceType(parameterDescriptor);
					interfaceVariable.bindPoint = (uint8_t)parameterDescriptor.Register;
					interfaceVariables.push_back(interfaceVariable);
				}
			};

			for (uint32_t i = 0; i < shaderDescriptor.InputParameters; ++i)
			{
				D3D12_SIGNATURE_PARAMETER_DESC inputParameterDescriptor;
				pReflection->GetInputParameterDesc(i, &inputParameterDescriptor);
				ProcessInterfaceVariable(inputParameterDescriptor, reflectionHeader.stageInputs);
			}

			for (uint32_t i = 0; i < shaderDescriptor.OutputParameters; ++i)
			{
				D3D12_SIGNATURE_PARAMETER_DESC outputParameterDescriptor;
				pReflection->GetOutputParameterDesc(i, &outputParameterDescriptor);
				ProcessInterfaceVariable(outputParameterDescriptor, reflectionHeader.stageOutputs);
			}

			pReflection->GetThreadGroupSize(&reflectionHeader.threadGroupSizeX, &reflectionHeader.threadGroupSizeY, &reflectionHeader.threadGroupSizeZ);
		}

		// Write reflection header out
		CrWriteFileStream writeFileStream(compilationDescriptor.outputPath.c_str());
		writeFileStream << reflectionHeader;
		writeFileStream << bytecode;

		return true;
	}
	else
	{
		return false;
	}
}

bool CrCompilerDXC::PreprocessHLSL(const crstl::string& shaderSource, const crstl::fixed_path512& shadeSourcePath, crstl::string& preprocessedSource)
{
	CComPtr<IDxcUtils> dxcUtils;
	DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&dxcUtils));

	CComPtr<IDxcCompiler3> dxcCompiler;
	DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&dxcCompiler));

	CComPtr<CrDxcIncludeHandler> dxcIncludeHandler = new CrDxcIncludeHandler(dxcUtils);

	DxcBuffer sourceCodeBuffer = { shaderSource.data(), (uint32_t)shaderSource.size(), 0 };
	
	crstl::wstring wInputPath;
	wInputPath.append_convert(shadeSourcePath.c_str());

	crstl::vector<const wchar_t*> arguments =
	{
		wInputPath.c_str(),
		L"-P"
	};

	CComPtr<IDxcResult> dxcCompilationResult;
	HRESULT hResult = dxcCompiler->Compile(&sourceCodeBuffer, arguments.data(), (uint32_t)arguments.size(), dxcIncludeHandler, IID_PPV_ARGS(&dxcCompilationResult));

	if (hResult == S_OK)
	{
		CComPtr<IDxcBlobUtf8> preprocessedShaderBlob = nullptr;
		dxcCompilationResult->GetOutput(DXC_OUT_HLSL, IID_PPV_ARGS(&preprocessedShaderBlob), nullptr);
		preprocessedSource = (const char*)preprocessedShaderBlob->GetBufferPointer();
		return true;
	}
	else
	{
		return false;
	}
}
