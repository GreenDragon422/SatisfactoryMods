#include "PathFinderRouteMaintenanceStatusWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Engine/Font.h"

namespace PathFinder::RouteMaintenanceStatus
{
	const TCHAR* DescriptionFontPath = TEXT("/Game/FactoryGame/Interface/Font/DescriptionText.DescriptionText");
	constexpr int32 FontSize = 30;

	FSlateFontInfo ResolveStatusFont()
	{
		UFont* DescriptionFont = LoadObject<UFont>(nullptr, DescriptionFontPath);
		checkf(DescriptionFont != nullptr, TEXT("PathFinder requires FactoryGame's DescriptionText font"));
		return FSlateFontInfo(DescriptionFont, FontSize);
	}
}

void UPathFinderRouteMaintenanceStatusWidget::SetStatusText(const FText& Text, const bool bSucceeded)
{
	if (StatusText == nullptr)
	{
		return;
	}

	StatusText->SetText(Text);
	StatusText->SetColorAndOpacity(FSlateColor(bSucceeded ? FLinearColor(0.35f, 1.0f, 0.55f) : FLinearColor(1.0f, 0.45f, 0.15f)));
}

TSharedRef<SWidget> UPathFinderRouteMaintenanceStatusWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* RootCanvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("PathFinderRouteMaintenanceStatusRoot"));
		RootCanvas->SetVisibility(ESlateVisibility::HitTestInvisible);
		UBorder* Background = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("PathFinderRouteMaintenanceStatusBackground"));
		Background->SetBrushColor(FLinearColor(0.01f, 0.01f, 0.01f, 0.90f));
		Background->SetPadding(FMargin(18.0f, 10.0f));

		StatusText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("PathFinderRouteMaintenanceStatusText"));
		StatusText->SetFont(PathFinder::RouteMaintenanceStatus::ResolveStatusFont());
		StatusText->SetJustification(ETextJustify::Center);
		StatusText->SetColorAndOpacity(FSlateColor(FLinearColor::White));
		Background->AddChild(StatusText);

		if (UCanvasPanelSlot* StatusSlot = RootCanvas->AddChildToCanvas(Background))
		{
			StatusSlot->SetAnchors(FAnchors(0.5f, 0.16f));
			StatusSlot->SetAlignment(FVector2D(0.5f, 0.0f));
			StatusSlot->SetPosition(FVector2D::ZeroVector);
			StatusSlot->SetAutoSize(true);
		}

		WidgetTree->RootWidget = RootCanvas;
	}

	return Super::RebuildWidget();
}
