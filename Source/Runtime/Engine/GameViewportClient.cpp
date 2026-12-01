#include "EnginePCH.h"
#include "Camera/CameraModifier_Photo.h"
#include "Engine/PhotoCapture.h"
#include "Render/PostProcess/ExposureMeterRenderer.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include <cmath>
#include "Math/Frustum.h"
#include "Render/RenderCommand.h"
#include "UI/UserWidget.h"
#include "UI/UIRenderer.h"
#include "Render/Renderer.h"
#include "Render/SceneRenderer.h"

FGameViewportClient::FGameViewportClient()
{
}

void FGameViewportClient::Init(FWorldContext& InWorldContext, UEngine* InEngine)
{
	SetWorld(InWorldContext.World());
	GameInstance = InWorldContext.OwningGameInstance;
	Engine = InEngine;
}

UWorld* FGameViewportClient::GetWorld() const
{
	return World;
}

void FGameViewportClient::MouseMove(FViewport* Viewport, int32 X, int32 Y)
{
	HandleUIMouseMove(X, Y);
}

bool FGameViewportClient::InputKey(FViewport* Viewport, int32 Key, bool bDown)
{
	if (HandleUIKey(Key, bDown))
		return true;

	if (World)
	{
		if (APlayerController* PC = World->GetPlayerController())
		{
			PC->InputKey(Key, bDown);
			return true;
		}
	}
	return false;
}

bool FGameViewportClient::InputAxis(FViewport* Viewport, int32 ControllerId, EGameInputAxis AxisKey, float Delta, float DeltaTime)
{
	if (HandleUIAxis(AxisKey, Delta))
		return true;

	if (World)
	{
		if (APlayerController* PC = World->GetPlayerController())
		{
			PC->InputAxis(AxisKey, Delta);
			return true;
		}
	}
	return false;
}

void FGameViewportClient::LostFocus()
{
	if (World)
	{
		if (APlayerController* PC = World->GetPlayerController())
			PC->ClearInputState();
	}
}

bool FGameViewportClient::ScreenToWorldRay(
    float X, float Y, FRay* OutRay)
{
	assert(OutRay);

	const FRect& Rect = GetRect();

	if (!CameraComponent ||
	    Rect.Width <= 0.0f || Rect.Height <= 0.0f ||
	    Width == 0 || Height == 0)
	{
		return false;
	}

	if (X < 0.0f || Y < 0.0f ||
	    X >= Rect.Width || Y >= Rect.Height)
	{
		return false;
	}

	const float RenderX = X * Width / Rect.Width;
	const float RenderY = Y * Height / Rect.Height;

	*OutRay = CameraComponent->DeProjection(
	    FVector2(RenderX, RenderY),
	    static_cast<float>(Width),
	    static_cast<float>(Height));

	return true;
}

bool FGameViewportClient::MouseToWorldRay(FRay* OutRay) const
{
	assert(OutRay);
	if (Width == 0 || Height == 0)
		return false;

	// 화면은 CalcSceneView에서 PlayerCameraManager의 POV로 그린다. 레이도 같은 POV로 만들어야 클릭한 점과 맞는다.
	// (CameraComponent 자체의 행렬은 종횡비가 갱신되지 않고, 스프링암·카메라 모디파이어도 반영하지 못한다.)
	APlayerController* PC = World ? World->GetPlayerController() : nullptr;
	APlayerCameraManager* PCM = PC ? PC->GetCameraManager() : nullptr;
	if (PCM && PCM->HasCameraCache())
	{
		FMinimalViewInfo POV = PCM->GetCameraCachePOV();
		POV.AspectRatio = static_cast<float>(Width) / static_cast<float>(Height);

		const float NDCX = 2.0f * static_cast<float>(UIMouseX) / static_cast<float>(Width) - 1.0f;
		const float NDCY = 1.0f - 2.0f * static_cast<float>(UIMouseY) / static_cast<float>(Height);
		const FMatrix InvProjection = POV.CalculateProjectionMatrix().Inverse();
		const FMatrix InvView = POV.CalculateViewMatrix().Inverse();

		FVector4 NearPoint(NDCX, NDCY, 0.0f, 1.0f);
		FVector4 FarPoint(NDCX, NDCY, 1.0f, 1.0f);
		NearPoint = NearPoint * InvProjection;
		FarPoint = FarPoint * InvProjection;
		NearPoint /= NearPoint.W;
		FarPoint /= FarPoint.W;
		NearPoint = NearPoint * InvView;
		FarPoint = FarPoint * InvView;
		NearPoint /= NearPoint.W;
		FarPoint /= FarPoint.W;

		const FVector Near(NearPoint.X, NearPoint.Y, NearPoint.Z);
		const FVector Far(FarPoint.X, FarPoint.Y, FarPoint.Z);
		OutRay->Origin = POV.bIsOrthogonal ? Near : POV.Location;
		OutRay->Direction = (Far - OutRay->Origin).Normalized();
		return true;
	}

	if (!CameraComponent)
		return false;
	CameraComponent->SetAspectRatio(static_cast<float>(Width) / static_cast<float>(Height));
	*OutRay = CameraComponent->DeProjection(
	    FVector2(static_cast<float>(UIMouseX), static_cast<float>(UIMouseY)),
	    static_cast<float>(Width),
	    static_cast<float>(Height));
	return true;
}

