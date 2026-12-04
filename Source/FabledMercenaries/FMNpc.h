#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FMNpc.generated.h"

/**
 * 말을 거는 NPC — 마을·탐험맵에 놓는 대화 상대.
 *
 * 전투 유닛(AFMUnit)과 아무 관계가 없다. Sim에 들어가지 않고 싸우지도 않는다 —
 * 말풍선과 채팅 로그에만 등장한다. 그래서 Sim(순수 C++)은 NPC의 존재를 모른다.
 *
 * 말하는 길:
 *   AFMNpc::Say → UFMChatSubsystem::Post(Say, 이름, 본문)
 *                 → 채팅창에 "이름: 본문"  +  말풍선이 이 액터 머리 위에 뜬다
 *
 * 풍선이 '이름'만 보고 이 액터를 찾을 수 있게 BeginPlay에서 채팅 서브시스템의
 * 말하는 주체 등록부에 스스로 등록한다(`RegisterSpeaker`). 등록부를 쓰는 덕에
 * 말풍선 위젯은 NPC라는 타입을 몰라도 되고, 나중에 다른 플레이어의 아바타도 같은 길로 붙는다.
 *
 * 말을 거는 방법 두 가지 (둘 다 켜 둘 수 있다):
 *  - 다가가면 먼저 인사한다 (`bGreetOnApproach`) — 반경에 '들어오는 순간' 한 번만.
 *  - 클릭하면 다음 대사를 말한다 — 컨트롤러가 `TryTalk()`을 부른다. 반경 밖이면 거절하고,
 *    클릭은 평소처럼 '그쪽으로 걸어가기'가 된다(걸어가서 다시 클릭하면 말이 걸린다).
 *
 * 외형은 BP 자식에서 붙인다(`Mesh`에 스켈레탈 메시 + ABP). C++은 클릭이 꽂히도록
 * 캡슐 하나를 루트로 들고 있을 뿐이다 — 메시가 없어도 말은 걸린다.
 */
UCLASS(Blueprintable)
class FABLEDMERCENARIES_API AFMNpc : public AActor
{
	GENERATED_BODY()

public:
	AFMNpc();
	virtual void Tick(float DeltaSeconds) override;

	/** 이 NPC가 한 줄 말한다. 채팅 로그 + 머리 위 말풍선 */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	void Say(const FString& Text);

	/**
	 * 말을 건다 — 다음 대사를 말하고 true. 대사가 없거나 아바타가 `TalkRadius` 밖이면 false.
	 * false면 부른 쪽이 클릭을 '이동'으로 흘려야 한다(멀리서 클릭했다 = 그쪽으로 걸어간다).
	 */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool TryTalk();

	/** 화면·로그에 쓰는 이름. 말풍선 등록 키이기도 하다 */
	UFUNCTION(BlueprintPure, Category = "NPC")
	const FString& GetDisplayName() const { return DisplayName; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	/** 이름. 비워 두면 말을 걸 수 없다(풍선이 누구 머리 위인지 알 수 없다) */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "NPC")
	FString DisplayName = TEXT("마을 사람");

	/**
	 * 대사 목록. 클릭할 때마다 한 줄씩 내려가고 끝나면 처음으로 돌아간다.
	 * 분기 대화는 아직 없다 — 생기면 여기 대신 대화 테이블(DataTable)을 보게 된다.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "NPC", meta = (MultiLine = true))
	TArray<FText> Lines;

	/** 이 거리 안에서만 말이 걸린다 (cm) */
	UPROPERTY(EditAnywhere, Category = "NPC")
	float TalkRadius = 300.f;

	/** 다가오면 먼저 인사할지 — 반경에 들어오는 순간 첫 대사를 말한다 */
	UPROPERTY(EditAnywhere, Category = "NPC")
	bool bGreetOnApproach = true;

	/** 인사를 다시 하기까지의 최소 간격(초). 반경을 들락날락해도 이만큼은 조용하다 */
	UPROPERTY(EditAnywhere, Category = "NPC")
	float GreetCooldown = 20.f;

	/** 발밑 기준 머리 높이(cm) — 말풍선이 뜨는 높이 */
	UPROPERTY(EditAnywhere, Category = "NPC")
	float HeadHeight = 195.f;

	/** 아트가 붙기 전까지 대화 반경을 화면에 그린다 */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawDebugRadius = false;

	/** 클릭이 꽂히는 몸통. 메시가 없어도 말을 걸 수 있어야 한다 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<class UCapsuleComponent> Body;

	/** 외형 — BP 자식에서 메시와 ABP를 꽂는다 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<class USkeletalMeshComponent> Mesh;

private:
	class UFMChatSubsystem* Chat() const;

	/** 아바타까지의 평면 거리. 아바타가 없으면 false */
	bool DistanceToAvatar(float& OutDist) const;

	TWeakObjectPtr<class AFMSimManager> Mgr;

	/** 다음에 말할 대사 번호 */
	int32 NextLine = 0;

	/** 지난 틱에 아바타가 반경 안이었나 — '들어오는 순간'만 잡는 에지 검출 */
	bool bAvatarInside = false;

	/** 마지막으로 인사한 월드 시각(초). 음수 = 아직 한 번도 안 했다 */
	float LastGreetTime = -1.f;
};
