#pragma once

#include "World/CrEntity.h"

#include "World/CrModelInstance.h"

#include "World/CrCamera.h"

#include "Graphics/CrCPUStackAllocator.h"

#include "Graphics/CrRenderList.h"

#include "crstl/intrusive_ptr.h"

namespace crntt
{
	// Notes on World:

	// Let's start out with a system that has entities, and entities are parented to other entities
	// We'll require attachments later that don't need a transform, like scripts and other behavior
	// The reason for having entities by default is that most objects in the world such as lights,
	// model instances, etc have transforms, so we assume that for those

	// Entity list
	// - Model Instance
	// - Light
	// - Camera
	// - Volumes (fog, reflections, etc)
	// - Post effect setting areas
	
	// Pending things to do are turn the RenderWorld into the world, or at least have a member of RenderWorld within the world
	// That will manage the entities that participate in rendering the world such as lights, volumes, model instances, etc
	// All of these are entities, and if we want them all to track each other we parent them somewhere. Parenting means having
	// an index or a pointer to a child. This parenting updates transforms and nothing else. Once transforms are updated, each
	// object renders itself autonomously

	class World : public crstl::intrusive_ptr_interface_delete
	{
	public:

		World()
			: m_modelInstanceCount(0)
		{
			m_modelInstances.resize(1024); // TODO Fix this, create a pool or something
		}

		// For now the ID is just going to be the index, we can make that as complicated as we like later
		ModelInstance& GetModelInstance(crntt::ModelInstanceID modelInstanceID)
		{
			return m_modelInstances[modelInstanceID.id];
		}

		crntt::ModelInstanceID CreateModelInstance()
		{
			size_t availableIndex = m_modelInstancesActive.find_first_zero();

			// TODO This is pool behavior. We probably want a pool of objects that we can create/destroy/reuse, etc
			ModelInstanceID instanceID((uint32_t)availableIndex);
			crstl_placement_new(&m_modelInstances[availableIndex]) ModelInstance(instanceID);

			m_modelInstancesActive.set(availableIndex);
			m_modelInstanceCount++;
			return instanceID;
		}

		void DestroyModelInstance(crntt::ModelInstanceID modelInstanceID)
		{
			// Destroy the model instance
			m_modelInstancesActive.set(modelInstanceID.id, false);
			m_modelInstances[modelInstanceID.id].~ModelInstance();
			m_modelInstanceCount--;
		}

		CameraHandle GetActiveCamera() const
		{
			return m_activeCamera;
		}

		void SetActiveCamera(const CameraHandle& camera)
		{
			m_activeCamera = camera;
		}

		void BeginRendering(const crstl::intrusive_ptr<CrCPUStackAllocator>& renderingStream)
		{
			m_renderingStream = renderingStream;
		}

		void EndRendering()
		{
			for (CrRenderList& renderList : m_renderLists)
			{
				renderList.Clear();
			}
		}

		void ComputeVisibilityAndRenderPackets();

		const CrRenderList& GetRenderList(CrRenderListUsage::T usage) const { return m_renderLists[usage]; }

		bool HasRenderList(CrRenderListUsage::T usage) const { return m_renderLists[usage].Size() > 0; }

	private:

		uint32_t m_modelInstanceCount;

		crstl::bitset<1024, uint64_t> m_modelInstancesActive;

		crstl::fixed_vector<ModelInstance, 1024> m_modelInstances;

		//crstl::vector<CrLight> m_lights;

		//crstl::vector<CrEntity> m_rootEntities;

		crntt::CameraHandle m_activeCamera;

		// Rendering Related

		crstl::intrusive_ptr<CrCPUStackAllocator> m_renderingStream;

		// Render lists containing visible rendering packets

		CrRenderList m_renderLists[CrRenderListUsage::Count];

#if defined(CR_EDITOR)

	public:

		void SetMouseSelectionEnabled(bool enable, const crgfx::Rectangle& boundingRectangle);

		bool GetMouseSelectionEnabled() const;

	private:

		bool m_computeMouseSelection = false;

		crgfx::Rectangle m_mouseSelectionBoundingRectangle;
#endif
	};

	class World;
	using WorldHandle = crstl::intrusive_ptr<World>;
};
