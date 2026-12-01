#include "EnginePCH.h"
#include "Render/Renderer.h"
#include "Render/RenderCommand.h"
#include <algorithm>
#include <chrono>
#include <unordered_map>

#include "Render/PostProcess/HeightFogRenderer.h"
#include "Render/PostProcess/FXAARenderer.h"
#include "Render/PostProcess/ToneMapData.h"
#include "Render/DecalData.h"

#include "Render/PostProcess/CameraOverlayRenderer.h"
#include "Text/TextRenderer.h"
#include "Render/SkyboxRenderer.h"
#include "Core/Misc/Paths.h"
#include "Landscape/LandscapeMaterialResources.h"
#include "Render/PostProcess/DOFRenderer.h"
#include "Render/PostProcess/ExposureMeterRenderer.h"
#include "Render/PostProcess/LensFlareRenderer.h"

namespace
{
	constexpr uint32 PerObjectSlotConstants = 16;
	constexpr uint32 MinPerObjectSlots = 1024;
}

FRenderer::FRenderer() = default;
FRenderer::~FRenderer() = default;

bool FRenderer::Init()
{
	bUsePerObjectSlots = RenderCommand::SupportsConstantBufferOffsets();
	ObjectCB = RenderCommand::CreateConstantBuffer(sizeof(FForwardObjectConstants));
	ViewCB = RenderCommand::CreateConstantBuffer(sizeof(FMatrix));
	MaterialCB = RenderCommand::CreateConstantBuffer(sizeof(FForwardMaterialConstants));
	DisabledLandscapeLayerCB = RenderCommand::CreateConstantBuffer(sizeof(FLandscapeLayerParams));
	if (!ObjectCB || !ViewCB || !MaterialCB || !DisabledLandscapeLayerCB || !DisabledLandscapeLayerCB->GetBuffer())
		return false;
	const FLandscapeLayerParams DisabledParams;
	RenderCommand::UpdateBufferData(DisabledLandscapeLayerCB.get(), &DisabledParams, sizeof(DisabledParams));
	return true;
}

void FRenderer::UploadViewMatrix(const FMatrix& ViewProjection)
{
	RenderCommand::UpdateBufferData(ViewCB.get(), &ViewProjection, sizeof(ViewProjection));
}

void FRenderer::BindBatch(const FMeshDrawBatch& Batch)
{
	RenderCommand::BindPipelineState(Batch.Pipeline);
	if (Batch.bForceWireframe)
		RenderCommand::SetRasterizerState(ERasterizerState::Wireframe);

	Batch.VertexFactory->Bind();

	if (Batch.bBindViewConstants)
		RenderCommand::BindConstantBuffer(0, ViewCB.get(), EShaderBindFlagBits::Vertex);
	for (const FMeshDrawBatch::FTextureBinding& Binding : Batch.Textures)
		RenderCommand::BindShaderResource(Binding.Slot, Binding.Texture, Binding.Stages);

	// 레거시 지형에는 비활성 상수를 바인딩해 앞 드로우의 4레이어 설정이 남지 않도록 한다.
	FConstantBuffer* LayerCB = nullptr;
	if (Batch.LandscapeResources)
		LayerCB = Batch.LandscapeResources->GetLayerParamBuffer();
	else if (Batch.VertexFactory->GetType() == EVertexFactoryType::Landscape)
		LayerCB = DisabledLandscapeLayerCB.get();
	RenderCommand::BindConstantBuffer(LandscapeLayerBufferSlot, LayerCB, EShaderBindFlagBits::Pixel);

	RenderCommand::BindSamplerState(0, Batch.Sampler, Batch.SamplerStages);

	if (Batch.MaterialDataSize)
	{
		RenderCommand::UpdateBufferData(MaterialCB.get(), Batch.MaterialData.data(), Batch.MaterialDataSize);
		RenderCommand::BindConstantBuffer(Batch.MaterialSlot, MaterialCB.get(), Batch.MaterialStages);
	}
}

void FRenderer::BindObject(const FMeshDrawBatch& Batch, const FMeshDrawBatch::FItem& Item)
{
	if (Batch.bUseObjectSlots && bUsePerObjectSlots && PerObjectSlotCB &&
	    Item.ObjectSlot != InvalidObjectSlot)
	{
		RenderCommand::BindConstantBufferRange(Batch.ObjectBindingSlot, PerObjectSlotCB.get(),
		                                       Item.ObjectSlot * PerObjectSlotConstants, PerObjectSlotConstants, Batch.ObjectStages);
	}
	else
	{
		RenderCommand::UpdateBufferData(ObjectCB.get(), Item.ObjectData.data(), Item.ObjectDataSize);
		RenderCommand::BindConstantBuffer(Batch.ObjectBindingSlot, ObjectCB.get(), Batch.ObjectStages);
	}
}

