// Copyright Epic Games, Inc. All Rights Reserved.

#include "FabledMercenariesPlayerController.h"   // UE IWYU 규칙: 자기 헤더가 반드시 첫 줄
#include "DrawDebugHelpers.h"
#include "GameFramework/Pawn.h"
#include "Blueprint/AIBlueprintHelperLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraFunctionLibrary.h"
#include "FabledMercenariesCharacter.h"
#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "InputActionValue.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "FabledMercenaries.h"
#include "FMSimManager.h"
#include "Sim/Item.h"
#include "Sim/Skill.h"
#include "Core/FM_CameraPawn.h"
#include "Engine/Engine.h"
#include "Kismet/GameplayStatics.h"
#include "FMChatWidget.h"
#include "FMChatSubsystem.h"
#include "FMNpc.h"
#include "FMDamagePopupWidget.h"
#include "FMSpeechBubbleWidget.h"
#include "FMBattleResultWidget.h"
#include "Engine/GameInstance.h"
#include "Components/Widget.h"

AFabledMercenariesPlayerController::AFabledMercenariesPlayerController()
{
	bIsTouch = false;
	bMoveToMouseCursor = false;

	// create the path following comp
	PathFollowingComponent = CreateDefaultSubobject<UPathFollowingComponent>(TEXT("Path Following Component"));

	// configure the controller
	bShowMouseCursor = true;
	DefaultMouseCursor = EMouseCursor::Default;
	CachedDestination = FVector::ZeroVector;
	FollowTime = 0.f;
}

void AFabledMercenariesPlayerController::BeginPlay()
{
	Super::BeginPlay();

	// 채팅창은 WBP_WorldHUD 안에 넣지 않는다 — HUD는 전투에 들어가면 통째로 숨는데,
	// 전투 로그는 그때 제일 필요하다. 그래서 뷰포트에 따로 올린다.
	if (ChatWidgetClass && !ChatWidget)
	{
		ChatWidget = CreateWidget<UFMChatWidget>(this, ChatWidgetClass);
		if (ChatWidget) ChatWidget->AddToViewport(10); // HUD(기본 0) 위
	}

	// 데미지 팝업도 전투 중에 보여야 하므로 HUD 밖. 채팅창보다 아래에 깔아
	// 숫자가 입력창을 덮지 않게 한다
	if (DamagePopupClass && !DamagePopupWidget)
	{
		DamagePopupWidget = CreateWidget<UFMDamagePopupWidget>(this, DamagePopupClass);
		if (DamagePopupWidget) DamagePopupWidget->AddToViewport(5);
	}

	// 말풍선은 데미지 숫자 위, 채팅창 아래. 숫자에 글자가 묻히면 안 되고,
	// 입력창을 덮어서도 안 된다
	if (SpeechBubbleClass && !SpeechBubbleWidget)
	{
		SpeechBubbleWidget = CreateWidget<UFMSpeechBubbleWidget>(this, SpeechBubbleClass);
		if (SpeechBubbleWidget) SpeechBubbleWidget->AddToViewport(7);
	}

	// 결과 창은 클래스가 지정됐을 때만 구독한다 — 구독자가 없으면 SimManager가 알아서 자동 복귀한다
	if (BattleResultClass)
	{
		if (AFMSimManager* Mgr = Cast<AFMSimManager>(
			UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass())))
			Mgr->OnBattleResult.AddUniqueDynamic(this, &AFabledMercenariesPlayerController::HandleBattleResult);
	}
}
void AFabledMercenariesPlayerController::HandleBattleResult(const FFMBattleResult& Result)
{
	// 조준하던 중에 전투가 끝났을 수 있다
	bMoveMode = false;
	bSkillMode = false;
	bAiming = false;
	PendingWaypoints.Empty();

	if (!BattleResultWidget)
	{
		BattleResultWidget = CreateWidget<UFMBattleResultWidget>(this, BattleResultClass);
		if (BattleResultWidget)
			BattleResultWidget->OnConfirmed.AddUniqueDynamic(
				this, &AFabledMercenariesPlayerController::HandleResultConfirmed);
	}
	if (!BattleResultWidget)
	{
		HandleResultConfirmed(); // 창을 못 띄웠다 — 기다리지 말고 바로 돌아간다
		return;
	}

	BattleResultWidget->ShowResult(Result);
	BattleResultWidget->AddToViewport(20); // 채팅(10)보다 위
	SetModalUI(BattleResultWidget);        // 화면에 붙인 뒤에 불러야 한다
}

void AFabledMercenariesPlayerController::HandleResultConfirmed()
{
	if (BattleResultWidget) BattleResultWidget->RemoveFromParent();
	ClearModalUI();

	if (AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass())))
		Mgr->ConfirmBattleResult();
}
bool AFabledMercenariesPlayerController::IsChatTyping() const
{
	const UGameInstance* GI = GetGameInstance();
	const UFMChatSubsystem* C = GI ? GI->GetSubsystem<UFMChatSubsystem>() : nullptr;
	return C && C->IsTyping();
}

void AFabledMercenariesPlayerController::SetModalUI(UWidget* FocusWidget)
{
	ModalWidget = FocusWidget;
	ApplyBaseInputMode();
}

void AFabledMercenariesPlayerController::ClearModalUI()
{
	ModalWidget.Reset();
	ApplyBaseInputMode();
}

