#include "CrWorld.h"

#define WORLD_VALIDATION

#if defined(WORLD_VALIDATION)
#define CrWorldAssertMsg(condition, message, ...) CrAssertMsg(condition, message, __VA_ARGS__)
#else
#define CrWorldAssertMsg(condition, message, ...)
#endif

#include "hlsl++/matrix_float.h"

namespace crntt
{
	void World::ComputeVisibilityAndRenderPackets()
	{
		size_t size_words = m_modelInstancesActive.size_words();

		for (size_t w = 0; w < size_words; ++w)
		{
			uint64_t word = m_modelInstancesActive.get_word(w);

			uint32_t baseIndex = uint32_t(m_modelInstancesActive.kBitsPerWord * w);

			while (word != 0)
			{
				// Extract top bit, derive instance index from it, then remove the bit
				uint32_t wordIndex = crstl::firstbitlow_nonzero(word);
				uint32_t instanceIndex = baseIndex + wordIndex;
				word &= (word - 1);

				const crntt::ModelInstance& modelInstance = GetModelInstance(ModelInstanceID(instanceIndex));
				float4x4 transform = modelInstance.GetTransform();

				const CrRenderModelHandle& renderModel = modelInstance.GetRenderModel();
				const CrBoundingBox& modelBoundingBox = renderModel->GetBoundingBox();

				CrWorldAssertMsg(any(modelBoundingBox.extents != 0.0f), "Invalid bounding box extents");

				uint32_t meshCount = renderModel->GetRenderMeshCount();

				// If this mesh is set to do constant size (like for manipulators) we need to scale by the distance in Z to the camera
				if (modelInstance.GetIsConstantSizeOnScreen())
				{
					float4 position = transform[3];
					float3 cameraToPosition = position.xyz - m_activeCamera->GetPosition();
					float distanceToCamera = dot(cameraToPosition, m_activeCamera->GetForwardVector());
					float4x4 scaleMtx = float4x4::scale(distanceToCamera);
					transform = mul(scaleMtx, transform);
					transform[3] = position;
				}

				// Check for instance visibility. Only check if number of instances > 1, otherwise we duplicate work
				if (meshCount > 1)
				{
					CrBoxVertices modelProjectedCorners;
					CrVisibility::ComputeObbProjection(modelBoundingBox, transform, m_activeCamera->GetWorld2ProjectionMatrix(), modelProjectedCorners);

					if (!CrVisibility::AreProjectedPointsOnScreen(modelProjectedCorners))
					{
						continue;
					}
				}

				// Allocate more transforms depending on what the model instance provides
				float4x4* transforms = m_renderingStream->Allocate<float4x4>(1).memory;
				transforms[0] = transform;

				crntt::EntityID entityID = modelInstance.GetEntityID();

				bool isEditorEdgeHighlight = modelInstance.GetIsEdgeHighlight();

				bool computeMouseSelection = GetMouseSelectionEnabled();

				for (uint32_t meshIndex = 0; meshIndex < meshCount; ++meshIndex)
				{
					const auto& meshMaterial = renderModel->GetRenderMeshMaterial(meshIndex);
					const CrRenderMesh* renderMesh = meshMaterial.first.get();
					const CrMaterial* material = meshMaterial.second.get();

					const CrBoundingBox& meshBoundingBox = renderMesh->GetBoundingBox();

					CrBoxVertices meshProjectedCorners;
					CrVisibility::ComputeObbProjection(meshBoundingBox, transform, m_activeCamera->GetWorld2ProjectionMatrix(), meshProjectedCorners);

					// Compute mesh visibility and don't render if outside frustum
					if (!CrVisibility::AreProjectedPointsOnScreen(meshProjectedCorners))
					{
						continue;
					}

					float3 obbCenterWorld = mul(float4(meshBoundingBox.center, 1.0f), transform).xyz;

					float3 cameraToMesh = obbCenterWorld - m_activeCamera->GetPosition();

					float squaredDistance = dot(cameraToMesh, cameraToMesh);

					uint32_t depthUint = *reinterpret_cast<uint32_t*>(&squaredDistance);

					// TODO How to do fading?
					// TODO How to do LOD selection?

					CrRenderPacket mainPacket;
					mainPacket.transforms = transforms;
					mainPacket.renderMesh = renderMesh;
					mainPacket.material = material;
					mainPacket.numInstances = 1;
					mainPacket.extra = nullptr;

					const crgfx::IGraphicsPipeline* transparencyPipeline = renderModel->GetPipeline(meshIndex, CrMaterialPipelineVariant::Transparency).get();
					const crgfx::IGraphicsPipeline* gBufferPipeline = renderModel->GetPipeline(meshIndex, CrMaterialPipelineVariant::GBuffer).get();
					const crgfx::IGraphicsPipeline* debugPipeline = renderModel->GetPipeline(meshIndex, CrMaterialPipelineVariant::Debug).get();

					// The default rendering for everything is opaque. However, the shading model or options in the material
					// can make a material go down the transparency path instead. It doesn't make sense to render the same mesh
					// as both opaque and transparent though
					if (gBufferPipeline)
					{
						mainPacket.pipeline = gBufferPipeline;
						mainPacket.sortKey = CreateStandardSortKey(depthUint, mainPacket.pipeline, renderMesh, material);
						m_renderLists[CrRenderListUsage::GBuffer].AddPacket(mainPacket);
					}
					else if (transparencyPipeline)
					{
						// Create render packets and add to the render lists
						mainPacket.pipeline = transparencyPipeline;
						mainPacket.sortKey = CreateTransparencySortKey(depthUint, mainPacket.pipeline, renderMesh, material);
						m_renderLists[CrRenderListUsage::Transparency].AddPacket(mainPacket);
					}

#if defined(CR_EDITOR)

					if (computeMouseSelection)
					{
						// Compute bounding box in pixel space and check whether the mouse cursor is inside it
						// If it is, add to the mouse selection list. This can cause slowdowns during rendering
						// Speeding it up can also have the added benefit that we could continously do this process
						const float4 uvScale = float4(0.5f, -0.5f, 0.0f, 0.0f);
						const float4 uvBias = float4(0.5f, 0.5f, 0.0f, 0.0f);
						float4 uvPositionMin(1000.0f);
						float4 uvPositionMax(-1000.0f);

						for (uint32_t i = 0; i < meshProjectedCorners.size(); ++i)
						{
							float4 screenPosition = meshProjectedCorners[i] / meshProjectedCorners[i].wwww;
							float4 uvPosition = screenPosition * uvScale + uvBias;
							uvPositionMin = min(uvPositionMin, uvPosition);
							uvPositionMax = max(uvPositionMax, uvPosition);
						}

						float4 resolution = float4(m_activeCamera->GetResolutionWidth(), m_activeCamera->GetResolutionHeight(), 1.0f, 1.0f);
						float4 pixelPositionMin = uvPositionMin * resolution;
						float4 pixelPositionMax = uvPositionMax * resolution;

						if (m_mouseSelectionBoundingRectangle.x >= pixelPositionMin.x &&
							m_mouseSelectionBoundingRectangle.x <= pixelPositionMax.x &&
							m_mouseSelectionBoundingRectangle.y >= pixelPositionMin.y &&
							m_mouseSelectionBoundingRectangle.y <= pixelPositionMax.y)
						{
							mainPacket.pipeline = debugPipeline;
							mainPacket.sortKey = CreateStandardSortKey(depthUint, mainPacket.pipeline, renderMesh, material);
							mainPacket.extra = (void*)(uintptr_t)entityID.id;
							m_renderLists[CrRenderListUsage::MouseSelection].AddPacket(mainPacket);
						}
					}

					if (isEditorEdgeHighlight)
					{
						mainPacket.pipeline = debugPipeline;
						mainPacket.sortKey = CreateStandardSortKey(depthUint, mainPacket.pipeline, renderMesh, material);
						m_renderLists[CrRenderListUsage::EdgeSelection].AddPacket(mainPacket);
					}
#endif
				}
			}
		}

		// Sort the render lists
		for (CrRenderList& renderList : m_renderLists)
		{
			renderList.Sort();
		}
	}

	void World::SetMouseSelectionEnabled(bool enable, const crgfx::Rectangle& boundingRectangle)
	{
		m_computeMouseSelection = enable;
		m_mouseSelectionBoundingRectangle = boundingRectangle;
	}

	bool World::GetMouseSelectionEnabled() const
	{
		return m_computeMouseSelection;
	}
};