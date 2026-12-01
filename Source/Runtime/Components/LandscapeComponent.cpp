#include "EnginePCH.h"
#include "Components/LandscapeComponent.h"

#include "Asset/AssetManager.h"
#include "Collision/Ray.h"
#include "Engine/LandscapeSceneProxy.h"
#include "Render/Material.h"
#include "Render/Vertex.h"
#include "Engine/LandscapeSharedBuffers.h"

#include <algorithm>
#include <cmath>
#include <cstring>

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

	// 높이 배열을 씬 파일(JSON)에 한 줄 문자열로 넣기 위한 base64.
	// JSON 숫자 배열로 쓰면 높이 하나가 평균 6바이트("32768,")라 1025^2 지형이 약 6MB가 되고, 파싱도 숫자마다 한다.
	// base64는 2바이트당 약 2.7바이트라 같은 지형이 약 2.8MB이고 문자열 하나로 읽힌다.
	constexpr char GBase64Chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

	FString EncodeBase64(const uint8* Data, size_t Size)
	{
		FString Out;
		Out.reserve((Size + 2) / 3 * 4);
		for (size_t i = 0; i < Size; i += 3)
		{
			const uint32 B0 = Data[i];
			const uint32 B1 = i + 1 < Size ? Data[i + 1] : 0;
			const uint32 B2 = i + 2 < Size ? Data[i + 2] : 0;
			const uint32 Triple = (B0 << 16) | (B1 << 8) | B2;
			Out.push_back(GBase64Chars[(Triple >> 18) & 0x3F]);
			Out.push_back(GBase64Chars[(Triple >> 12) & 0x3F]);
			Out.push_back(i + 1 < Size ? GBase64Chars[(Triple >> 6) & 0x3F] : '=');
			Out.push_back(i + 2 < Size ? GBase64Chars[Triple & 0x3F] : '=');
		}
		return Out;
	}

	// 형식이 틀리면 false. 패딩('=')은 끝에만 올 수 있다
	bool DecodeBase64(const FString& In, TArray<uint8>& Out)
	{
		auto Value = [](char C) -> int32
		{
			if (C >= 'A' && C <= 'Z') return C - 'A';
			if (C >= 'a' && C <= 'z') return C - 'a' + 26;
			if (C >= '0' && C <= '9') return C - '0' + 52;
			if (C == '+') return 62;
			if (C == '/') return 63;
			return -1;
		};

		Out.Empty();
		if (In.size() % 4 != 0)
			return false;
		Out.Reserve(static_cast<int32>(In.size() / 4 * 3));
		for (size_t i = 0; i < In.size(); i += 4)
		{
			const bool bPad2 = In[i + 2] == '=';
			const bool bPad3 = In[i + 3] == '=';
			if ((bPad2 && !bPad3) || ((bPad2 || bPad3) && i + 4 != In.size()))
				return false;

			const int32 V0 = Value(In[i]);
			const int32 V1 = Value(In[i + 1]);
			const int32 V2 = bPad2 ? 0 : Value(In[i + 2]);
			const int32 V3 = bPad3 ? 0 : Value(In[i + 3]);
			if (V0 < 0 || V1 < 0 || V2 < 0 || V3 < 0)
				return false;

			const uint32 Triple = (static_cast<uint32>(V0) << 18) | (static_cast<uint32>(V1) << 12) |
			                      (static_cast<uint32>(V2) << 6) | static_cast<uint32>(V3);
			Out.Add(static_cast<uint8>((Triple >> 16) & 0xFF));
			if (!bPad2)
				Out.Add(static_cast<uint8>((Triple >> 8) & 0xFF));
			if (!bPad3)
				Out.Add(static_cast<uint8>(Triple & 0xFF));
		}
		return true;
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
	TileWorldSize = InTileWorldSize;
	TilingOffset = InTilingOffset;
	// GPU 자원은 프록시가 소유한다. 다음 렌더 상태 갱신 때 모든 LOD의 UV 상수를 갱신한다.
	MarkRenderStateDirty();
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

void ULandscapeComponent::Serialize(FStructuredArchive::FRecord Record)
{
	// SectionBaseX/Y, ComponentSizeQuads(UPROPERTY)와 Transform·충돌 설정은 부모가 "Properties"로 쓴다
	Super::Serialize(Record);

	FArchive& Ar = Record.GetUnderlyingArchive();

	// 높이: 리틀엔디안 uint16 배열을 base64 문자열 하나로. 이전 씬(필드 없음)은 빈 지형으로 읽힌다
	if (TOptional<FStructuredArchive::FSlot> Slot = Record.TryEnterField("HeightData", true))
	{
		FString Encoded;
		if (Ar.IsSaving())
			Encoded = EncodeBase64(reinterpret_cast<const uint8*>(Heights.GetData()), sizeof(uint16) * static_cast<size_t>(Heights.Num()));
		Slot.GetValue() << Encoded;

		if (Ar.IsLoading())
		{
			const int32 Verts = ComponentSizeQuads + 1;
			const int32 Expected = Verts * Verts;
			TArray<uint8> Bytes;
			if (ComponentSizeQuads > 0 && DecodeBase64(Encoded, Bytes) && Bytes.Num() == Expected * static_cast<int32>(sizeof(uint16)))
			{
				Heights.SetNum(Expected);
				std::memcpy(Heights.GetData(), Bytes.GetData(), static_cast<size_t>(Bytes.Num()));
			}
			else
			{
				if (!Encoded.empty())
					KRS_LOG(Warning, "Landscape '{}': HeightData 크기가 맞지 않아 버린다 (Q={}, {} bytes)", GetName(), ComponentSizeQuads, Bytes.Num());
				Heights.Empty();
			}

			// 정점은 이웃 높이가 필요하므로 여기서 만들지 않는다. 남아 있던 이전 정점은 비워서 프록시가 옛 모양을 그리지 않게 한다
			RenderVertices.Empty();
			LocalBounds = FBox(FVector(), FVector());
		}
	}

	if (TOptional<FStructuredArchive::FSlot> Slot = Record.TryEnterField("LandscapeMaterial", true))
		UMaterial::SerializeMaterialReference(Slot.GetValue(), LandscapeMaterial);
}

void ULandscapeComponent::InitHeights(int32 InSectionBaseX, int32 InSectionBaseY, int32 InComponentSizeQuads,
                                      const TArray<uint16>& GlobalHeights, int32 InGlobalResolutionX, int32 InGlobalResolutionY)
{
	SectionBaseX = InSectionBaseX;
	SectionBaseY = InSectionBaseY;
	//한 컴포넌트의 한 변에 쿼드가 몇개인지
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

	TArray<FLandscapeVertex>& Vertices = RenderVertices;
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

	// 인덱스는 Q에만 의존하므로 여기서 만들지 않는다. 프록시가 FLandscapeSharedBuffers에서 LOD별로 받아 쓴다.

	LocalBounds = FBox(FVector(0.0f, 0.0f, MinZ), FVector(static_cast<float>(Q), static_cast<float>(Q), MaxZ));
	++RenderDataVersion;

	// 프록시가 바뀐 버전을 보고 정점 버퍼를 다시 올리고, 바뀐 Bounds로 컬링하게 한다
	MarkRenderStateDirty();
	OnTransformDirty();
}

FVector ULandscapeComponent::GetLocalPosition(int32 LocalX, int32 LocalY) const
{
	const int32 Verts = ComponentSizeQuads + 1;
	return FVector(static_cast<float>(LocalX), static_cast<float>(LocalY), ToLocalHeight(Heights[LocalY * Verts + LocalX]));
}

void ULandscapeComponent::GetLOD0Mesh(TArray<FVector>& OutVertices, TArray<uint32>& OutIndices) const
{
	OutVertices.Empty();
	OutIndices.Empty();
	if (Heights.IsEmpty())
		return;

	const int32 Q = ComponentSizeQuads;
	const int32 Verts = Q + 1;

	OutVertices.Reserve(static_cast<uint32>(Verts * Verts));
	for (int32 ly = 0; ly < Verts; ++ly)
	{
		for (int32 lx = 0; lx < Verts; ++lx)
		{
			OutVertices.Add(GetLocalPosition(lx, ly));
		}
	}

	// Same triangle split and winding as BuildRenderData
	OutIndices.Reserve(static_cast<uint32>(Q * Q * 6));
	for (int32 y = 0; y < Q; ++y)
	{
		for (int32 x = 0; x < Q; ++x)
		{
			const uint32 V00 = static_cast<uint32>(y * Verts + x);
			const uint32 V10 = V00 + 1;
			const uint32 V01 = V00 + static_cast<uint32>(Verts);
			const uint32 V11 = V01 + 1;

			OutIndices.Add(V00);
			OutIndices.Add(V10);
			OutIndices.Add(V11);

			OutIndices.Add(V00);
			OutIndices.Add(V11);
			OutIndices.Add(V01);
		}
	}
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