void FRenderer::DrawMeshes(std::span<const FMeshDrawBatch> Batches)
{
	TArray<FMeshDrawBatch::FTextureBinding> PreviousTextures;
	for (const FMeshDrawBatch& Batch : Batches)
	{
		// 개수로 정리하면 t16처럼 비연속인 슬롯과 VS/PS 전환을 처리할 수 없다.
		for (const auto& Previous : PreviousTextures)
		{
			EShaderBindFlagBits NextStages = EShaderBindFlagBits::None;
			for (const auto& Next : Batch.Textures)
				if (Next.Slot == Previous.Slot)
					NextStages |= Next.Stages;
			const EShaderBindFlagBits UnusedStages = Previous.Stages & ~NextStages;
			if (UnusedStages != EShaderBindFlagBits::None)
				RenderCommand::UnbindShaderResources(Previous.Slot, 1, UnusedStages);
		}
		BindBatch(Batch);
		PreviousTextures = Batch.Textures;
		for (const FMeshDrawBatch::FItem& Item : Batch.Items)
		{
			BindObject(Batch, Item);
			if (Item.InstanceCount > 0)
				RenderCommand::DrawIndexedInstanced(Item.IndexCount, Item.InstanceCount, Item.StartIndex);
			else
				RenderCommand::DrawIndexed(Item.IndexCount, Item.StartIndex);
		}
	}
	// 이 호출이 소유한 슬롯만 정리한다. Forward 조명 등의 전역 슬롯은 보존한다.
	for (const auto& Binding : PreviousTextures)
		RenderCommand::UnbindShaderResources(Binding.Slot, 1, Binding.Stages);
	RenderCommand::BindConstantBuffer(LandscapeLayerBufferSlot, nullptr, EShaderBindFlagBits::Pixel);
}

void FRenderer::EnsurePerObjectSlotCapacity(uint32 SlotCount)
{
	if (SlotCount <= PerObjectSlotCapacity)
		return;
	uint32 NewCapacity = std::max(PerObjectSlotCapacity * 2, MinPerObjectSlots);
	while (NewCapacity < SlotCount)
		NewCapacity *= 2;
	PerObjectSlotCB = RenderCommand::CreateConstantBuffer(NewCapacity * ObjectSlotBytes);
	if (!PerObjectSlotCB || !PerObjectSlotCB->GetBuffer())
	{
		KRS_LOG(Warning, "Per-object constant buffer creation failed; using per-draw updates.");
		PerObjectSlotCB.reset();
		PerObjectSlotCapacity = 0;
		return;
	}
	PerObjectSlotCapacity = NewCapacity;
}

uint8* FRenderer::BeginObjectConstants(uint32 MaxSlots)
{
	if (!bUsePerObjectSlots || MaxSlots == 0)
		return nullptr;
	EnsurePerObjectSlotCapacity(MaxSlots);
	if (!PerObjectSlotCB)
	{
		bUsePerObjectSlots = false;
		return nullptr;
	}
	uint8* Destination = static_cast<uint8*>(RenderCommand::MapWriteDiscard(PerObjectSlotCB.get()));
	if (!Destination)
		bUsePerObjectSlots = false;
	return Destination;
}

void FRenderer::EndObjectConstants()
{
	if (PerObjectSlotCB)
		RenderCommand::Unmap(PerObjectSlotCB.get());
}

void FRenderer::InitScenePasses()
{
	// 스카이 배경 파노라마(엔진 콘텐츠). 로드에 실패하면 배경은 검정으로 남는다.
	Skybox = MakeUnique<FSkyboxRenderer>();
	if (!Skybox->Init(FPaths::EngineFileUtf8("EngineResources/SkySphere/Sky.hdr")))
	{
		KRS_LOG(Warning, "Skybox panorama not loaded");
		Skybox.reset();
	}
	PreviewSkybox = MakeUnique<FSkyboxRenderer>();
	if (!PreviewSkybox->Init(FPaths::EngineFileUtf8("EngineResources/SkySphere/PreViewer.hdr")))
	{
		KRS_LOG(Warning, "Preview skybox panorama not loaded");
		PreviewSkybox.reset();
	}
	HeightFog = MakeUnique<FHeightFogRenderer>();
	HeightFog->Init(this);

	FXAA = MakeUnique<FFXAARenderer>();
	FXAA->Init(this);
	
	DOF = MakeUnique<FDOFRenderer>();
	DOF->Init();

	ExposureMeter = MakeUnique<FExposureMeterRenderer>();
	ExposureMeter->Init(this);
	LensFlare = MakeUnique<FLensFlareRenderer>();
	LensFlare->Init(this);
	
	CameraOverlay = MakeUnique<FCameraOverlayRenderer>();
	CameraOverlay->Init(this);
	
	ToneMapConstants = RenderCommand::CreateConstantBuffer(sizeof(FToneMapData));
	DecalConstants = RenderCommand::CreateConstantBuffer(sizeof(FDecalData));
	SceneText = MakeUnique<FTextRenderer>();
	SceneText->Init();
}
