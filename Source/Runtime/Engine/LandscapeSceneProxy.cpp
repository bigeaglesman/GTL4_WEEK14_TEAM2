#include "EnginePCH.h"
#include "LandscapeSceneProxy.h"

#include "Components/LandscapeComponent.h"
#include "Engine/LandscapeSharedBuffers.h"
#include "GameFramework/Actor/LandscapeActor.h"
#include "Render/RenderCommand.h"
#include "Render/RenderPacket.h"

#include <algorithm>
#include <cmath>

FLandscapeSceneProxy::FLandscapeSceneProxy(ULandscapeComponent* InComponent)
    : FPrimitiveSceneProxy(InComponent)
{
}

// TSharedPtr<FLandscapeSharedBuffers>가 완전한 타입에서 파괴되도록 소멸자를 cpp에 둔다
FLandscapeSceneProxy::~FLandscapeSceneProxy() = default;

void FLandscapeSceneProxy::RebuildVertexBuffer(const ULandscapeComponent& Landscape)
{
	const TArray<FLandscapeVertex>& Vertices = Landscape.GetRenderVertices();
	VertexBuffer = RenderCommand::CreateStaticVertexBuffer(
	    Vertices.GetData(), sizeof(FLandscapeVertex) * static_cast<uint32>(Vertices.Num()), sizeof(FLandscapeVertex));
	BuiltRenderDataVersion = Landscape.GetRenderDataVersion();
}

void FLandscapeSceneProxy::UpdateRenderState()
{
	RenderState.reset();
	UpdateCommonFlags();

	const ULandscapeComponent* Landscape = static_cast<const ULandscapeComponent*>(GetComponent());
	if (Landscape->GetRenderVertices().IsEmpty())
		return;

	// Q가 바뀌었으면(다시 임포트) 그 크기의 공유 버퍼로 갈아탄다. 이전 버퍼는 다른 프록시가 안 쓰면 여기서 해제된다
	const int32 Q = Landscape->GetComponentSizeQuads();
	if (!SharedBuffers || SharedBuffers->GetComponentSizeQuads() != Q)
		SharedBuffers = FLandscapeSharedBuffers::FindOrCreate(Q);

	// 머티리얼·가시성만 바뀐 경우에도 이 함수가 불리므로, 높이가 바뀌었을 때만 정점 버퍼를 다시 올린다
	if (!VertexBuffer || BuiltRenderDataVersion != Landscape->GetRenderDataVersion())
		RebuildVertexBuffer(*Landscape);

	if (const ALandscape* Owner = Cast<ALandscape>(Landscape->GetOwner()))
		LOD0ScreenSize = Owner->GetLOD0ScreenSize();

	// LOD마다 팩토리를 미리 묶어 둔다. 그릴 때는 고른 LOD의 팩토리만 패킷에 싣는다
	NumLODs = (std::min)(SharedBuffers->GetNumLODs(), MaxLODs);
	for (int32 LOD = 0; LOD < NumLODs; ++LOD)
		VertexFactories[LOD].Init(VertexBuffer.get(), SharedBuffers->GetIndexBuffer(LOD));
	LastLOD = (std::min)(LastLOD, NumLODs - 1);
	if (NumLODs == 0 || !VertexFactories[0].IsValid())
		return;

	// 섹션 하나: 머티리얼과 LOD 0 기준 인덱스 수. 실제 그릴 인덱스 수는 GetDynamicMeshElements가 LOD에 맞춰 넣는다
	auto State = MakeShared<FMeshRenderState>();
	State->Sections.Add({Landscape->GetLandscapeMaterial(), 0, SharedBuffers->GetIndexBuffer(0)->GetIndexCount()});
	RenderState = State;
}

int32 FLandscapeSceneProxy::ComputeLOD(const FViewContext& View)
{
	// 그림자 패스는 카메라 정보 없이 FViewContext()로 부른다. UE처럼 그림자는 메인 뷰가 고른 LOD를 따른다.
	// FreezeRendering 중에는 카메라가 움직여도 고정한 순간의 LOD를 유지한다.
	if (bFreezeLOD || View.ProjectionScaleSquared <= 0.0f)
		return LastLOD;

	// 화면 크기 S = P * R / D (UE의 ComputeBoundsScreenSize). 제곱근을 피하려고 제곱끼리 계산한다
	const FAABB& WorldBounds = GetBounds();
	const float RadiusSquared = WorldBounds.Extent.SizeSquared();
	float ScreenSizeSquared = View.ProjectionScaleSquared * RadiusSquared;
	if (!View.bOrthographic)
	{
		// 직교 투영은 거리와 상관없이 크기가 같으므로 거리로 나누지 않는다. 카메라가 바운드 안에 들어와도 0으로 나누지 않게 1로 막는다
		const float DistanceSquared = (std::max)((WorldBounds.Center - View.CameraPosition).SizeSquared(), 1.0f);
		ScreenSizeSquared /= DistanceSquared;
	}

	int32 LOD = NumLODs - 1;
	if (ScreenSizeSquared > 0.0f)
	{
		// 화면 크기가 절반이 될 때마다 LOD 하나: floor(log2(S0 / S)) = floor(0.5 * log2(S0^2 / S^2))
		const float LODf = 0.5f * std::log2(LOD0ScreenSize * LOD0ScreenSize / ScreenSizeSquared);
		LOD = std::clamp(static_cast<int32>(std::floor(LODf)), 0, NumLODs - 1);
	}
	LastLOD = LOD;
	return LOD;
}

void FLandscapeSceneProxy::GetDynamicMeshElements(FRenderQueue& Queue, const FViewContext& View)
{
	if (!RenderState || NumLODs == 0)
		return;

	const int32 LOD = ComputeLOD(View);
	const FLandscapeVertexFactory& VertexFactory = VertexFactories[LOD];
	if (!VertexFactory.IsValid())
		return;

	for (int32 Index = 0; Index < RenderState->Sections.Num(); ++Index)
	{
		const FCachedMeshSection& Section = GetSection(Index);
		FRenderPacket& Packet = Queue.AddDefaulted_GetRef();
		Packet.Proxy = this;
		Packet.VertexFactory = &VertexFactory;
		Packet.Material = Section.Material;
		Packet.StartIndex = Section.StartIndex;
		Packet.IndexCount = VertexFactory.GetIndexBuffer()->GetIndexCount();
	}
}