bool AFabledMercenariesPlayerController::IsModalOnScreen() const
{
	UWidget* Modal = ModalWidget.Get();
	if (!Modal) return false;

	// IsVisible()만으로는 부족하다 — 그건 위젯 자신의 visibility 값만 본다.
	// RemoveFromParent()는 슬레이트 부모만 떼고 visibility는 그대로 두므로,
	// 화면에서 내린 위젯도 IsVisible()는 계속 true다. 그 상태로 UI Only를 걸면
	// 보이지도 않는 위젯에 포커스가 묶여 입력이 영영 갇힌다.
	// 부모가 붙어 있나까지 봐야 한다 — 엔진도 UWidget::RemoveFromParent()에서 같은 판정을 쓴다
	const TSharedPtr<SWidget> Safe = Modal->GetCachedWidget();
	return Safe.IsValid() && Safe->GetParentWidget().IsValid() && Modal->IsVisible();
}

void AFabledMercenariesPlayerController::ApplyBaseInputMode(UWidget* FocusWidget)
{
	// 화면에서 내려갔거나 숨겨진 모달은 없는 것으로 본다 — 닫으면서 ClearModalUI를 빼먹어도
	// 입력이 UI Only에 갇히지 않게
	if (IsModalOnScreen())
	{
		// 포커스를 넘겨받은 위젯이 있으면 그쪽(채팅 입력창 등).
		// 모드는 UI Only 그대로 둔다 — 모달이 떠 있는 동안 게임 조작은 계속 막혀야 한다
		UWidget* Focus = FocusWidget ? FocusWidget : ModalWidget.Get();

		FInputModeUIOnly Mode;
		Mode.SetWidgetToFocus(Focus->TakeWidget());
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		SetInputMode(Mode);
	}
	else
	{
		// 등록은 지우지 않는다. 매번 IsModalOnScreen()으로 다시 보므로 남아 있어도 입력을 가두지 않고,
		// 여기서 지우면 AddToViewport 전에 SetModalUI를 부른 경우 등록이 조용히 날아간다.
		// 진짜 해제는 ClearModalUI가 하고, 위젯이 파괴되면 약참조가 알아서 끊는다
		FInputModeGameAndUI Mode;
		if (FocusWidget) Mode.SetWidgetToFocus(FocusWidget->TakeWidget());
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		SetInputMode(Mode);
	}
	bShowMouseCursor = true;
}

void AFabledMercenariesPlayerController::OnChatToggle()
{
	if (ChatWidget) ChatWidget->ToggleTyping();
}

void AFabledMercenariesPlayerController::OnChatCancel()
{
	if (ChatWidget && ChatWidget->IsTyping()) ChatWidget->EndTyping(false);
}