UCameraComponent* FGameViewportClient::FindPlayerCamera() const
{
	if (!World)
		return nullptr;
	if (APawn* Pawn = World->GetPlayerPawn())
	{
		if (ADefaultPawn* DefaultPawn = Cast<ADefaultPawn>(Pawn))
			if (UCameraComponent* Camera = DefaultPawn->GetCameraComponent())
				return Camera;
		for (UActorComponent* Component : Pawn->GetComponents())
			if (UCameraComponent* Camera = Cast<UCameraComponent>(Component))
				return Camera;
	}
	return nullptr;
}

void FGameViewportClient::SetWorld(UWorld* InWorld)
{
	if (World == InWorld)
		return;
	LostFocus();
	RenderData.ResetScene();
	CameraComponent = nullptr;
	World = InWorld;
}

FSceneView FGameViewportClient::CalcSceneView(const FRect& InViewRect)
{
	FSceneView OutView;
	OutView.ViewIndex = 0;
	OutView.bGameView = true;
	OutView.ViewRect = InViewRect;

	Resize(
	    static_cast<uint32>(std::max(InViewRect.Width, 1.0f)),
	    static_cast<uint32>(std::max(InViewRect.Height, 1.0f)));

	const float Aspect = static_cast<float>(Width) / static_cast<float>(Height);

	if (!CameraComponent && World)
	{
		CameraComponent = FindPlayerCamera();

		if (!CameraComponent && World->GetMainCamera())
			CameraComponent = World->GetMainCamera()->GetCameraComponent();
	}

	if (World)
	{
		APlayerController* PC = World->GetPlayerController();
		APlayerCameraManager* PCM = PC ? PC->GetCameraManager() : nullptr;
		if (PCM && PCM->HasCameraCache())
		{
			FMinimalViewInfo POV = PCM->GetCameraCachePOV();
			POV.AspectRatio = Aspect;

			// 위치·회전·행렬
			OutView.ViewLocation = POV.Location;
			OutView.ViewRotation = POV.Rotation;
			OutView.ViewForward = POV.Rotation.Quaternion().GetForwardVector();
			OutView.ViewMatrix = POV.CalculateViewMatrix();
			OutView.ProjectionMatrix = POV.CalculateProjectionMatrix();
			OutView.ViewProjectionMatrix = OutView.ViewMatrix * OutView.ProjectionMatrix;
			// 렌즈 값
			OutView.FieldOfView = POV.FOV;
			OutView.AspectRatio = Aspect;
			OutView.NearClip = POV.NearClip;
			OutView.FarClip = POV.FarClip;
			OutView.OrthoWidth = POV.OrthoWidth;
			OutView.bIsPerspective = !POV.bIsOrthogonal;
			OutView.bIsWireframe = false;
			OutView.FinalPostProcessSettings.OverridePostProcessSettings(POV.PostProcessSettings, POV.PostProcessBlendWeight);

			// 프러스텀 후 반환
			OutView.Frustum = ExtractFrustumPlanes(OutView.ViewProjectionMatrix);
			OutView.FrustumCorners = GenerateFrustumCorners(OutView.ViewProjectionMatrix.Inverse());
			if (PCM->bEnableFading)
			{
				OutView.OverlayColor = PCM->FadeColor;
				OutView.OverlayColor.A = FMath::Clamp(PCM->FadeAmount, 0.0f, 1.0f);
			}
			OutView.LetterboxAmount = PCM->LetterboxAmount;
			OutView.LetterboxAspect = PCM->LetterboxAspect;
			OutView.VignetteIntensity = PCM->VignetteIntensity;

			return OutView;
		}
	}

	if (CameraComponent)
	{
		CameraComponent->SetAspectRatio(Aspect);

		OutView.ViewLocation = CameraComponent->GetWorldLocation();
		OutView.ViewRotation = CameraComponent->GetWorldRotation();
		OutView.ViewForward = OutView.ViewRotation.Quaternion().GetForwardVector();
		OutView.ViewMatrix = CameraComponent->GetViewMatrix();
		OutView.ProjectionMatrix = CameraComponent->GetProjectionMatrix();
		OutView.ViewProjectionMatrix = CameraComponent->GetViewProjectionMatrix();
		OutView.FieldOfView = CameraComponent->GetFieldOfView();
		OutView.AspectRatio = Aspect;
		OutView.NearClip = CameraComponent->GetNearZ();
		OutView.FarClip = CameraComponent->GetFarZ();
		OutView.OrthoWidth = CameraComponent->GetOrthoWidth();
		OutView.bIsPerspective = !CameraComponent->GetIsOrthogonal();
		OutView.bIsWireframe = false;
		OutView.FinalPostProcessSettings.OverridePostProcessSettings(CameraComponent->GetPostProcessSettings(), CameraComponent->PostProcessBlendWeight);
	}
	else
	{
		OutView.ViewLocation = FVector(-500.0f, -1000.0f, 1000.0f);
		OutView.ViewRotation = FRotator(30.0f, 45.0f, 0.0f);
		OutView.ViewForward = OutView.ViewRotation.Quaternion().GetForwardVector();
		OutView.FieldOfView = 60.0f;
		OutView.AspectRatio = Aspect;
		OutView.NearClip = 10.0f;
		OutView.FarClip = 100000.0f;
		OutView.bIsPerspective = true;
		OutView.bIsWireframe = false;
	}

	OutView.Frustum = ExtractFrustumPlanes(OutView.ViewProjectionMatrix);
	OutView.FrustumCorners = GenerateFrustumCorners(OutView.ViewProjectionMatrix.Inverse());

	return OutView;
}

