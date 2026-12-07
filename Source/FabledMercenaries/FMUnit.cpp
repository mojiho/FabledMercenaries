#include "FMUnit.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "FMItemTypes.h"
#include "Animation/AnimInstance.h"   // UAnimInstance::Montage_Play
#include "Animation/AnimMontage.h"    // UAnimMontage 정의
#include "Animation/AnimSequenceBase.h"
#include "UObject/ConstructorHelpers.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "TimerManager.h"            // 쓰러진 뒤 자세를 얼리는 타이머

void AFMUnit::SetCommandReady(bool bReady)
{
	if (bCommandReady == bReady) return;   // 매 프레임 불린다 — 바뀔 때만 건드린다
	bCommandReady = bReady;

	auto Apply = [this, bReady](UPrimitiveComponent* C)
	{
		if (!C) return;
		C->SetCustomDepthStencilValue(bReady ? CommandReadyStencil : 0);
		C->SetRenderCustomDepth(bReady);
	};

	// 무기까지 같이 켜야 실루엣이 끊기지 않는다
	Apply(Mesh);
	Apply(WeaponMesh);
	Apply(OffhandMesh);
}

AFMUnit::AFMUnit()
{
	PrimaryActorTick.bCanEverTick = false;   // 매니저가 갱신하니 자체 Tick 불필요
	Mesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Mesh"));
	SetRootComponent(Mesh);

	WeaponMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WeaponMesh"));
	WeaponMesh->SetupAttachment(Mesh,TEXT("weapon_r"));
	WeaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);		// 바닥 트레이스가 무기를 바닥으로 잡지 않게
	WeaponMesh->SetCastShadow(true);

	OffhandMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("OffhandMesh"));
	OffhandMesh->SetupAttachment(Mesh, TEXT("weapon_l"));
	OffhandMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);   // 무기와 같은 이유 — 바닥 트레이스에 안 걸리게
	OffhandMesh->SetCastShadow(true);
	
	// 기본 점프 동작 — BP_Unit 디테일에서 바꿔 끼울 수 있다
	static ConstructorHelpers::FObjectFinder<UAnimSequenceBase> JumpFinder(
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jump/MM_Jump.MM_Jump"));
	if (JumpFinder.Succeeded()) JumpAnim = JumpFinder.Object;

	static ConstructorHelpers::FObjectFinder<UAnimSequenceBase> FallFinder(
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jump/MM_Fall_Loop.MM_Fall_Loop"));
	if (FallFinder.Succeeded()) FallAnim = FallFinder.Object;

	// 쓰러지는 동작 기본값 — 정면에서 맞아 쓰러지는 3종.
	// Sim의 OnDeath가 피격 방향을 안 넘겨주므로(uint64 id 하나뿐) 방향별로 고르지 못한다.
	// 그래서 어느 방향에서 맞아도 어색하지 않은 정면 피격 쪽만 기본으로 둔다 —
	// 방향별로 쓰러지게 하려면 Sim의 OnDeath 시그니처부터 바꿔야 하고, 그러면 서버 사본과 더 벌어진다.
	static ConstructorHelpers::FObjectFinder<UAnimSequenceBase> Death1(
		TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_01.MM_Death_Front_01"));
	static ConstructorHelpers::FObjectFinder<UAnimSequenceBase> Death2(
		TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_02.MM_Death_Front_02"));
	static ConstructorHelpers::FObjectFinder<UAnimSequenceBase> Death3(
		TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_03.MM_Death_Front_03"));
	if (Death1.Succeeded()) DeathAnims.Add(Death1.Object);
	if (Death2.Succeeded()) DeathAnims.Add(Death2.Object);
	if (Death3.Succeeded()) DeathAnims.Add(Death3.Object);

	// 피격 동작 기본값(§4 넉백) — 넉백은 전부 크리이므로 가벼운 리액션(Lgt)이 아니라 Med/Hvy를 쓴다.
	// ⚠️ Rifle 폴더에 있지만 스켈레톤이 같아 그대로 재생된다. 총을 든 자세가 섞여 보이면
	//    BP_Unit 디테일에서 다른 동작으로 바꿔 끼우면 된다(HitReactAnims / HitReactBackAnims).
	//    마네킹에 맨손 피격 리액션은 들어 있지 않다(Unarmed 폴더엔 Attack/Jog/Walk/Jump뿐).
	static ConstructorHelpers::FObjectFinder<UAnimSequenceBase> Hit1(
		TEXT("/Game/Characters/Mannequins/Anims/Rifle/HitReact/MM_HitReact_Front_Med_01.MM_HitReact_Front_Med_01"));
	static ConstructorHelpers::FObjectFinder<UAnimSequenceBase> Hit2(
		TEXT("/Game/Characters/Mannequins/Anims/Rifle/HitReact/MM_HitReact_Front_Med_02.MM_HitReact_Front_Med_02"));
	static ConstructorHelpers::FObjectFinder<UAnimSequenceBase> Hit3(
		TEXT("/Game/Characters/Mannequins/Anims/Rifle/HitReact/MM_HitReact_Front_Hvy_01.MM_HitReact_Front_Hvy_01"));
	if (Hit1.Succeeded()) HitReactAnims.Add(Hit1.Object);
	if (Hit2.Succeeded()) HitReactAnims.Add(Hit2.Object);
	if (Hit3.Succeeded()) HitReactAnims.Add(Hit3.Object);

	static ConstructorHelpers::FObjectFinder<UAnimSequenceBase> HitBack(
		TEXT("/Game/Characters/Mannequins/Anims/Rifle/HitReact/MM_HitReact_Back_Med_01.MM_HitReact_Back_Med_01"));
	if (HitBack.Succeeded()) HitReactBackAnims.Add(HitBack.Object);
}

void AFMUnit::UpdateFromSim(const FVector& Loc, const FVector& FacingDir, EUnitAnim NewAnim, float DeltaSeconds)
{
	// 등장 연출 — 뒤쪽 출발점에서 진형 자리(Sim 위치)로 달려 들어오며 나타난다
	bool bEntering = false;
	if (EntranceTime >= 0.f)
	{
		EntranceTime += DeltaSeconds;
		const float Active = EntranceTime - EntranceDelay;                 // 음수 = 아직 출발 전 (안 보이는 채 대기)
		const float T      = FMath::Clamp(Active / FMath::Max(EntranceRunTime, 0.05f), 0.f, 1.f);
		CurrentEntranceOffset = EntranceFrom * (1.f - FMath::InterpEaseOut(0.f, 1.f, T, 2.f));   // 도착할수록 감속
		SetFadeAlpha(FMath::Clamp(Active / FMath::Max(EntranceFadeTime, 0.05f), 0.f, 1.f));
		bEntering = T < 1.f;

		if (T >= 1.f && Active >= EntranceFadeTime)
		{
			EntranceTime = -1.f;                  // 끝 — 완전히 보이고 제자리
			CurrentEntranceOffset = FVector::ZeroVector;
			SetFadeAlpha(1.f);
		}
	}
	// 래그돌로 넘어간 시체는 물리가 위치를 쥐고 있다. Mesh가 루트라 아래에서 SetActorLocation을
	// 계속 부르면 매 프레임 시체를 Sim 자리로 순간이동시켜 사지가 경련하듯 떨린다.
	// 페이드는 위에서 이미 끝냈다 — 여기서 빠져도 시체는 정상적으로 나타난다
	if (Mesh && Mesh->IsSimulatingPhysics()) return;

	const FVector VisLoc(Loc.X + CurrentEntranceOffset.X, Loc.Y + CurrentEntranceOffset.Y, Loc.Z);

	// 속도 = (화면) 위치 변화량 / dt (이전 위치가 있을 때만)
	const float HorizMove = bHasPrev ? FVector::Dist2D(VisLoc, PrevLoc) : 0.f;
	if (bHasPrev && DeltaSeconds > 0.f)
		ActualSpeed = HorizMove / DeltaSeconds;

	// 움직이는 중이면 블렌드스페이스를 달리기 지점으로 — 멈추면 0이라 대기 모션 그대로
	const bool bMoving = ActualSpeed > 5.f;
	Speed = (bAlwaysRunAnim && bMoving) ? FMath::Max(ActualSpeed, RunAnimSpeed) : ActualSpeed;
	PrevLoc = VisLoc;
	bHasPrev = true;

	// 지면 높이(Loc.Z)를 그대로 쓰지 않고 발 높이를 중력으로 굴린다 — 경사는 따라가고, 턱에선 떨어지고, 점프는 포물선
	UpdateVertical(Loc.Z, HorizMove, DeltaSeconds);
	const FVector DrawLoc(VisLoc.X, VisLoc.Y, VisualZ);

	SetActorLocation(DrawLoc);

	// 달려 들어오는 동안은 진행 방향을 보고 달리기 상태로 (Sim 유닛은 이미 제자리에 서 있어 Idle이다)
	if (bEntering && !bDead && NewAnim != EUnitAnim::Dead)
	{
		const FVector RunDir = -EntranceFrom.GetSafeNormal2D();
		if (!RunDir.IsNearlyZero())
		{
			FRotator R = RunDir.Rotation();
			R.Yaw += MeshYawOffset;
			SetActorRotation(R);
		}
		Anim = (ActualSpeed > 5.f) ? EUnitAnim::Move : EUnitAnim::Idle;
		return;
	}

	if (!FacingDir.IsNearlyZero())
	{
		FRotator R = FacingDir.Rotation();
		R.Yaw += MeshYawOffset;
		SetActorRotation(R);
	}
	// 무기 공격 동작이 있으면 선딜 동안 AnimBP의 맨손 공격(펀치) 상태로 가지 않게 — 대기 자세로 있다가 타격 순간 휘두른다
	Anim = (NewAnim == EUnitAnim::Attack && WeaponAttackAnims.Num() > 0) ? EUnitAnim::Idle : NewAnim;
}

void AFMUnit::UpdateVertical(float GroundZ, float HorizMove, float DeltaSeconds)
{
	// 첫 프레임 / 시체 — 바로 바닥에
	if (!bHasVisualZ || bDead)
	{
		VisualZ = GroundZ;
		bHasVisualZ = true;
		if (bAirborne) Land();
		return;
	}

	if (bAirborne)
	{
		VertVel -= Gravity * DeltaSeconds;
		VisualZ += VertVel * DeltaSeconds;
		AirTime += DeltaSeconds;

		// 낙하 루프로 넘길 때 — ① 걸어서 떨어지는 중이거나 ② 점프 동작이 끝났는데 아직 떨어지는 중.
		// ②는 턱에서 앞으로 뛰어내린 경우다: 체공이 점프 동작보다 길어서, 안 넘기면
		// 공중에서 대기/달리기 자세로 떨어져 '멈춘 뒤 떨어지는' 것처럼 보인다.
		// 작은 턱에서 깜빡이지 않게 FallAnimDelay만큼은 기다린다.
		const bool bJumpAnimHolding = bJumped && AirTime < JumpAnimEnd;
		if (!bJumpAnimHolding && !FallMontage.IsValid() && FallAnim && AirTime >= FallAnimDelay && Mesh)
			if (UAnimInstance* Inst = Mesh->GetAnimInstance())
				FallMontage = Inst->PlaySlotAnimationAsDynamicMontage(FallAnim, TEXT("DefaultSlot"), 0.1f, 0.15f, 1.f, 1000);

		if (VisualZ <= GroundZ)
		{
			VisualZ = GroundZ;
			if (VertVel <= 0.f) Land();          // 내려오다 바닥에 닿음 = 착지 (올라가는 중이면 바닥을 따라 밀려 올라감)
		}
		return;
	}

	// 이번 프레임 수평 이동량으로 '걸어서 내려갈 수 있는' 최대 낙차 — 넘으면 턱/낭떠러지
	const float WalkableDrop = HorizMove * FMath::Tan(FMath::DegreesToRadians(WalkableSlopeDeg)) + 2.f;
	const float Diff = GroundZ - VisualZ;

	if (Diff < -WalkableDrop)
	{
		bAirborne = true;                        // 걸어 나감 — 초속 0으로 낙하 시작
		bJumped   = false;
		VertVel   = 0.f;
		AirTime   = 0.f;
	}
	else if (Diff > WalkableDrop)
	{
		// 높은 턱은 SimManager가 막으므로 여기 오는 건 허용치 이하의 낮은 턱 — 툭 튀지 않게 빠르게 따라붙는다
		VisualZ = FMath::FInterpTo(VisualZ, GroundZ, DeltaSeconds, StepUpInterpSpeed);
		if (GroundZ - VisualZ < 1.f) VisualZ = GroundZ;
	}
	else
	{
		VisualZ = GroundZ;                       // 걸을 수 있는 경사 — 바닥에 붙는다
	}
}

void AFMUnit::Land()
{
	bAirborne = false;
	bJumped   = false;
	VertVel   = 0.f;
	AirTime   = 0.f;
	if (Mesh)
		if (UAnimInstance* Inst = Mesh->GetAnimInstance())
		{
			if (UAnimMontage* M = FallMontage.Get()) Inst->Montage_Stop(0.15f, M);
			// 점프 동작은 착지 순간에 끊는다 — 지형이 들쭉날쭉해 예상보다 일찍/늦게 닿아도
			// 공중에서 달리기가 섞이거나 땅에서 점프 동작 뒷부분을 계속 재생하지 않게
			if (UAnimMontage* J = JumpMontage.Get()) Inst->Montage_Stop(0.1f, J);
		}
	FallMontage.Reset();
	JumpMontage.Reset();
}

void AFMUnit::PlayEntrance(const FVector& FromOffset, float RunTime, float Delay)
{
	// 시체로 스폰된 용병은 달려오지 않고 제자리에서 나타나기만
	const bool bCorpse = bDead || Anim == EUnitAnim::Dead;
	EntranceFrom          = bCorpse ? FVector::ZeroVector : FVector(FromOffset.X, FromOffset.Y, 0.f);
	CurrentEntranceOffset = EntranceFrom;
	EntranceRunTime       = RunTime;
	EntranceDelay         = Delay;
	EntranceTime          = 0.f;
	bHasPrev              = false;   // 출발점으로 순간이동하는 첫 프레임을 '달리기'로 재지 않게
	bHasVisualZ           = false;
	SetFadeAlpha(0.f);

	if (bCorpse)
	{
		// 지난 전투에서 죽어 시체로 스폰되는 용병. 여기서 자세를 안 잡으면
		// 애님 그래프의 진입 상태에서 Dead로 가는 전이에만 의존하게 되고,
		// 그 전이가 없으면 시체가 선 채로 전투를 구경한다
		PlayDeathPose(/*bStartAtEnd*/ true);
	}
	else
	{
		// 액터가 전투 사이에 재사용될 수 있다 — 지난 전투에서 시체로 만들어 둔 걸 되돌린다.
		// 안 하면 되살린 용병이 쓰러진 자세 그대로 미끄러져 다닌다
		EndRagdoll();
	}
}

void AFMUnit::SetFadeAlpha(float Alpha)
{
	if (!Mesh) return;
	Mesh->SetScalarParameterValueOnMaterials(TEXT("FadeAlpha"), Alpha);
	Mesh->SetVisibility(Alpha > 0.01f);   // 디더는 0에서도 점이 남을 수 있다 — 완전히 숨긴다
	if (WeaponMesh)  WeaponMesh->SetVisibility(Alpha > 0.99f);  // 몸이 다 나타난 뒤에 무기 표시
	if (OffhandMesh) OffhandMesh->SetVisibility(Alpha > 0.99f);
}

bool AFMUnit::StartJump()
{
	if (bDead || bAirborne || !bHasVisualZ) return false;

	// 최고점 = JumpHeight가 되는 초속: v0 = √(2gh), 체공 = 2·v0/g (같은 높이에 착지할 때)
	const float G = FMath::Max(Gravity, 1.f);
	VertVel   = FMath::Sqrt(2.f * G * JumpHeight);
	bAirborne = true;
	bJumped   = true;
	AirTime   = 0.f;

	// 같은 높이에 내릴 때의 체공 시간 — 애님 길이를 여기에 맞춘다.
	// 턱에서 뛰어내리면 실제 체공이 이보다 길어진다 → 그때부턴 낙하 루프로 넘긴다(UpdateVertical)
	const float AirDuration = 2.f * VertVel / G;
	JumpAnimEnd = AirDuration;

	if (JumpAnim && Mesh)
		if (UAnimInstance* Inst = Mesh->GetAnimInstance())
		{
			const float Rate = JumpAnim->GetPlayLength() / FMath::Max(AirDuration, 0.05f);
			// BlendOutTriggerTime=0 — 기본값(-1)은 '끝나기 BlendOutTime 전부터' 빠지기 시작한다.
			// 체공 0.63초에 블렌드아웃 0.15초면 아직 80cm 공중인데 아래 로코모션(달리기)이 섞여 올라온다.
			// 0으로 두면 동작이 끝난 뒤에 빠지고, 실제 착지는 Land()가 끊는다
			JumpMontage = Inst->PlaySlotAnimationAsDynamicMontage(
				JumpAnim, TEXT("DefaultSlot"), 0.05f, 0.15f, Rate, 1, /*BlendOutTriggerTime*/ 0.f);
		}
	return true;
}

void AFMUnit::PlayOneShot(UAnimMontage* M, float Rate)
{
	if (!M || !Mesh) return;
	if (UAnimInstance* Inst = Mesh->GetAnimInstance())
		Inst->Montage_Play(M, Rate);
}

void AFMUnit::NotifyAttackFired()
{
	// 무기 공격 동작이 있으면 콤보 순서대로 (A → B → C → A …). 타격 순간에 시작한다
	if (WeaponAttackAnims.Num() > 0 && Mesh)
	{
		UAnimSequenceBase* SwingAnim = WeaponAttackAnims[AttackComboIndex % WeaponAttackAnims.Num()];
		AttackComboIndex = (AttackComboIndex + 1) % WeaponAttackAnims.Num();
		if (SwingAnim)
			if (UAnimInstance* Inst = Mesh->GetAnimInstance())
				Inst->PlaySlotAnimationAsDynamicMontage(SwingAnim, TEXT("DefaultSlot"), 0.08f, 0.25f, WeaponAttackRate);
	}
	else
	{
		PlayOneShot(AttackMontage);
	}
	BP_OnAttackFired();
}

void AFMUnit::NotifyDamaged(bool bFromBehind, bool bCrit)
{
	if (bCrit) PlayOneShot(HitMontage);   // 매 타격마다 끊으면 지저분함 → 크리만 권장
	BP_OnDamaged(bFromBehind, bCrit);
}

void AFMUnit::NotifyKnockback(float Seconds, bool bFromBehind)
{
	// 등 뒤 전용 동작이 있으면 그걸, 없으면 정면 것을 쓴다
	const TArray<TObjectPtr<UAnimSequenceBase>>& Pool =
		(bFromBehind && HitReactBackAnims.Num() > 0) ? HitReactBackAnims : HitReactAnims;

	if (Pool.Num() > 0 && Mesh && !bDead)
	{
		// 연출용 — 결정성이 필요한 값이 아니다(Sim의 Rand01을 돌리면 서버와 갈린다)
		if (UAnimSequenceBase* Hit = Pool[FMath::RandHelper(Pool.Num())].Get())
			if (UAnimInstance* Inst = Mesh->GetAnimInstance())
			{
				// 긴 동작은 속도를 올려 HitReactMaxTime 안에 끝낸다 — 다 밀린 뒤에도
				// 비틀거리고 있으면 다음 명령에 반응이 느린 것처럼 보인다
				float Rate = 1.f;
				if (HitReactMaxTime > 0.f && Hit->GetPlayLength() > HitReactMaxTime)
					Rate = Hit->GetPlayLength() / HitReactMaxTime;

				// 블렌드인을 거의 0으로 — 맞은 순간 자세가 바뀌어야 타격감이 난다.
				// BlendOutTriggerTime=0: 기본값(-1)은 '끝나기 BlendOutTime 전부터' 빠져서
				// 아직 밀리는 중에 아래 달리기 자세가 섞여 올라온다(점프와 같은 함정).
				Inst->PlaySlotAnimationAsDynamicMontage(
					Hit, TEXT("DefaultSlot"), 0.02f, 0.15f, Rate, 1, /*BlendOutTriggerTime*/ 0.f);
			}
	}

	BP_OnKnockback(Seconds, bFromBehind);
}

bool AFMUnit::PlayDeathPose(bool bStartAtEnd)
{
	if (DeathAnims.Num() == 0 || !Mesh)
	{
		UE_LOG(LogTemp, Warning, TEXT("[FM] %s 사망 동작 없음 — DeathAnims %d개, Mesh %s (DeathMontage로 넘어감)"),
			*GetName(), DeathAnims.Num(), Mesh ? TEXT("있음") : TEXT("없음"));
		return false;
	}

	UAnimSequenceBase* Fall = DeathAnims[FMath::RandHelper(DeathAnims.Num())].Get();   // 연출용 — 결정성이 필요한 값이 아니다
	if (!Fall) return false;

	const float Len = Fall->GetPlayLength();

	// 애님 그래프를 거치지 않고 이 동작만 직접 재생한다.
	// 시체는 애님 그래프가 할 일이 없으므로 통째로 꺼 두는 편이 단순하고 확실하다.
	// (되돌리기는 EndRagdoll의 SetAnimationMode(AnimationBlueprint).)
	//
	// ※ 이 길을 고른 원래 이유 — "ABP_Unit이 DefaultSlot을 상체에만 블렌드한다" — 는 오진이었다.
	//    DefaultSlot은 전신 슬롯이다(2026-11-28 MCP 실측). 진짜 원인은 MM_Death_* 자체가
	//    선 채로 허리만 꺾인 자세로 끝나는 것이고, 그건 래그돌(bRagdollOnDeath)이 해결한다.
	//    즉 슬롯 몬타주로 바꿔도 되지만, 지금 이 방식도 맞게 동작하므로 굳이 바꾸지 않는다.
	Mesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);

	if (bStartAtEnd)
	{
		// 전투 시작부터 시체 — 쓰러지는 과정을 보여 줄 게 아니라 이미 끝나 있어야 한다
		Mesh->SetAnimation(Fall);
		Mesh->Stop();
		Mesh->SetPosition(Len, /*bFireNotifies*/ false);
	}
	else
	{
		// 한 번 재생하고 마지막 프레임에 그대로 선다 (싱글 노드는 루프를 끄면 끝에서 멈춘다)
		Mesh->PlayAnimation(Fall, /*bLooping*/ false);
	}

	// 동작이 끝나는 순간 물리로 넘긴다(또는 그 자세에서 멈춘다).
	// 전투 시작부터 시체면 쓰러지는 과정을 보여 줄 게 아니니 곧바로
	const float Hold = bStartAtEnd ? 0.05f : (Len + 0.05f);
	GetWorldTimerManager().SetTimer(DeathFreezeTimer, this, &AFMUnit::OnDeathAnimEnd, Hold, false);

	return true;
}

void AFMUnit::NotifyDeath()
{
	bDead = true;

	// DeathAnims를 비워 뒀으면 예전 경로 — 몬타주가 있으면 그것, 없으면 애님 그래프 Dead 상태
	if (!PlayDeathPose(/*bStartAtEnd*/ false))
		PlayOneShot(DeathMontage);

	BP_OnDeath();
}

void AFMUnit::StartRagdoll()
{
	if (!Mesh || Mesh->IsSimulatingPhysics()) return;

	// 엔진 기본 Ragdoll 프로파일 — PhysicsBody로 WorldStatic(바닥)에만 부딪히고
	// Visibility와 Pawn은 무시한다. 이 프로젝트의 바닥 높이 측정·장애물 판정·클릭이
	// 전부 ECC_Visibility라서, 산 유닛이 시체를 밟고 올라서거나 시체에 길이 막히는 일이 없다
	Mesh->SetCollisionProfileName(TEXT("Ragdoll"));
	Mesh->SetSimulatePhysics(true);
	Mesh->WakeAllRigidBodies();
}

void AFMUnit::EndRagdoll()
{
	if (!Mesh) return;

	if (Mesh->IsSimulatingPhysics())
	{
		Mesh->SetSimulatePhysics(false);
		Mesh->SetCollisionProfileName(TEXT("NoCollision"));   // 원래 설정 — 유닛은 충돌이 없다
	}

	Mesh->bPauseAnims = false;
	if (Mesh->GetAnimationMode() != EAnimationMode::AnimationBlueprint)
		Mesh->SetAnimationMode(EAnimationMode::AnimationBlueprint);
}

void AFMUnit::OnDeathAnimEnd()
{
	if (!Mesh) return;

	if (bRagdollOnDeath)
	{
		// 쓰러지는 동작이 선 자세로 끝나므로 여기서 물리에 넘긴다 — 나머지는 중력이 한다
		StartRagdoll();
		return;
	}

	// 끝까지 눕는 동작을 넣어 래그돌을 끈 경우. bPauseAnims는 '애니메이션 틱만' 멈추고
	// 본은 계속 갱신한다 — 메시는 정상으로 보이고 자세만 고정된다.
	// 시체는 더 움직일 일이 없으니 애님을 계속 돌릴 이유도 없다
	Mesh->bPauseAnims = true;
}

void AFMUnit::NotifySkillCast(int32 SkillType)
{
	if (TObjectPtr<UAnimMontage>* M = SkillMontages.Find(SkillType))
		PlayOneShot(M->Get());
	BP_OnSkillCast(SkillType);
}

void AFMUnit::BeginPlay()
{
	Super::BeginPlay();
	UnarmedAttackMontage = AttackMontage;   // BP_Unit에 지정된 기본(맨손) 공격 모션 기억
}

void AFMUnit::SetWeaponVisual(const FFMWeaponVisual* V)
{
	WeaponMesh->SetStaticMesh(V ? V->Mesh.Get() : nullptr);
	if (V)
	{
		WeaponMesh->AttachToComponent(Mesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale, V->Socket);
		WeaponMesh->SetRelativeScale3D(FVector(V->Scale));
	}
	AttackMontage = (V && V->AttackMontage) ? V->AttackMontage.Get() : UnarmedAttackMontage.Get();
	// 로드 안 된 동작(예: Paragon 팩이 없는 PC)은 빼고 담는다 — 하나도 없으면 맨손 공격 모션으로 돌아간다
	WeaponAttackAnims.Reset();
	if (V)
		for (UAnimSequenceBase* A : V->AttackAnims)
			if (A) WeaponAttackAnims.Add(A);
	WeaponAttackRate = V ? FMath::Max(V->AttackAnimRate, 0.05f) : 1.f;
	AttackComboIndex = 0;

	// 왼손 — 세트 무기면 방패/두 번째 무기, 아니면 비운다
	UStaticMesh* Off = V ? V->OffhandMesh.Get() : nullptr;
	OffhandMesh->SetStaticMesh(Off);
	if (Off)
	{
		OffhandMesh->AttachToComponent(Mesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale, V->OffhandSocket);
		OffhandMesh->SetRelativeScale3D(FVector(V->OffhandScale));
	}
}