void AFabledMercenariesPlayerController::SetupInputComponent()
{
	// set up gameplay key bindings
	Super::SetupInputComponent();

	// 직접 좌클릭 바인딩 (Enhanced Input IA와 무관하게 항상 발동)
	InputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this,
	                        &AFabledMercenariesPlayerController::OnClickCommand);
	InputComponent->BindKey(EKeys::LeftMouseButton, IE_Released, this,
	                        &AFabledMercenariesPlayerController::OnLeftReleased);
	UE_LOG(LogTemp, Warning, TEXT("[FM] SetupInputComponent: LMB bound"));

	InputComponent->BindKey(EKeys::RightMouseButton, IE_Pressed, this,
	                        &AFabledMercenariesPlayerController::OnRightClickPressed);
	InputComponent->BindKey(EKeys::RightMouseButton, IE_Released, this,
	                        &AFabledMercenariesPlayerController::OnRightClickReleased);
	InputComponent->BindKey(EKeys::MiddleMouseButton, IE_Pressed, this,
							&AFabledMercenariesPlayerController::OnPanPressed);
	
	// 채팅 — Enhanced Input 액션을 따로 만들지 않고 키를 직접 묶는다(마우스와 같은 방식).
	// 숫자패드 Enter는 따로 없다 — 언리얼이 둘 다 EKeys::Enter로 넘긴다.
	//
	// 다만 이 경로는 '예비'다. 평소엔 WBP_Chat이 달아 둔 슬레이트 입력 전처리기가
	// 위젯들보다 먼저 Enter를 잡아 처리하고 삼킨다 (UFMChatWidget::HandleGlobalKeyDown).
	// HUD 버튼이 포커스를 쥐고 있거나 입력 모드가 UI Only여도 채팅이 열리게 하기 위한 것이고,
	// 여기 묶인 키는 그 창이 아직 없을 때만 쓰인다. 전처리기가 처리하면 여기까지 오지 않으므로
	// 두 번 발동할 일은 없다
	InputComponent->BindKey(EKeys::Enter, IE_Pressed, this, &AFabledMercenariesPlayerController::OnChatToggle);
	InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &AFabledMercenariesPlayerController::OnChatCancel);

	//InputComponent->BindKey(EKeys::RightMouseButton, IE_Pressed, this, &AFabledMercenariesPlayerController::OnRightClickCommand);


	// Only set up input on local player controllers
	if (IsLocalPlayerController())
	{
		// Add Input Mapping Context
		if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<
			UEnhancedInputLocalPlayerSubsystem>(GetLocalPlayer()))
		{
			Subsystem->AddMappingContext(DefaultMappingContext, 0);
		}

		// Set up action bindings
		if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(InputComponent))
		{
			// Set up mouse input events
			EnhancedInputComponent->BindAction(SetDestinationClickAction, ETriggerEvent::Started, this,
			                                   &AFabledMercenariesPlayerController::OnInputStarted);
			EnhancedInputComponent->BindAction(SetDestinationClickAction, ETriggerEvent::Triggered, this,
			                                   &AFabledMercenariesPlayerController::OnSetDestinationTriggered);
			EnhancedInputComponent->BindAction(SetDestinationClickAction, ETriggerEvent::Completed, this,
			                                   &AFabledMercenariesPlayerController::OnSetDestinationReleased);
			EnhancedInputComponent->BindAction(SetDestinationClickAction, ETriggerEvent::Canceled, this,
			                                   &AFabledMercenariesPlayerController::OnSetDestinationReleased);

			// Set up touch input events
			EnhancedInputComponent->BindAction(SetDestinationTouchAction, ETriggerEvent::Started, this,
			                                   &AFabledMercenariesPlayerController::OnInputStarted);
			EnhancedInputComponent->BindAction(SetDestinationTouchAction, ETriggerEvent::Triggered, this,
			                                   &AFabledMercenariesPlayerController::OnTouchTriggered);
			EnhancedInputComponent->BindAction(SetDestinationTouchAction, ETriggerEvent::Completed, this,
			                                   &AFabledMercenariesPlayerController::OnTouchReleased);
			EnhancedInputComponent->BindAction(SetDestinationTouchAction, ETriggerEvent::Canceled, this,
			                                   &AFabledMercenariesPlayerController::OnTouchReleased);

			// 마우스 휠 줌
			EnhancedInputComponent->BindAction(ZoomAction, ETriggerEvent::Triggered, this,
			                                   &AFabledMercenariesPlayerController::OnZoom);

			// 키보드 마우스 컨트롤
			EnhancedInputComponent->BindAction(CameraMoveAction, ETriggerEvent::Triggered, this,
			                                   &AFabledMercenariesPlayerController::OnCameraMove);
			EnhancedInputComponent->BindAction(CameraRotateAction, ETriggerEvent::Triggered, this,
			                                   &AFabledMercenariesPlayerController::OnCameraRotate);


			// 우클릭 드래그 패닝
			EnhancedInputComponent->BindAction(DragHoldAction, ETriggerEvent::Started, this,
			                                   &AFabledMercenariesPlayerController::OnDragStart);
			EnhancedInputComponent->BindAction(DragHoldAction, ETriggerEvent::Completed, this,
			                                   &AFabledMercenariesPlayerController::OnDragEnd);
			EnhancedInputComponent->BindAction(DragHoldAction, ETriggerEvent::Canceled, this,
			                                   &AFabledMercenariesPlayerController::OnDragEnd);
			EnhancedInputComponent->BindAction(DragMoveAction, ETriggerEvent::Triggered, this,
			                                   &AFabledMercenariesPlayerController::OnDragMove);
		}
		else
		{
			UE_LOG(LogFabledMercenaries, Error,
			       TEXT(
				       "'%s' Failed to find an Enhanced Input Component! This template is built to use the Enhanced Input system. If you intend to use the legacy system, then you will need to update this C++ file."
			       ), *GetNameSafe(this));
		}
	}
}

void AFabledMercenariesPlayerController::OnInputStarted()
{
	StopMovement();

	// Update the move destination to wherever the cursor is pointing at
	UpdateCachedDestination();
}

void AFabledMercenariesPlayerController::OnSetDestinationTriggered()
{
	// We flag that the input is being pressed
	FollowTime += GetWorld()->GetDeltaSeconds();

	// Update the move destination to wherever the cursor is pointing at
	UpdateCachedDestination();

	// (템플릿: 캐릭터를 커서 쪽으로 이동 — RTS라 Sim이 대신 하므로 끔)
	//APawn* ControlledPawn = GetPawn();
	//if (ControlledPawn != nullptr)
	//{
	//	FVector WorldDirection = (CachedDestination - ControlledPawn->GetActorLocation()).GetSafeNormal();
	//	ControlledPawn->AddMovementInput(WorldDirection, 1.0, false);
	//}
}

void AFabledMercenariesPlayerController::OnSetDestinationReleased()
{
	// 좌클릭 실제 로직은 OnClickCommand/OnLeftReleased(BindKey)가 담당.
	// 여기(템플릿 Enhanced Input)는 커서 클릭 이펙트만.
	if (FollowTime <= ShortPressThreshold)
	{
		UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, FXCursor, CachedDestination, FRotator::ZeroRotator,
		                                               FVector(1.f, 1.f, 1.f), true, true, ENCPoolMethod::None, true);
	}

	FollowTime = 0.f;
}