void FGameViewportClient::SetCameraComponent(UCameraComponent* InCameraComponent)
{
	CameraComponent = InCameraComponent;
}

bool FGameViewportClient::Draw(FRenderer* Renderer, FUIRenderer* UIRenderer)
{
	if (!World || !Renderer || !Width || !Height)
		return false;

	// 카메라를 뷰·투영 행렬로 바꾼다.
	const FRect ViewRect{0.0f, 0.0f, static_cast<float>(Width), static_cast<float>(Height)};
	const FSceneView SceneView = CalcSceneView(ViewRect);

	// 보이는 물체와 라이트를 모은 뒤 패스를 순서대로 실행해 ViewTargets에 그린다.
	FSceneRenderer SceneRenderer(World, SceneView, RenderData);
	FSceneRenderOptions Options = EngineShowFlags;
 APlayerController* PC = World->GetPlayerController();
 APlayerCameraManager* PCM = PC ? PC->GetCameraManager() : nullptr;
 auto* Photo = PCM ? Cast<UCameraModifier_Photo>(PCM->FindCameraModifierByClass(UCameraModifier_Photo::StaticClass())) : nullptr;
 if (Photo && Photo->GetAlpha() > 0.0f) {
  Options.ShowFlags.DepthOfField = true;
  Options.ShowFlags.Vignette = true;
  Options.ShowFlags.LensFlares = true;
 }
 SceneRenderer.InitViews(Renderer, Options);
	return SceneRenderer.Render(Renderer, ViewTargets, Options,
	                            [this, UIRenderer, Renderer, Photo, &SceneView](FScenePassCallbacks& Callbacks)
	                            {
		                            // 게임 UI는 씬 위에 그려야 하므로 그 시점에 불릴 함수로 등록한다.
		                            Callbacks.Overlays.BeforeGameUI = [Photo](FTexture2D* Color) {
                                    if (Photo) Photo->ExecutePendingCapture(Color);
                                };
		                            Callbacks.Overlays.GameUI = [this, UIRenderer, Renderer, Photo]
		                            {
                                    if (Photo && Photo->GetAlpha() > 0.0f) {
                                     float Luminance, EV;
                                     if (auto* Meter = Renderer->GetExposureMeter(); Meter && Meter->GetReading(&ViewTargets, Luminance, EV))
                                      Photo->SetMeterReading(Luminance, EV, EngineShowFlags.bGammaCorrection ? EngineShowFlags.DisplayGamma : 1.0f);
                                    }
			                            if (!UIRenderer)
				                            return;
			                            PaintUI(UIDrawList);
			                            UIRenderer->Render(UIDrawList, Width, Height);
		                            };

		                            // 에디터가 등록해 둔 디버그 요소가 있으면 같이 등록한다.
		                            if (DebugDrawDelegate)
			                            DebugDrawDelegate(SceneView, Callbacks.Overlays);
	                            });
}

