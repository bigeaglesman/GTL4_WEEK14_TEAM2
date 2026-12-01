#include "EnginePCH.h"
#include "LandscapeSceneProxy.h"

#include "Components/LandscapeComponent.h"
#include "Render/Buffer.h"
#include "Render/RenderPacket.h"

FLandscapeSceneProxy::FLandscapeSceneProxy(ULandscapeComponent* InComponent)
    : FPrimitiveSceneProxy(InComponent)
{
}

void FLandscapeSceneProxy::UpdateRenderState()
{
	RenderState.reset();
	LandscapeResources.reset();
	UpdateCommonFlags();

	const ULandscapeComponent* Landscape = static_cast<const ULandscapeComponent*>(GetComponent());
	const FVertexFactory* VertexFactory = Landscape->GetVertexFactory();
	if (!VertexFactory || !VertexFactory->IsValid())
		return;

	// 섹션 하나: 인덱스 버퍼 전체를 랜드스케이프 머티리얼로 그린다
	auto State = MakeShared<FMeshRenderState>();
	State->Sections.Add({Landscape->GetLandscapeMaterial(), 0, VertexFactory->GetIndexBuffer()->GetIndexCount()});
	LandscapeResources = Landscape->GetLandscapeResources();
	RenderState = State;
}

void FLandscapeSceneProxy::GetDynamicMeshElements(FRenderQueue& Queue, const FViewContext& View)
{
	const ULandscapeComponent* Landscape = static_cast<const ULandscapeComponent*>(GetComponent());
	const FVertexFactory* VertexFactory = Landscape->GetVertexFactory();
	if (!RenderState || !VertexFactory || !VertexFactory->IsValid())
		return;

	for (int32 Index = 0; Index < RenderState->Sections.Num(); ++Index)
	{
		const FCachedMeshSection& Section = GetSection(Index);
		FRenderPacket& Packet = Queue.AddDefaulted_GetRef();
		Packet.Proxy = this;
		Packet.VertexFactory = VertexFactory;
		Packet.Material = Section.Material;
		Packet.LandscapeResources = LandscapeResources;
		Packet.LandscapeLOD = Landscape->GetLODLevel();
		Packet.StartIndex = Section.StartIndex;
		Packet.IndexCount = Section.IndexCount;
	}
}