void AFabledMercenariesPlayerController::OnClickCommand()
{
	FHitResult Hit;
	bool bHit = GetHitResultUnderCursor(ECC_Visibility, false, Hit);
	if (!bHit) return;

	AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass()));
	if (!Mgr) return;

	// 인카운터 암전·등장 연출 중엔 명령을 받지 않는다
	if (Mgr->IsEncounterIntroPlaying()) return;

	// ── 스킬 모드: 조준 방식에 따라 분기 ──
	if (bSkillMode)
	{
		if (PendingTargetMode == (int32)TargetMode::Point)
		{
			// 사용 위치 지정 — 클릭한 지면 좌표로 시전
			Mgr->CastSkillAtPoint(PendingSkillType, Hit.Location);
		}
		else
		{
			// 유닛 지정 — 진영 필터에 맞는 유닛만
			FVector RayO, RayD;
			const uint64 Target = DeprojectMousePositionToWorld(RayO, RayD)
				? Mgr->FindUnitOnRayFiltered(RayO, RayD, 70.f, PendingTargetFilter) : 0;
			if (Target != 0)
				Mgr->CastSkill(PendingSkillType, Target);
			else
				Mgr->SetTargeting(false); // 유효 대상 없음 = 취소, 링 복구
		}
		bSkillMode = false;
		return;
	}

	// ── 이동 모드: 누름 = 도착지 지정 + 방향 조준 시작 (확정은 뗄 때) ──
	if (bMoveMode)
	{
		AimPoint = Hit.Location;
		bAiming = true;
		return;
	}

	// 월드맵 + 탐험맵(전투 밖): 아바타를 클릭 지점으로 직접 이동. 전투 중에만 유닛 선택/지휘로 넘어간다
	if (Mgr->bIsWorldMap || !Mgr->IsInCombat())
	{
		// NPC를 클릭했으면 말을 건다. 반경 밖이면 TryTalk이 거절하고 아래 이동으로 흘러간다 —
		// 멀리서 클릭하면 그쪽으로 걸어가고, 도착해서 다시 클릭하면 말이 걸린다.
		if (AFMNpc* Npc = Cast<AFMNpc>(Hit.GetActor()))
			if (Npc->TryTalk()) return;

		Mgr->IssueMoveCommand(Mgr->GetAvatarUnitId(), Hit.Location);
		bWorldDragMove = true; // 누르고 있는 동안 PlayerTick이 목적지를 계속 갱신
		WorldDragTimer = 0.f;
		WorldDragLastPoint = Hit.Location;
		return;
	}

	FVector RayO, RayD;
	if (DeprojectMousePositionToWorld(RayO, RayD))
		Mgr->HandleClick(RayO, RayD);
}

void AFabledMercenariesPlayerController::ChooseSkill(int32 SkillType)
{
	AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass()));
	if (!Mgr) return;

	const FSkillInfo Info = Mgr->FindSkillInfo(SkillType);
	if (Info.SkillType == 0) return; // 스킬 타입 에러
	if (!Info.bCanCast) return; // MP 부족 / 쿨다운 중 (버튼도 비활성이지만 이중 방어)

	// -- 즉시 발동 : 조준 단계 없이 바로 시전 --
	if (Info.TargetMode == (int32)TargetMode::Instant)
	{
		Mgr->CancelMenu(); // 목록 창 닫기
		Mgr->CastSkill(SkillType, 0);
		return;
	}

	// 유닛 지점 지정 : 클릭 대기 모드.
	bSkillMode = true;
	PendingSkillType = SkillType;
	PendingTargetMode = Info.TargetMode;
	PendingTargetFilter = Info.TargetFilter;
	PendingSkillRadius = Info.Radius; // 범위 마법이면 조준 미리보기 원을 실제 피해 범위로 그린다
	Mgr->SetTargeting(true); // 링 숨김 (선택은 유지 → 어느 유닛이 시전할지 앎)
	Mgr->CancelMenu(); // 목록 창 닫기 (대상 클릭을 가리지 않게)
}

void AFabledMercenariesPlayerController::OnLeftReleased()
{
	bWorldDragMove = false; // 월드맵 드레그 종료

	if (!bMoveMode || !bAiming) return;
	bAiming = false;

	FHitResult Hit;
	if (!GetHitResultUnderCursor(ECC_Visibility, false, Hit)) return;
	AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass()));
	if (!Mgr) return;

	// 뗀 지점에 적이 있으면 → 이동 대신 공격
	// 기존: uint64 Enemy = Mgr->FindEnemyNear(Hit.Location, 60.f);
	FVector RayO, RayD;
	const uint64 Enemy = DeprojectMousePositionToWorld(RayO, RayD) ? Mgr->FindEnemyOnRay(RayO, RayD, 70.f) : 0;
	if (Enemy != 0)
	{
		Mgr->AttackTarget(Enemy);
		PendingWaypoints.Empty();
		bMoveMode = false;
		UE_LOG(LogTemp, Warning, TEXT("[FM] 공격 명령 -> %llu"), Enemy);
		return;
	}

	// 드래그 방향 = 도착지 → 뗀 지점 (조금이라도 끌었을 때만)
	FVector Dir = Hit.Location - AimPoint;
	Dir.Z = 0.f;
	const bool bHasFacing = Dir.SizeSquared() > (30.f * 30.f);
	const FVector Facing = bHasFacing ? Dir.GetSafeNormal() : FVector::ZeroVector;

	PendingWaypoints.Add(AimPoint);

	// Ctrl이면 예약만 (마지막 아님 → 방향 무시하고 계속)
	const bool bCtrl = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
	if (bCtrl)
	{
		UE_LOG(LogTemp, Warning, TEXT("[FM] 경유지 예약 %d개"), PendingWaypoints.Num());
		return;
	}

	// 최종 실행: 마지막 도착지에 방향 적용 (위에서 구한 Mgr 재사용)
	Mgr->MoveSelectedAlong(PendingWaypoints, Facing, bHasFacing);
	PendingWaypoints.Empty();
	bMoveMode = false;
}

