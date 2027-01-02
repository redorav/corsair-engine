#pragma once

#include "crstl/sort.h"

typedef uint64_t CrSortKey;

inline CrSortKey CreateStandardSortKey(uint32_t depthUint, const crgfx::IGraphicsPipeline* pipeline, const CrRenderMesh* renderMesh, const CrMaterial* material)
{
	// Sorting is implemented in ascending order, so a lower depth sorts first
	uint64_t depthKey = (uint16_t)(depthUint >> 15); // Take top bits but don't include sign
	uint64_t pipelineKey = (uint16_t)((uintptr_t)pipeline >> 3); // Remove last 3 bits which are likely to be equal
	uint64_t meshKey = (uint16_t)((uintptr_t)renderMesh >> 3);
	uint64_t materialKey = (uint16_t)((uintptr_t)material >> 3);

	// Highest priority is pipeline key, we want to group objects together by pipeline to avoid context rolls
	// Second is resource binding. We want to avoid binding resources again if they haven't changed
	// Third is mesh. We'd like to be able to instance render meshes whenever possible
	// Fourth is depth. Within a drawcall, sort by depth to do front to back
	return
		(pipelineKey << 48) |
		(materialKey << 32) |
		(meshKey << 16) |
		depthKey
		;
}

inline CrSortKey CreateTransparencySortKey(uint32_t depthUint, const crgfx::IGraphicsPipeline* pipeline, const CrRenderMesh* renderMesh, const CrMaterial* material)
{
	uint16_t depthKeyReversed = (uint16_t)(depthUint >> 15); // Take top bits but don't include sign
	depthKeyReversed = 0xffff - depthKeyReversed; // Invert as we're dealing with transparency

	uint64_t depthKey = depthKeyReversed;
	uint64_t pipelineKey = (uint16_t)((uintptr_t)pipeline >> 3); // Remove last 3 bits which are likely to be equal
	uint64_t meshKey = (uint16_t)((uintptr_t)renderMesh >> 3);
	uint64_t materialKey = (uint16_t)((uintptr_t)material >> 3);

	// Highest priority is depth for proper depth sorting, then pipelines, then resources and mesh
	return
		(depthKey << 48) |
		(pipelineKey << 32) |
		(materialKey << 16) |
		meshKey
		;
}

// Everything that is needed to render a packet
struct CrRenderPacket
{
	bool operator < (const CrRenderPacket& other) const { return sortKey < other.sortKey; }

	CrSortKey sortKey;

	float4x4* transforms;
	const CrRenderMesh* renderMesh;
	const CrMaterial* material; // TODO Replace with resource table (textures, constants, etc)
	const crgfx::IGraphicsPipeline* pipeline;
	const void* extra = nullptr; // Use this to piggyback extra data

	// This decides how many instances are rendered of this mesh, and also
	// how many transforms are in the transform array
	uint32_t numInstances;
};

// Render list names. Each render list is populated when processing the model instance
namespace CrRenderListUsage
{
	enum T
	{
		GBuffer,
		Transparency,

		// Editor Render Lists
		MouseSelection,
		EdgeSelection,
		Count
	};
};

// A collection of render packets to be rendered
struct CrRenderList
{
	CrRenderList() {}

	void AddPacket(const CrRenderPacket& renderPacket)
	{
		m_renderPackets.push_back(renderPacket);
	}

	size_t Size() const { return m_renderPackets.size(); }

	void Clear()
	{
		m_renderPackets.clear();
	}

	void Sort();

	template<typename FunctionT>
	void ForEachRenderPacket(const FunctionT& function) const
	{
		for (const CrRenderPacket& renderPacket : m_renderPackets)
		{
			function(renderPacket);
		}
	}

private:

	CrRenderList(const CrRenderList& other) = delete;

	crstl::vector<CrRenderPacket> m_renderPackets;
};

inline void CrRenderList::Sort()
{
	crstl::sort(m_renderPackets.begin(), m_renderPackets.end());
}