void FGameViewportClient::Resize(uint32 InWidth, uint32 InHeight)
{
	if (Width == InWidth && Height == InHeight && ViewTargets.IsValidFor(InWidth, InHeight))
	{
		return;
	}

	Width = InWidth;
	Height = InHeight;

	if (Width == 0 || Height == 0)
	{
		ViewTargets.Reset();
		return;
	}

	ViewTargets.Resize(Width, Height);
}

void FGameViewportClient::Reset()
{
	// PIE가 끝나면 화면에 남은 위젯을 정리한다.
	ClearViewportWidgets();

	RenderData.ResetScene();
	LostFocus();
	World = nullptr;
	GameInstance = nullptr;
	Engine = nullptr;
	CameraComponent = nullptr;

	ViewTargets.Reset();
	Width = 0;
	Height = 0;
}

void FGameViewportClient::AddViewportWidget(UUserWidget* Widget)
{
	if (!Widget || ViewportWidgets.Find(Widget) != INDEX_NONE)
		return;
	Widget->OwningViewport = this;

	// ZOrder가 같으면 나중에 추가한 것이 위에 온다.
	int32 Index = 0;
	while (Index < ViewportWidgets.Num() && ViewportWidgets[Index]->ZOrder <= Widget->ZOrder)
		++Index;
	ViewportWidgets.Insert(Widget, Index);
}

void FGameViewportClient::RemoveViewportWidget(UUserWidget* Widget)
{
	const int32 Index = ViewportWidgets.Find(Widget);
	if (Index == INDEX_NONE)
		return;
	ViewportWidgets.RemoveAt(Index);
	Widget->OwningViewport = nullptr;

	// 빠진 트리 안을 가리키고 있을 수 있으니 비운다.
	HoveredWidget = nullptr;
	PressedWidget = nullptr;
}

void FGameViewportClient::ClearViewportWidgets()
{
	const TArray<UUserWidget*> Widgets = ViewportWidgets;
	for (UUserWidget* Widget : Widgets)
		Widget->Destroy();
	ViewportWidgets.Empty();
	HoveredWidget = nullptr;
	PressedWidget = nullptr;
}

void FGameViewportClient::TickUI(float DeltaTime)
{
	// Tick 중에 위젯이 스스로 빠질 수 있어 복사본으로 돈다.
	const TArray<UUserWidget*> Widgets = ViewportWidgets;
	for (UUserWidget* Widget : Widgets)
		Widget->Tick(DeltaTime);
}

void FGameViewportClient::PaintUI(FUIDrawList& DrawList)
{
	DrawList.Reset();
	if (Width == 0 || Height == 0)
		return;

	const FUIGeometry Screen{FUIRect{0.0f, 0.0f, static_cast<float>(Width), static_cast<float>(Height)},
	                         static_cast<float>(Height) / UIDesignHeight};
	for (UUserWidget* Widget : ViewportWidgets)
	{
		Widget->Arrange(Screen);
		Widget->Paint(DrawList, 1.0f);
	}
}

UWidget* FGameViewportClient::HitTestUI(float X, float Y) const
{
	for (auto It = ViewportWidgets.rbegin(); It != ViewportWidgets.rend(); ++It)
		if (UWidget* Hit = (*It)->HitTest(X, Y))
			return Hit;
	return nullptr;
}

bool FGameViewportClient::HandleUIMouseMove(int32 X, int32 Y)
{
	UIMouseX = X;
	UIMouseY = Y;

	UWidget* Hit = HitTestUI(static_cast<float>(X), static_cast<float>(Y));
	if (Hit != HoveredWidget)
	{
		if (HoveredWidget)
			HoveredWidget->OnMouseLeave();
		HoveredWidget = Hit;
		if (HoveredWidget)
			HoveredWidget->OnMouseEnter();
	}
	return false; // 마우스 이동은 카메라도 써야 하므로 소비하지 않는다
}

bool FGameViewportClient::HandleUIKey(int32 Key, bool bDown)
{
	if (Key != static_cast<int32>(EKeyCode::LButton))
		return false;

	const float X = static_cast<float>(UIMouseX);
	const float Y = static_cast<float>(UIMouseY);
	if (bDown)
	{
		UWidget* Hit = HitTestUI(X, Y);
		if (Hit && Hit->OnMouseButtonDown())
		{
			PressedWidget = Hit;
			return true; // 버튼을 눌렀으면 게임으로 넘기지 않는다
		}
		return false;
	}

	if (!PressedWidget)
		return false;
	PressedWidget->OnMouseButtonUp(PressedWidget->GetCachedRect().Contains(X, Y));
	PressedWidget = nullptr;
	return true;
}

bool FGameViewportClient::HandleUIAxis(EGameInputAxis AxisKey, float Delta)
{
	return false; // 스크롤 박스를 만들 때 휠을 여기서 처리한다
}