// Triggered every frame when the input is held down
void AFabledMercenariesPlayerController::OnTouchTriggered()
{
	bIsTouch = true;
	OnSetDestinationTriggered();
}

void AFabledMercenariesPlayerController::OnTouchReleased()
{
	bIsTouch = false;
	OnSetDestinationReleased();
}

void AFabledMercenariesPlayerController::OnZoom(const FInputActionValue& Value)
{
	// Value.Get<float>() : 휠 위 = +1.0, 휠 아래 = -1.0
	float ZoomValue = Value.Get<float>();

	// 현재 조종 중인 Pawn이 카메라 폰이면 줌 호출
	if (AFM_CameraPawn* Cam = Cast<AFM_CameraPawn>(GetPawn()))
	{
		Cam->ZoomCamera(ZoomValue);
	}
}

void AFabledMercenariesPlayerController::OnCameraMove(const FInputActionValue& Value)
{
	if (IsChatTyping()) return; // 채팅 입력 중 — WASD는 글자다

	FVector2D Axis = Value.Get<FVector2D>(); // WASD → (X=좌우, Y=앞뒤)
	if (!Axis.IsNearlyZero()) bCamFollowBroken = true; // 직접 옮겼다 — 선택 유닛에 다시 끌려가지 않게

	if (AFM_CameraPawn* Cam = Cast<AFM_CameraPawn>(GetPawn()))
		Cam->MoveCamera(Axis);
}

void AFabledMercenariesPlayerController::OnCameraRotate(const FInputActionValue& Value)
{
	if (IsChatTyping()) return; // 채팅 입력 중 — QE는 글자다

	float Axis = Value.Get<float>(); // QE → (-1 / +1)
	if (AFM_CameraPawn* Cam = Cast<AFM_CameraPawn>(GetPawn()))
		Cam->RotateCamera(Axis);
}

void AFabledMercenariesPlayerController::OnDragStart()
{
	bIsDragging = true;
}

void AFabledMercenariesPlayerController::OnDragEnd()
{
	bIsDragging = false;
}

void AFabledMercenariesPlayerController::OnDragMove(const FInputActionValue& Value)
{
	// 우클릭이 안 눌려있으면 무시
	if (!bIsDragging) return;

	// Value.Get<FVector2D>() : 마우스 X/Y 이동량 (이번 프레임 델타)
	FVector2D Delta = Value.Get<FVector2D>();

	// 뗐을 때 '클릭이었나 드래그였나'를 가르는 기준 — 실제로 돌린 양을 쌓는다
	RightDragDistance += Delta.Size();

	// 카메라 폰을 중심점 축으로 궤도 회전 (스케일은 폰의 OrbitSpeed가 담당)
	if (AFM_CameraPawn* Cam = Cast<AFM_CameraPawn>(GetPawn()))
	{
		Cam->OrbitCamera(Delta);
	}
}

void AFabledMercenariesPlayerController::UpdateCachedDestination()
{
	// We look for the location in the world where the player has pressed the input
	FHitResult Hit;
	bool bHitSuccessful = false;
	if (bIsTouch)
	{
		bHitSuccessful = GetHitResultUnderFinger(ETouchIndex::Touch1, ECollisionChannel::ECC_Visibility, true, Hit);
	}
	else
	{
		bHitSuccessful = GetHitResultUnderCursor(ECollisionChannel::ECC_Visibility, true, Hit);
	}

	// If we hit a surface, cache the location
	if (bHitSuccessful)
	{
		CachedDestination = Hit.Location;
	}
}

void AFabledMercenariesPlayerController::OnRightClickPressed()
{
	RightDragDistance = 0.f;
}

void AFabledMercenariesPlayerController::OnRightClickReleased()
{
	// 카메라를 돌린 거라면 명령이 아니다
	if (RightDragDistance > RightClickDragThreshold) return;

	OnRightClickCommand();
}

void AFabledMercenariesPlayerController::OnPanPressed()
{
	float X = 0.f, Y = 0.f;
	if (!GetMousePosition(X, Y)) return;
	PanLastMouse = FVector2D(X, Y);
	bPanning = true;
}

void AFabledMercenariesPlayerController::UpdateCameraPan()
{
	if (!bPanning) return;

	// 전투에서만 쓴다 — 전투 밖에선 카메라가 아바타를 따라간다. 끄는 도중 전투가 끝나도 여기서 멈춘다
	const AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass()));

	// 창 밖에서 떼면 Released를 놓칠 수 있어 키 상태를 직접 본다
	if (!Mgr || !Mgr->IsInCombat() || !IsInputKeyDown(EKeys::MiddleMouseButton))
	{
		bPanning = false;
		return;
	}

	float X = 0.f, Y = 0.f;
	if (!GetMousePosition(X, Y)) return;

	const FVector2D Mouse(X, Y);
	const FVector2D Delta = Mouse - PanLastMouse;
	PanLastMouse = Mouse;
	if (Delta.IsNearlyZero()) return; // 누르기만 하고 안 끌었으면 추적을 끊지 않는다

	if (AFM_CameraPawn* Cam = Cast<AFM_CameraPawn>(GetPawn()))
	{
		Cam->DragPanCamera(Delta);
		bCamFollowBroken = true; // 선택 유닛에 다시 끌려가지 않게
	}
}

