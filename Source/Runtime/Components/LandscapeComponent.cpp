#include "EnginePCH.h"
#include "Components/LandscapeComponent.h"

#include "Asset/AssetManager.h"
#include "Collision/Ray.h"
#include "Engine/LandscapeSceneProxy.h"
#include "Render/Material.h"
#include "Render/RenderCommand.h"
#include "Render/Vertex.h"

#include <algorithm>
#include <cmath>

namespace
{
	// 하이트맵 16bit 값 → 로컬 높이. 32768이 높이 0이고, 1 단위가 1/128이다 (UE LANDSCAPE_ZSCALE).
	// 셰이더(VF_Landscape.hlsli)와 같은 식이어야 피킹 결과가 화면과 맞는다.
	constexpr float GLandscapeZScale = 1.0f / 128.0f;
	constexpr float GLandscapeMidValue = 32768.0f;

	float ToLocalHeight(uint16 Height)
	{
		return (static_cast<float>(Height) - GLandscapeMidValue) * GLandscapeZScale;
	}

	int8 PackSnorm8(float Value)
	{
		return static_cast<int8>(std::lround(std::clamp(Value, -1.0f, 1.0f) * 127.0f));
	}
}

ULandscapeComponent::ULandscapeComponent()
{
	// 충돌은 아직 없다. 물리 바디를 만들지 않도록 꺼 둔다. (에디터 피킹은 LineTraceComponentLocal로 따로 한다)
	SetUseDefaultCollision(false);
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

ULandscapeComponent::~ULandscapeComponent() = default;

FPrimitiveSceneProxy* ULandscapeComponent::CreateSceneProxy()
{
	return new FLandscapeSceneProxy(this);
}

UMaterial* ULandscapeComponent::GetLandscapeMaterial() const
{
	return LandscapeMaterial ? LandscapeMaterial : UAssetManager::GetAssetByPath<UMaterial>("DefaultMaterial");
}

void ULandscapeComponent::SetLandscapeMaterial(UMaterial* InMaterial)
{
	if (LandscapeMaterial == InMaterial)
		return;
	LandscapeMaterial = InMaterial;
	MarkRenderStateDirty();
}

void ULandscapeComponent::SetLandscapeResources(const TSharedPtr<const FLandscapeMaterialResources>& InResources)
{
	LandscapeResources = InResources;
	MarkRenderStateDirty();
}

bool ULandscapeComponent::SetUVSettings(const FVector2& InTileWorldSize, const FVector2& InTilingOffset)
{
	if (!FLandscapeUVParams::AreTilingSettingsValid(InTileWorldSize, InTilingOffset))
		return false;
	const FVector2 PreviousSize = TileWorldSize;
	const FVector2 PreviousOffset = TilingOffset;
	TileWorldSize = InTileWorldSize;
	TilingOffset = InTilingOffset;
	// 생성 전에는 설정만 보관한다. 생성 후 변경은 정점 버퍼 대신 상수 버퍼만 갱신한다.
	if (VertexFactory.IsValid() && !VertexFactory.UpdateUVParams(BuildUVParams()))
	{
		TileWorldSize = PreviousSize;
		TilingOffset = PreviousOffset;
		return false;
	}
	return true;
}

FLandscapeUVParams ULandscapeComponent::BuildUVParams() const
{
	FLandscapeUVParams Params;
	const float InvQuadsX = 1.0f / static_cast<float>((std::max)(GlobalResolutionX - 1, 1));
	const float InvQuadsY = 1.0f / static_cast<float>((std::max)(GlobalResolutionY - 1, 1));
	Params.SplatUVScaleBias = FVector4(InvQuadsX, InvQuadsY, SectionBaseX * InvQuadsX, SectionBaseY * InvQuadsY);
	Params.TilingUVScaleBias = FVector4(1.0f / TileWorldSize.X, 1.0f / TileWorldSize.Y, TilingOffset.X, TilingOffset.Y);
	return Params;
}

void ULandscapeComponent::InitHeights(int32 InSectionBaseX, int32 InSectionBaseY, int32 InComponentSizeQuads,
                                      const TArray<uint16>& GlobalHeights, int32 InGlobalResolutionX, int32 InGlobalResolutionY)
{
	SectionBaseX = InSectionBaseX;
	SectionBaseY = InSectionBaseY;
	ComponentSizeQuads = InComponentSizeQuads;
	GlobalResolutionX = InGlobalResolutionX;
	GlobalResolutionY = InGlobalResolutionY;

	// 자기 영역 (Q+1)^2 개를 복사한다. 이웃 조각과 경계 정점을 공유한다.
	const int32 Verts = ComponentSizeQuads + 1;
	Heights.SetNum(Verts * Verts);
	for (int32 ly = 0; ly < Verts; ++ly)
	{
		for (int32 lx = 0; lx < Verts; ++lx)
		{
			Heights[ly * Verts + lx] = GlobalHeights[(SectionBaseY + ly) * GlobalResolutionX + (SectionBaseX + lx)];
		}
	}

	BuildRenderData(GlobalHeights, GlobalResolutionX, GlobalResolutionY);
}

void ULandscapeComponent::BuildRenderData(const TArray<uint16>& GlobalHeights, int32 InGlobalResolutionX, int32 InGlobalResolutionY)
{
	const int32 Q = ComponentSizeQuads;
	const int32 Verts = Q + 1;

	// 전체 격자 좌표의 높이. 이웃 조각의 값도 여기서 읽는다.
	auto GlobalHeightAt = [&](int32 gx, int32 gy)
	{
		return ToLocalHeight(GlobalHeights[gy * InGlobalResolutionX + gx]);
	};

	TArray<FLandscapeVertex> Vertices;
	Vertices.SetNum(Verts * Verts);

	float MinZ = FLT_MAX;
	float MaxZ = -FLT_MAX;

	for (int32 ly = 0; ly < Verts; ++ly)
	{
		for (int32 lx = 0; lx < Verts; ++lx)
		{
			const int32 gx = SectionBaseX + lx;
			const int32 gy = SectionBaseY + ly;
			const uint16 Height = Heights[ly * Verts + lx];
			const float Z = ToLocalHeight(Height);
			MinZ = (std::min)(MinZ, Z);
			MaxZ = (std::max)(MaxZ, Z);

			// 중앙차분: 양옆 이웃의 높이 차 / 두 이웃 사이 거리.
			// 지형 가장자리에서는 한쪽 이웃이 없으므로 거리가 1이 되어 전진·후진 차분이 된다.
			const int32 Left = (std::max)(gx - 1, 0);
			const int32 Right = (std::min)(gx + 1, InGlobalResolutionX - 1);
			const int32 Down = (std::max)(gy - 1, 0);
			const int32 Up = (std::min)(gy + 1, InGlobalResolutionY - 1);
			const float DzDx = (GlobalHeightAt(Right, gy) - GlobalHeightAt(Left, gy)) / static_cast<float>((std::max)(Right - Left, 1));
			const float DzDy = (GlobalHeightAt(gx, Up) - GlobalHeightAt(gx, Down)) / static_cast<float>((std::max)(Up - Down, 1));

			// 높이장 z = f(x, y)의 법선은 (-df/dx, -df/dy, 1)을 정규화한 것이다. z는 셰이더가 복원한다.
			const FVector Normal = FVector(-DzDx, -DzDy, 1.0f).Normalized();

			FLandscapeVertex& Vertex = Vertices[ly * Verts + lx];
			Vertex.GridX = static_cast<uint16>(lx);
			Vertex.GridY = static_cast<uint16>(ly);
			Vertex.Height = Height;
			Vertex.ComponentSizeQuads = static_cast<uint16>(Q);
			Vertex.NormalX = PackSnorm8(Normal.X);
			Vertex.NormalY = PackSnorm8(Normal.Y);
		}
	}

	// 쿼드마다 삼각형 2개. Cross(B - A, C - A)가 +Z를 향하는 순서가 앞면이다 (GeometryGenerator::CreatePlane과 같은 감기).
	TArray<uint32> Indices;
	Indices.Reserve(static_cast<uint32>(Q * Q * 6));
	for (int32 y = 0; y < Q; ++y)
	{
		for (int32 x = 0; x < Q; ++x)
		{
			const uint32 V00 = static_cast<uint32>(y * Verts + x);
			const uint32 V10 = V00 + 1;
			const uint32 V01 = V00 + static_cast<uint32>(Verts);
			const uint32 V11 = V01 + 1;

			Indices.Add(V00);
			Indices.Add(V10);
			Indices.Add(V11);

			Indices.Add(V00);
			Indices.Add(V11);
			Indices.Add(V01);
		}
	}

	LocalBounds = FBox(FVector(0.0f, 0.0f, MinZ), FVector(static_cast<float>(Q), static_cast<float>(Q), MaxZ));

	VertexBuffer = RenderCommand::CreateStaticVertexBuffer(
	    Vertices.GetData(), sizeof(FLandscapeVertex) * static_cast<uint32>(Vertices.Num()), sizeof(FLandscapeVertex));
	IndexBuffer = RenderCommand::CreateStaticIndexBuffer(Indices.GetData(), static_cast<uint32>(Indices.Num()));
	VertexFactory.Init(VertexBuffer.get(), IndexBuffer.get(), BuildUVParams());

	// 프록시가 새 버퍼로 섹션을 다시 만들고, 바뀐 Bounds로 컬링하게 한다
	MarkRenderStateDirty();
	OnTransformDirty();
}

FVector ULandscapeComponent::GetLocalPosition(int32 LocalX, int32 LocalY) const
{
	const int32 Verts = ComponentSizeQuads + 1;
	return FVector(static_cast<float>(LocalX), static_cast<float>(LocalY), ToLocalHeight(Heights[LocalY * Verts + LocalX]));
}

bool ULandscapeComponent::LineTraceComponentLocal(const FRay& LocalRay, float& OutT)
{
	if (Heights.IsEmpty())
		return false;

	// 조각의 상자에 안 닿으면 삼각형을 볼 필요가 없다
	float BoxT = 0.0f;
	if (!RayIntersectsAABB(LocalRay, LocalBounds.Min, LocalBounds.Max, BoxT) || BoxT > OutT)
		return false;

	const int32 Q = ComponentSizeQuads;
	bool bHit = false;
	for (int32 y = 0; y < Q; ++y)
	{
		for (int32 x = 0; x < Q; ++x)
		{
			const FVector P00 = GetLocalPosition(x, y);
			const FVector P10 = GetLocalPosition(x + 1, y);
			const FVector P01 = GetLocalPosition(x, y + 1);
			const FVector P11 = GetLocalPosition(x + 1, y + 1);

			float T = FLT_MAX;
			if (RayIntersectsTriangle(LocalRay, P00, P10, P11, T) && T < OutT)
			{
				OutT = T;
				bHit = true;
			}
			T = FLT_MAX;
			if (RayIntersectsTriangle(LocalRay, P00, P11, P01, T) && T < OutT)
			{
				OutT = T;
				bHit = true;
			}
		}
	}
	return bHit;
}
