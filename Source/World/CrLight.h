#pragma once

#include "Core/CrTypedId.h"

#include "World/CrEntity.h"

#include "hlsl++/matrix_float_type.h"

class CrLight;
using CrLightID = CrTypedID<CrLight, uint32_t>;

namespace LightType
{
	enum T
	{
		Point,
		Spot,
		Capsule,
		Quad,
		Directional
	};
};

class CrLight final : public CrEntity
{
public:

	CrLight()
		: m_colorIntensity(1.0f, 1.0f, 1.0f, 1.0f)
		, m_falloffRadius(1.0f)
		, m_type(LightType::Point)
	{
	}

	void SetFalloffRadius(float falloffRadius)
	{
		m_falloffRadius = falloffRadius;
	}

private:

	float4 m_colorIntensity;

	float m_falloffRadius;

	LightType::T m_type;
};