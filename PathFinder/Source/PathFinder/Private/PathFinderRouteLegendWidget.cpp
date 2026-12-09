#include "PathFinderRouteLegendWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

TSharedRef<SWidget> UPathFinderRouteLegendWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UBorder* Background = WidgetTree->ConstructWidget<UBorder>();
		Background->SetBrushColor(FLinearColor(0.015f, 0.02f, 0.025f, 0.88f));
		Background->SetPadding(FMargin(16.0f, 12.0f));
		UVerticalBox* Content = WidgetTree->ConstructWidget<UVerticalBox>();
		Background->AddChild(Content);
		WidgetTree->RootWidget = Background;

		auto AddText = [this, Content](const FText& Text, int32 Size)
		{
			UTextBlock* Label = WidgetTree->ConstructWidget<UTextBlock>();
			Label->SetText(Text);
			FSlateFontInfo Font = Label->GetFont();
			Font.Size = Size;
			Label->SetFont(Font);
			Label->SetColorAndOpacity(FSlateColor(FLinearColor::White));
			Content->AddChildToVerticalBox(Label)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 7.0f));
		};
		auto AddRow = [this, Content](const FLinearColor& Color, const FText& Text)
		{
			UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>();
			Content->AddChildToVerticalBox(Row)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 5.0f));
			USizeBox* SwatchSize = WidgetTree->ConstructWidget<USizeBox>();
			SwatchSize->SetWidthOverride(18.0f);
			SwatchSize->SetHeightOverride(12.0f);
			UBorder* Swatch = WidgetTree->ConstructWidget<UBorder>();
			Swatch->SetBrushColor(Color);
			SwatchSize->AddChild(Swatch);
			UHorizontalBoxSlot* SwatchSlot = Row->AddChildToHorizontalBox(SwatchSize);
			SwatchSlot->SetVerticalAlignment(VAlign_Center);
			SwatchSlot->SetPadding(FMargin(0.0f, 0.0f, 9.0f, 0.0f));
			UTextBlock* Label = WidgetTree->ConstructWidget<UTextBlock>();
			Label->SetText(Text);
			Label->SetColorAndOpacity(FSlateColor(FLinearColor::White));
			Row->AddChildToHorizontalBox(Label);
		};
		const FLinearColor Unused = FLinearColor::FromSRGBColor(FColor(105, 105, 105, 220));
		AddText(NSLOCTEXT("PathFinder", "NetworkTrafficLegendTitle", "NETWORK TRAFFIC"), 16);
		AddText(NSLOCTEXT("PathFinder", "TrafficLegendDescription", "Average vehicles on segment"), 12);
		AddRow(Unused, NSLOCTEXT("PathFinder", "NetworkTrafficLegendUnassigned", "Unassigned route segment"));
		AddRow(FLinearColor::Green, NSLOCTEXT("PathFinder", "NetworkTrafficLegendIdle", "Assigned, idle: 0"));
		AddRow(FLinearColor(0.75f, 1.0f, 0.0f, 1.0f), NSLOCTEXT("PathFinder", "TrafficLegendLow", "Low: >0 to <0.25"));
		AddRow(FLinearColor(1.0f, 0.55f, 0.0f, 1.0f), NSLOCTEXT("PathFinder", "TrafficLegendMedium", "Medium: 0.25 to <0.75"));
		AddRow(FLinearColor(1.0f, 0.0f, 0.0f, 1.0f), NSLOCTEXT("PathFinder", "TrafficLegendHigh", "High: 0.75 and above"));
		SetVisibility(ESlateVisibility::HitTestInvisible);
	}
	return Super::RebuildWidget();
}
