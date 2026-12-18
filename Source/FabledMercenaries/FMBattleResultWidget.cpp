#include "FMBattleResultWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"

UFMBattleResultWidget::UFMBattleResultWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetIsFocusable(true);   // 모달로 띄울 때 포커스를 이 창이 받는다
}

void UFMBattleResultWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (ConfirmButton)
		ConfirmButton->OnClicked.AddUniqueDynamic(this, &UFMBattleResultWidget::HandleConfirmClicked);
}

void UFMBattleResultWidget::AddLine(UPanelWidget* List, const FString& Text, const FLinearColor& Color)
{
	if (!List || !WidgetTree) return;

	UTextBlock* Line = WidgetTree->ConstructWidget<UTextBlock>();
	Line->SetText(FText::FromString(Text));
	Line->SetFontSize(LineFontSize);
	Line->SetColorAndOpacity(FSlateColor(Color));
	List->AddChild(Line);
}

void UFMBattleResultWidget::ShowResult(const FFMBattleResult& Result)
{
	const FLinearColor Normal(0.90f, 0.90f, 0.90f);
	const FLinearColor Dead  (0.90f, 0.30f, 0.25f);
	const FLinearColor Gold  (1.00f, 0.80f, 0.25f);

	if (TitleText)
	{
		TitleText->SetText(FText::FromString(Result.bVictory ? TEXT("승리") : TEXT("패배")));
		TitleText->SetColorAndOpacity(FSlateColor(Result.bVictory ? Gold : Dead));
	}

	// 창을 다시 쓰므로 지난 전투의 줄부터 지운다
	if (MercList)   MercList->ClearChildren();
	if (RewardList) RewardList->ClearChildren();

	for (const FFMMercInfo& M : Result.Mercs)
	{
		const FString Name = M.ClassName.ToString();
		if (M.bAlive)
			AddLine(MercList, FString::Printf(TEXT("%s   HP %.0f / %.0f"), *Name, M.Hp, M.MaxHp), Normal);
		else
			AddLine(MercList, FString::Printf(TEXT("%s   쓰러짐"), *Name), Dead);
	}

	if (GoldText)
		GoldText->SetText(FText::FromString(
			FString::Printf(TEXT("골드 +%d  (보유 %d)"), Result.Gold, Result.TotalGold)));

	for (const FFMItemInfo& I : Result.Items)
		AddLine(RewardList, FString::Printf(TEXT("%s x%d"), *I.Name, I.Count), Normal);

	if (Result.Items.Num() == 0)
		AddLine(RewardList, TEXT("획득한 아이템 없음"), FLinearColor(0.5f, 0.5f, 0.5f));
}