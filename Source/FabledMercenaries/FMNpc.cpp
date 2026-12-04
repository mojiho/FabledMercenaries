#include "FMNpc.h"

#include "FMChatSubsystem.h"
#include "FMSimManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Kismet/GameplayStatics.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"

AFMNpc::AFMNpc()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval  = 0.2f;   // 거리만 재는 틱이다 — 매 프레임 돌 이유가 없다

	Body = CreateDefaultSubobject<UCapsuleComponent>(TEXT("Body"));
	SetRootComponent(Body);
	Body->InitCapsuleSize(40.f, 90.f);

	// 클릭(ECC_Visibility 트레이스)이 꽂혀야 말을 걸 수 있다. 물리는 필요 없다 —
	// 아바타·유닛이 NPC를 밀고 지나가도 상관없게 쿼리만 받는다.
	Body->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Body->SetCollisionResponseToAllChannels(ECR_Ignore);
	Body->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

	Mesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Mesh"));
	Mesh->SetupAttachment(Body);
	Mesh->SetRelativeLocation(FVector(0.f, 0.f, -90.f));   // 캡슐 바닥 = 발밑
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AFMNpc::BeginPlay()
{
	Super::BeginPlay();

	Mgr = Cast<AFMSimManager>(
		UGameplayStatics::GetActorOfClass(GetWorld(), AFMSimManager::StaticClass()));

	if (DisplayName.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("[FM] NPC '%s': 이름(DisplayName)이 비어 있어 말을 걸 수 없습니다"), *GetName());
		return;
	}

	// 이름으로 찾을 수 있게 등록 — 말풍선이 이걸 보고 내 머리 위를 찾는다
	if (UFMChatSubsystem* C = Chat())
		C->RegisterSpeaker(DisplayName, this, HeadHeight);
}

void AFMNpc::EndPlay(const EEndPlayReason::Type Reason)
{
	// 레벨을 나갈 때 등록부에서 빠진다 — 서브시스템은 GameInstance 소속이라 레벨보다 오래 산다
	if (UFMChatSubsystem* C = Chat())
		C->UnregisterSpeakerActor(this);

	Super::EndPlay(Reason);
}

UFMChatSubsystem* AFMNpc::Chat() const
{
	const UWorld* W = GetWorld();
	UGameInstance* GI = W ? W->GetGameInstance() : nullptr;
	return GI ? GI->GetSubsystem<UFMChatSubsystem>() : nullptr;
}

bool AFMNpc::DistanceToAvatar(float& OutDist) const
{
	const AFMSimManager* M = Mgr.Get();
	FVector AvatarPos;
	if (!M || !M->GetAvatarWorldPos(AvatarPos)) return false;

	OutDist = (float)FVector::Dist2D(GetActorLocation(), AvatarPos);
	return true;
}

void AFMNpc::Say(const FString& Text)
{
	if (Text.IsEmpty() || DisplayName.IsEmpty()) return;

	if (UFMChatSubsystem* C = Chat())
		C->Post(EFMChatChannel::Say, DisplayName, Text);
}

bool AFMNpc::TryTalk()
{
	if (Lines.Num() == 0 || DisplayName.IsEmpty()) return false;

	// 반경 밖이면 거절한다 — 부른 쪽(컨트롤러)이 클릭을 '그쪽으로 걸어가기'로 흘린다.
	// 아바타를 못 찾는 상황(전투 중 등)도 거절로 본다
	float Dist = 0.f;
	if (!DistanceToAvatar(Dist) || Dist > TalkRadius) return false;

	const int32 Idx = FMath::Clamp(NextLine, 0, Lines.Num() - 1);
	Say(Lines[Idx].ToString());
	NextLine = (Idx + 1) % Lines.Num();   // 끝나면 처음으로 — 분기 대화는 아직 없다
	return true;
}

void AFMNpc::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	const AFMSimManager* M = Mgr.Get();
	if (!M || M->IsInCombat()) return;   // 전투 중엔 말을 걸지 않는다

	if (bDrawDebugRadius)
	{
		DrawDebugCircle(GetWorld(), GetActorLocation(), TalkRadius, 32,
			FColor(120, 220, 140), false, -1.f, 0, 3.f,
			FVector(1, 0, 0), FVector(0, 1, 0), false);
	}

	float Dist = 0.f;
	const bool bInside = DistanceToAvatar(Dist) && Dist <= TalkRadius;

	// 들어오는 순간 한 번만 인사한다. 반경 경계에서 떨리면 쿨다운이 막아 준다
	if (bGreetOnApproach && bInside && !bAvatarInside && Lines.Num() > 0)
	{
		const float Now = GetWorld()->GetTimeSeconds();
		if (LastGreetTime < 0.f || Now - LastGreetTime >= GreetCooldown)
		{
			LastGreetTime = Now;
			Say(Lines[0].ToString());
			NextLine = Lines.Num() > 1 ? 1 : 0;   // 인사 다음 줄부터 이어 말한다
		}
	}

	bAvatarInside = bInside;
}
