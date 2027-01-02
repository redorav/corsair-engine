#include "CrCamera.h"

#include "Graphics/CrGraphics.h"
#include "Graphics/CrRendererConfig.h"

#include "hlsl++/vector_float.h"
#include "hlsl++/quaternion.h"
#include "hlsl++/matrix_float.h"

namespace crntt
{
	Camera::Camera() : CrEntity()
		, m_projection(CameraProjection::Perspective)
		, m_fovY(60.0f)
		, m_nearPlane(0.1f)
		, m_farPlane(100.0f)
		, m_aspectRatio(1.0f)
		, m_reverseDepth(true)
		, m_resolutionWidth(1)
		, m_resolutionHeight(1)
		, m_world2ViewMatrix(float4x4::identity())
		, m_view2ProjectionMatrix(float4x4::identity())
	{
		m_transform[0].xyz = float3(0, 0, 1);
		m_transform[1].xyz = float3(0, 1, 0);
		m_transform[2].xyz = float3(1, 0, 0);
	}

	Camera::Camera(uint32_t resolutionWidth, uint32_t resolutionHeight, float nearPlane, float farPlane) : CrEntity()
	{
		SetupPerspective(resolutionWidth, resolutionHeight, nearPlane, farPlane);
	}

	void Camera::SetupPerspective(uint32_t resolutionWidth, uint32_t resolutionHeight, float nearPlane, float farPlane)
	{
		// Create a new perspective projection matrix. The height will stay the same while the width will vary as per aspect ratio.
		m_aspectRatio = (float)resolutionWidth / (float)resolutionHeight;
		//float left = -aspectRatio;
		//float right = aspectRatio;
		//float bottom = -1.0f;
		//float top = 1.0f;

		static float fovY = 60.0f;

		m_projection = CameraProjection::Perspective;

		m_resolutionWidth = resolutionWidth;

		m_resolutionHeight = resolutionHeight;

		m_nearPlane = nearPlane;

		m_farPlane = farPlane;

		frustum cameraFrustum = frustum::field_of_view_y(radians(fovY), m_aspectRatio, nearPlane, farPlane);

		m_nearPlaneWidth = cameraFrustum.width();

		m_nearPlaneHeight = cameraFrustum.height();

		m_view2ProjectionMatrix = float4x4::perspective(projection(cameraFrustum, zclip::zero, zdirection::reverse, zplane::finite));

		m_projection2ViewMatrix = inverse(m_view2ProjectionMatrix);
	}

	void Camera::UpdateMatrices()
	{
		const float4x4& view2WorldMatrix = m_transform;

		m_world2ViewMatrix = inverse(view2WorldMatrix);

		m_world2ProjectionMatrix = mul(m_world2ViewMatrix, m_view2ProjectionMatrix);

		m_projection2WorldMatrix = mul(m_projection2ViewMatrix, view2WorldMatrix);
	}

	float4 Camera::ComputeLinearizationParams() const
	{
		float projectionParamsX = 1.0f;
		float projectionParamsY = 1.0f;
		float projectionParamsZ = 1.0f;
		float projectionParamsW = 0.0f;

		if (m_projection == CameraProjection::Orthographic)
		{
			if (m_reverseDepth)
			{
				projectionParamsX = m_farPlane;
				projectionParamsW = (m_farPlane - m_nearPlane);
			}
			else
			{
				projectionParamsX = m_nearPlane;
				projectionParamsW = (m_nearPlane - m_farPlane);
			}
		}
		else
		{
			// This is the most stable set of parameters that can reconstruct the depth with very large far planes
			// Other implementations fail due to catastrophic cancellation or other floating point inaccuracies
			if (m_reverseDepth)
			{
				projectionParamsX = m_farPlane * m_nearPlane;
				projectionParamsY = m_farPlane - m_nearPlane;
				projectionParamsZ = m_nearPlane;
			}
			else
			{
				projectionParamsX = m_farPlane * m_nearPlane;
				projectionParamsY = m_nearPlane - m_farPlane;
				projectionParamsZ = m_farPlane;
			}
		}

		return float4(projectionParamsX, projectionParamsY, projectionParamsZ, projectionParamsW);
	}

	float4 Camera::ComputeBackprojectionParams(const float4x4& view2ProjectionMatrix)
	{
		float4 backprojectionParams
		(
			// Take from clip space to view space
			1.0f / view2ProjectionMatrix._m00,
			1.0f / view2ProjectionMatrix._m11,

			// Take camera offset into account
			-view2ProjectionMatrix._m20 / view2ProjectionMatrix._m00,
			-view2ProjectionMatrix._m21 / view2ProjectionMatrix._m11
		);

		return backprojectionParams;
	}

	void Camera::Translate(const float3& t)
	{
		m_transform[3].xyz += t;
	}

	void Camera::SetPosition(const float3& p)
	{
		m_transform[3].xyz = p;
	}

	void Camera::SetCameraRotationVectors(float3 forwardVector, float3 rightVector, float3 upVector)
	{
		m_transform[0].xyz = rightVector;
		m_transform[1].xyz = upVector;
		m_transform[2].xyz = forwardVector;
	}

	void Camera::SetNearPlaneWidth(float filmWidth)
	{
		m_nearPlaneWidth = filmWidth;
	}

	float Camera::GetNearPlaneWidth() const
	{
		return m_nearPlaneWidth;
	}

	void Camera::SetNearPlaneHeight(float filmHeight)
	{
		m_nearPlaneHeight = filmHeight;
	}

	float Camera::GetNearPlaneHeight() const
	{
		return m_nearPlaneHeight;
	}

	void Camera::SetVerticalFieldOfView(float fovY)
	{
		m_fovY = fovY;
	}

	float3 Camera::ProjectWorldSpacePosition(float3 worldSpacePosition)
	{
		float4 viewSpacePosition = mul(float4(worldSpacePosition, 1.0f), m_world2ViewMatrix);
		float4 homogeneousSpacePosition = mul(viewSpacePosition, m_view2ProjectionMatrix);
		float3 ndcSpacePosition = homogeneousSpacePosition.xyz / homogeneousSpacePosition.w;
		return ndcSpacePosition;
	}

	float3 Camera::ProjectViewSpacePosition(float3 viewSpacePosition)
	{
		float4 homogeneousSpacePosition = mul(float4(viewSpacePosition, 1.0f), m_view2ProjectionMatrix);
		float3 ndcSpacePosition = homogeneousSpacePosition.xyz / homogeneousSpacePosition.w;
		return ndcSpacePosition;
	}

	float3 Camera::GetViewRay(float2 ndcSpacePosition)
	{
		// Create a ray whose depth is the near plane
		float4 ndcPositionExtended(ndcSpacePosition, m_nearPlane, 1.0f);

		// Unproject using the full projection matrix
		float4 viewSpacePosition = mul(ndcPositionExtended, m_projection2ViewMatrix);

		// Normalize to get a ray
		return normalize(viewSpacePosition.xyz);
	}
}