void AFabledMercenariesPlayerController::OnRightClickCommand()
{
	AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass()));

	if (Mgr && Mgr->IsEncounterIntroPlaying()) return; // 연출 중 점프/취소 무시

	// 목록이 떠 있으면 → 목록만 닫고 선택 유지 (= 링으로 복귀)
	if (Mgr && Mgr->IsMenuOpen())
	{
		Mgr->CancelMenu();
		bSkillMode = false;
		return;
	}

	// 월드맵 + 탐험맵(전투 밖): 우클릭 = 아바타 점프. 전투 중엔 아래 취소 동작 유지
	// (누를 때가 아니라 '끌지 않고 뗐을 때' 들어온다 — 우클릭 드래그는 카메라 회전이라서)
	if (Mgr && (Mgr->bIsWorldMap || !Mgr->IsInCombat()))
	{
		// 공중이면 지금은 못 뛴다 — 버리지 말고 잠깐 기억했다가 착지하는 순간 뛴다
		if (!Mgr->JumpAvatar()) JumpBufferLeft = JumpBufferTime;
		return;
	}

	// 평소 취소: 모드 해제 + 선택 해제
	bMoveMode = false;
	bSkillMode = false;
	PendingWaypoints.Empty();
	if (Mgr) Mgr->ClearSelection();
}

void AFabledMercenariesPlayerController::EnterMoveMode()
{
	bMoveMode = true;
	PendingWaypoints.Empty();

	UE_LOG(LogTemp, Warning, TEXT("[FM] 이동 모드 ON"));
	if (AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass())))
	{
		Mgr->SetTargeting(true); // ← 버튼 누른 순간 링 사라짐 (선택은 유지)
	}
}

void AFabledMercenariesPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	
	UpdateCameraPan(); // 아래 카메라 추적보다 먼저 — 끌었으면 이번 프레임부터 추적을 끊는다
	
	// 월드맵 드레그 모드 : 누르고 있는동안 커서 지점으로 목적지를 갱신한다.
	if (bWorldDragMove)
	{
		// 게임 창 밖에서 버튼을 떼면 Released 이벤트를 놓칠 수 있어 직접 확인
		AFMSimManager* IntroMgr = Cast<AFMSimManager>(
			UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass()));
		if (!IsInputKeyDown(EKeys::LeftMouseButton) || (IntroMgr && IntroMgr->IsEncounterIntroPlaying()))
		{
			bWorldDragMove = false; // 뗐거나, 인카운터 연출이 시작됨
		}
		else
		{
			WorldDragTimer += DeltaTime;

			FHitResult DragHit;
			// 너무 자주 보내지 않게 , 커서가 땅 위에 있을 때 만 , 커서가 일정 이상 움직였을 때 만
			if (WorldDragTimer >= 0.1f && GetHitResultUnderCursor(ECC_Visibility, false, DragHit) && FVector::Dist2D(
				DragHit.Location, WorldDragLastPoint) > 30.f)
			{
				if (AFMSimManager* DragMgr = Cast<AFMSimManager>(
					UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass())))
				{
					DragMgr->IssueMoveCommand(DragMgr->GetAvatarUnitId(), DragHit.Location);
					WorldDragLastPoint = DragHit.Location;
					WorldDragTimer = 0.f;
				}
			}
		}
	}
	// 카메라 추적 — 링이 떠있는 동안(유닛 선택 중)엔 그 유닛,
	// 월드맵·탐험맵(전투 밖)에선 아바타를 따라간다
	if (AFMSimManager* SelMgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass())))
	{
		// 예약해 둔 점프 — 착지하는 프레임에 바로 나간다.
		// 예약해 둔 사이에 전투가 시작됐을 수도 있으므로 조건은 다시 본다
		if (JumpBufferLeft > 0.f)
		{
			JumpBufferLeft -= DeltaTime;
			const bool bCanJump = !SelMgr->IsEncounterIntroPlaying()
				&& (SelMgr->bIsWorldMap || !SelMgr->IsInCombat());
			if (!bCanJump || SelMgr->JumpAvatar()) JumpBufferLeft = 0.f;
		}
		
		FVector SelPos = FVector::ZeroVector;

		// 새 유닛을 고르면 다시 따라간다. HasSelectedUnit()이 아니라 원본 id로 봐야 한다 —
		// 목록을 열었다 닫을 때(bMenuOpen) 그게 잠깐 false가 되므로, 그걸로 보면 닫는 순간 카메라가 되끌려 간다
		const uint64 SelId = SelMgr->GetSelectedUnitId();
		if (SelId != CamFollowUnitId)
		{
			CamFollowUnitId = SelId;
			bCamFollowBroken = false;
		}

		const bool bFollowSelected = SelMgr->HasSelectedUnit() && !bCamFollowBroken
			&& SelMgr->GetSelectedUnitWorldPos(SelPos);
		const bool bFollowAvatar = !bFollowSelected
			&& (SelMgr->bIsWorldMap || !SelMgr->IsInCombat())
			&& SelMgr->GetAvatarWorldPos(SelPos);
		if (bFollowSelected || bFollowAvatar)
		{
			if (AFM_CameraPawn* Cam = Cast<AFM_CameraPawn>(GetPawn()))
			{
				const FVector Cur = Cam->GetActorLocation();
				const FVector Tgt(SelPos.X, SelPos.Y, Cur.Z); // XY만 따라감(높이·각도는 유지)
				Cam->SetActorLocation(FMath::VInterpTo(Cur, Tgt, DeltaTime, 10.f));
			}
		}
		// ── 턴 연출: 턴이 찬 아군이 화면 밖이면 줌 아웃해서 담는다 ──
		// 줌 아웃은 화면에서 무언가를 '빼지' 않는다. 그래서 보고 있던 것·선택한 유닛은
		// 저절로 화면에 남고, 피봇과 각도는 건드릴 필요가 없다 — 붐 길이 하나만 움직인다
		if (AFM_CameraPawn* Cam = Cast<AFM_CameraPawn>(GetPawn()))
		{
			if (!SelMgr->IsInCombat() || SelMgr->IsEncounterIntroPlaying())
			{
				CamFocusUnits.Reset();
			}
			else
			{
				// 연출 중이 아닐 때만 새 대상을 받는다.
				// 연출 중에 받으면 중간에 대상이 갈려서 줌이 떤다
				if (!Cam->IsExpanding())
				{
					CamFocusUnits.Reset();
					SelMgr->ConsumeTurnReadyEvents(CamFocusUnits);
				}

				// 대상들의 '지금' 좌표. 위의 추적 코드가 피봇을 매 프레임 움직이고
				// 대상도 걸어가므로, 한 번 잰 값은 다음 프레임에 이미 낡는다
				// 유닛 키(cm). GetUnitWorldPos는 발밑을 주는데, 내려다보는 카메라에서는
				// 머리가 발밑보다 화면 위쪽에 맺힌다 — 발밑만 넣으면 머리가 잘린다
				constexpr float UnitHeadHeight = 180.f;

				TArray<FVector> Pts;
				for (uint64 Id : CamFocusUnits)
				{
					FVector P;
					if (SelMgr->GetUnitWorldPos(Id, P)) // 죽어 사라진 id는 여기서 조용히 빠진다
					{
						// 화면 아래쪽에 걸리면 반대로 발이 잘린다. 둘 다 넣고 심한 쪽에 맞춘다
						Pts.Add(P);
						Pts.Add(P + FVector(0.f, 0.f, UnitHeadHeight));
					}
				}

				if (Pts.Num() > 0)
				{
					if (Cam->IsExpanding())
					{
						Cam->RaiseExpandTarget(Pts);
					}
					else if (!Cam->TryExpandToInclude(Pts))
					{
						// 이미 화면 안이다 / ZoomMax로도 안 들어온다 / 쿨다운 중 — 이번 건은 버린다
						CamFocusUnits.Reset();
					}
				}
			}
		}
	}

	// ── 스킬 대상 지정 중: 커서 바닥에 조준 표시 ──
	if (bSkillMode)
	{
		FHitResult SkHit;
		AFMSimManager* SkMgr = Cast<AFMSimManager>(
			UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass()));

		if (SkMgr && GetHitResultUnderCursor(ECC_Visibility, false, SkHit))
		{
			const FVector Ground = SkHit.Location + FVector(0, 0, 5.f);
			const bool bPointMode = (PendingTargetMode == (int32)TargetMode::Point);

			// 커서 아래에 유효 대상이 있나 (OnClickCommand와 같은 반경/필터)
			FVector RayO, RayD;
			const uint64 Target = (bPointMode || !DeprojectMousePositionToWorld(RayO, RayD))
									  ? 0
									  : SkMgr->FindUnitOnRayFiltered(RayO, RayD, 70.f, PendingTargetFilter);
			const bool bValid = bPointMode || (Target != 0);

			const FColor Col = bValid ? FColor(80, 255, 120) : FColor(255, 190, 60);

			// 조준 커서 (이중 원). 범위 마법이면 바깥 원이 곧 피해 범위 — 어디까지 맞는지 보고 찍는다
			const float OuterR = (bPointMode && PendingSkillRadius > 0.f) ? PendingSkillRadius : 70.f;
			DrawDebugCircle(GetWorld(), Ground, OuterR, 48, Col, false, -1.f, 0, 3.f,
			                FVector(1, 0, 0), FVector(0, 1, 0), false);
			DrawDebugCircle(GetWorld(), Ground, 25.f, 24, Col, false, -1.f, 0, 2.f,
			                FVector(1, 0, 0), FVector(0, 1, 0), false);

			// 시전자 → 커서 연결선
			FVector CasterPos;
			if (SkMgr->GetSelectedUnitWorldPos(CasterPos))
				DrawGroundLine(CasterPos + FVector(0, 0, 15.f), Ground + FVector(0, 0, 10.f), Col);

			// 유효 대상이면 그 유닛 강조
			FVector TargetPos;
			if (Target != 0 && SkMgr->GetUnitWorldPos(Target, TargetPos))
				DrawDebugSphere(GetWorld(), TargetPos, 55.f, 16, Col, false, -1.f, 0, 3.f);

			// 상태 문구 (DeltaTime 만큼만 유지 = 매 프레임 갱신)
			DrawDebugString(GetWorld(), Ground + FVector(0, 0, 70.f),
			                bValid ? TEXT("스킬 시전 - 대상 선택") : TEXT("스킬 시전 - 대상 없음"),
			                nullptr, Col, DeltaTime, true);
		}
	}

	if (!bMoveMode) return;

	FHitResult Hit;
	if (!GetHitResultUnderCursor(ECC_Visibility, false, Hit)) return;
	const FVector Cursor = Hit.Location + FVector(0, 0, 15);

	AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass()));
	if (!Mgr) return;

	FVector Prev;
	if (!Mgr->GetSelectedUnitWorldPos(Prev)) return;
	Prev += FVector(0, 0, 15);

	// 유닛 → 각 예약점 (기존 색: 초록)
	for (const FVector& WP : PendingWaypoints)
	{
		const FVector P = WP + FVector(0, 0, 15);
		DrawGroundLine(Prev, P, FColor::Green);
		DrawDebugSphere(GetWorld(), P, 18.f, 8, FColor::Green, false, -1.f, 0, 2.f);
		Prev = P;
	}

	// 커서가 적 위인가? (적이면 선 끝을 적 위치에 고정)
	FVector EnemyPos;
	// 기존: const uint64 Enemy = Mgr->FindEnemyNear(Hit.Location, 80.f);
	FVector RayO, RayD;
	const uint64 Enemy = DeprojectMousePositionToWorld(RayO, RayD) ? Mgr->FindEnemyOnRay(RayO, RayD, 70.f) : 0;
	const bool bEnemy = (Enemy != 0) && Mgr->GetUnitWorldPos(Enemy, EnemyPos);
	if (bEnemy) EnemyPos += FVector(0, 0, 15);

	if (bAiming)
	{
		const FVector Aim = AimPoint + FVector(0, 0, 15);
		DrawGroundLine(Prev, Aim, FColor::Green);
		DrawDebugSphere(GetWorld(), Aim, 40.f, 12, FColor(200, 200, 255), false, -1.f, 0, 1.5f);

		if (bEnemy) // 적 조준 = 빨강 공격선
		{
			DrawGroundLine(Aim, EnemyPos, FColor::Red);
			DrawDebugSphere(GetWorld(), EnemyPos, 45.f, 12, FColor::Red, false, -1.f, 0, 2.f);
		}
		else // 도착 방향 화살표
		{
			FVector D = Cursor - Aim;
			D.Z = 0.f;
			if (D.SizeSquared() > 1.f)
			{
				const FVector Tip = Aim + D.GetSafeNormal() * 100.f;
				DrawDebugDirectionalArrow(GetWorld(), Aim, Tip, 150.f, FColor::Yellow, false, -1.f, 0, 4.f);
			}
		}
	}
	else if (bEnemy)
	{
		// 커서가 적 → 선이 적에 고정 + 빨강(공격 예고)
		DrawGroundLine(Prev, EnemyPos, FColor::Red);
		DrawDebugSphere(GetWorld(), EnemyPos, 45.f, 12, FColor::Red, false, -1.f, 0, 2.f);
	}
	else
	{
		// 빈 땅 미리보기 (연한 파랑) + 고스트
		DrawGroundLine(Prev, Cursor, FColor(200, 200, 255));
		DrawDebugSphere(GetWorld(), Cursor, 40.f, 12, FColor(200, 200, 255), false, -1.f, 0, 1.5f);
	}
}

