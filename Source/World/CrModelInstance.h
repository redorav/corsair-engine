#pragma once

#include "Graphics/CrRenderModel.h"

namespace crntt
{
	class ModelInstance final : public CrEntity
	{
	public:

		ModelInstance() {}

		ModelInstance(ModelInstanceID modelInstanceID)
		{
			m_entityID = modelInstanceID;
		}

		void SetRenderModel(const CrRenderModelHandle& renderModel) { m_renderModel = renderModel; }
		const CrRenderModelHandle& GetRenderModel() const { return m_renderModel; }

	private:

		CrRenderModelHandle m_renderModel;
	};
}