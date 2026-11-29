#pragma once

#include "UObject/Class.h"
#include "Math/Transform.h"
#include "Physics/BodyInstance.h"
#include "AggregateGeom.generated.h"

USTRUCT()
struct FKShapeElem
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere)
	FName Name;
	UPROPERTY(EditAnywhere)
	bool bContributeToMass = true;
	UPROPERTY(EditAnywhere)
	ECollisionEnabled CollisionEnabled = ECollisionEnabled::QueryAndPhysics;
};

USTRUCT()
struct FKBoxElem : public FKShapeElem
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere)
	FVector Center = FVector::ZeroVector;
	UPROPERTY(EditAnywhere)
	FRotator Rotation;
	// Full lengths in local-space cm, as in Unreal's FKBoxElem.
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.01"))
	float X = 100.0f;
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.01"))
	float Y = 100.0f;
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.01"))
	float Z = 100.0f;
};

USTRUCT()
struct FKSphereElem : public FKShapeElem
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere)
	FVector Center = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.01"))
	float Radius = 50.0f;
};

USTRUCT()
struct FKSphylElem : public FKShapeElem
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere)
    FVector Center = FVector::ZeroVector;
    UPROPERTY(EditAnywhere)
    FRotator Rotation;
    UPROPERTY(EditAnywhere, meta=(ClampMin="0.01"))
    float Radius = 50.0f;
    // Cylinder length, excluding the hemispheres. The engine capsule axis is local Z.
    UPROPERTY(EditAnywhere, meta=(ClampMin="0"))
    float Length = 100.0f;
};

USTRUCT()
struct FKConvexElem : public FKShapeElem
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere)
    TArray<FVector> VertexData;
    UPROPERTY(EditAnywhere)
    FTransform Transform;
};

namespace physx { class PxHeightField; }

// 지형 형상. 쿠킹된 PxHeightField를 가리킨다 (UE의 landscape heightfield collision과 같은 역할).
// 직렬화하지 않는다. 데이터는 만든 쪽(ULandscapeComponent)이 소유하고 해제한다.
// 월드 높이 = 샘플 값(int16) * HeightScale, 격자 간격 = RowScale(로컬 Y) / ColumnScale(로컬 X). 모두 컴포넌트 스케일 적용 전 값이다.
struct FKHeightFieldElem
{
	physx::PxHeightField* HeightField = nullptr;
	float HeightScale = 1.0f;
	float RowScale = 1.0f;
	float ColumnScale = 1.0f;
	ECollisionEnabled CollisionEnabled = ECollisionEnabled::QueryAndPhysics;
};

USTRUCT()
struct FKAggregateGeom
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere)
	TArray<FKBoxElem> BoxElems;
	UPROPERTY(EditAnywhere)
	TArray<FKSphereElem> SphereElems;
	UPROPERTY(EditAnywhere)
    TArray<FKSphylElem> SphylElems;
    UPROPERTY(EditAnywhere)
    TArray<FKConvexElem> ConvexElems;
    // 직렬화 대상이 아니라 UPROPERTY를 붙이지 않는다.
    TArray<FKHeightFieldElem> HeightFieldElems;
    int32 GetElementCount() const { return BoxElems.Num() + SphereElems.Num() + SphylElems.Num() + ConvexElems.Num() + HeightFieldElems.Num(); }
    void EmptyElements() { BoxElems.Empty(); SphereElems.Empty(); SphylElems.Empty(); ConvexElems.Empty(); HeightFieldElems.Empty(); }
};
