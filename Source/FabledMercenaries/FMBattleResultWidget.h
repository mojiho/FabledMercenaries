#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "FMGameInstance.h"
#include "FMBattleResultWidget.generated.h"

class UTextBlock;
class UPanelWidget;
class UButton;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FFMResultConfirmed);

/**
 * 전투 결과 창 (WBP_BattleResult의 부모). 배치는 WBP, 내용은 여기서 채운다.
 * 띄우고 닫는 건 컨트롤러가 한다 — 이 창은 확인을 눌렀다고 알리기만 한다.
 */
UCLASS(Abstract)
class FABLEDMERCENARIES_API UFMBattleResultWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	UFMBattleResultWidget(const FObjectInitializer& ObjectInitializer);
	
	void ShowResult(const FFMBattleResult& Result);
	
	UPROPERTY(BlueprintAssignable, Category="Results") FFMResultConfirmed OnConfirmed;
	
protected:
	UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock>   TitleText;
	UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> MercList;
	UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock>   GoldText;
	UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> RewardList;
	UPROPERTY(meta = (BindWidget)) TObjectPtr<UButton>      ConfirmButton;
	
	UPROPERTY(EditDefaultsOnly, Category = "Result") float LineFontSize = 18.f;

	virtual void NativeOnInitialized() override;

	UFUNCTION() void HandleConfirmClicked() { OnConfirmed.Broadcast(); }

private:
	void AddLine(UPanelWidget* List, const FString& Text, const FLinearColor& Color);
	
};