void AFabledMercenariesPlayerController::DrawGroundLine(const FVector& A, const FVector& B, FColor Color)
{
	const int32 Steps = 20; // 조각 수 (많을수록 매끈)
	FVector Prev;
	bool bHavePrev = false;

	for (int32 i = 0; i <= Steps; ++i)
	{
		const float T = (float)i / Steps;
		const FVector P = FMath::Lerp(A, B, T); // XY 경로상의 한 점

		// 그 지점에서 아래로 쏴서 바닥 높이 찾기
		FHitResult GHit;
		const FVector From(P.X, P.Y, P.Z + 500.f);
		const FVector To(P.X, P.Y, P.Z - 1000.f);
		FVector Ground = P;
		if (GetWorld()->LineTraceSingleByChannel(GHit, From, To, ECC_Visibility))
			Ground = GHit.Location;
		Ground.Z += 15.f; // 바닥에서 살짝 띄움

		if (bHavePrev)
			DrawDebugLine(GetWorld(), Prev, Ground, Color, false, -1.f, 0, 3.f);
		Prev = Ground;
		bHavePrev = true;
	}
}


void AFabledMercenariesPlayerController::CmdDefend()
{
	if (AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass())))
		Mgr->IssueDefendSelected();
}

void AFabledMercenariesPlayerController::CmdStop()
{
	if (AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass())))
		Mgr->IssueStopSelected();
}

void AFabledMercenariesPlayerController::CmdFocus()
{
	if (AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass())))
		Mgr->IssueFocusSelected();
}

void AFabledMercenariesPlayerController::CmdUseHealPotion()
{
	// 대상 선택 없이 자신에게 즉시 사용 (P0: 아이템 1종)
	if (AFMSimManager* Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass())))
		Mgr->ActivateItem((int32)ItemType::HealPotion);
}
