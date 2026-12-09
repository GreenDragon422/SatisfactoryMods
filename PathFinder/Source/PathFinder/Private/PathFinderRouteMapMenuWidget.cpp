#include "PathFinderRouteMapMenuWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/GridPanel.h"
#include "Components/GridSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Components/SizeBox.h"
#include "Components/Spacer.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"
#include "Engine/Font.h"
#include "PathFinderRouteMapSubsystem.h"

namespace PathFinder::RouteMap::Menu
{
	const FLinearColor RouteMenuOrange = FLinearColor::FromSRGBColor(FColor(242, 101, 17, 235));
	const FLinearColor RouteMenuUnusedGrey = FLinearColor::FromSRGBColor(FColor(105, 105, 105, 220));
	const FLinearColor RouteMenuBackground = FLinearColor::FromSRGBColor(FColor(24, 25, 27, 245));
	const FLinearColor RouteMenuControl = FLinearColor::FromSRGBColor(FColor(38, 39, 42));
	const FLinearColor RouteMenuControlHover = FLinearColor::FromSRGBColor(FColor(54, 55, 58));
	const FLinearColor RouteMenuMutedText = FLinearColor::FromSRGBColor(FColor(170, 173, 178));
	const TCHAR* PathFinderRouteMenuWhiteTexturePath = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/01_White.01_White");
	const TCHAR* DirectionTexturePath = TEXT("/PathFinder2/RouteMap/T_PathFinderRouteDirection.T_PathFinderRouteDirection");
	const TCHAR* DescriptionFontPath = TEXT("/Game/FactoryGame/Interface/Font/DescriptionText.DescriptionText");

	FSlateFontInfo ResolveMenuFont(const int32 Size)
	{
		UFont* DescriptionFont = LoadObject<UFont>(nullptr, DescriptionFontPath);
		checkf(DescriptionFont != nullptr, TEXT("PathFinder requires FactoryGame's DescriptionText font"));
		return FSlateFontInfo(DescriptionFont, Size);
	}

	UTextBlock* AddText(UWidgetTree* WidgetTree, UVerticalBox* Parent, const FName Name, const FText& Text, const int32 Size, const FLinearColor& Color, const FMargin Padding)
	{
		UTextBlock* TextBlock = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Name);
		TextBlock->SetText(Text);
		TextBlock->SetFont(ResolveMenuFont(Size));
		TextBlock->SetColorAndOpacity(FSlateColor(Color));
		if (UVerticalBoxSlot* TextSlot = Parent->AddChildToVerticalBox(TextBlock))
		{
			TextSlot->SetPadding(Padding);
		}
		return TextBlock;
	}

	void AddLegendRow(
		UWidgetTree* WidgetTree,
		UGridPanel* Parent,
		const int32 RowIndex,
		const FName SymbolName,
		const FSlateBrush& SymbolBrush,
		const FVector2D& SymbolDimensions,
		const FText& Label)
	{
		USizeBox* SymbolSize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), SymbolName);
		SymbolSize->SetWidthOverride(SymbolDimensions.X);
		SymbolSize->SetHeightOverride(SymbolDimensions.Y);
		UImage* Symbol = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
		Symbol->SetBrush(SymbolBrush);
		SymbolSize->AddChild(Symbol);
		if (UGridSlot* SymbolSlot = Parent->AddChildToGrid(SymbolSize, RowIndex, 0))
		{
			SymbolSlot->SetPadding(FMargin(0.0f, 4.0f));
			SymbolSlot->SetHorizontalAlignment(HAlign_Center);
			SymbolSlot->SetVerticalAlignment(VAlign_Center);
		}

		UTextBlock* LabelText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		LabelText->SetText(Label);
		LabelText->SetFont(ResolveMenuFont(13));
		LabelText->SetColorAndOpacity(FSlateColor(FLinearColor::White));
		if (UGridSlot* LabelSlot = Parent->AddChildToGrid(LabelText, RowIndex, 1))
		{
			LabelSlot->SetPadding(FMargin(10.0f, 4.0f, 0.0f, 4.0f));
			LabelSlot->SetHorizontalAlignment(HAlign_Left);
			LabelSlot->SetVerticalAlignment(VAlign_Center);
		}
	}

	UCanvasPanelSlot* CopyCanvasSlot(UWidget* SourceWidget, UPanelWidget* Parent, UWidget* NewWidget)
	{
		UCanvasPanelSlot* SourceSlot = Cast<UCanvasPanelSlot>(SourceWidget != nullptr ? SourceWidget->Slot : nullptr);
		UCanvasPanelSlot* NewSlot = Cast<UCanvasPanelSlot>(Parent != nullptr ? Parent->AddChild(NewWidget) : nullptr);
		if (SourceSlot == nullptr || NewSlot == nullptr)
		{
			return nullptr;
		}
		NewSlot->SetLayout(SourceSlot->GetLayout());
		NewSlot->SetPosition(SourceSlot->GetPosition());
		NewSlot->SetSize(SourceSlot->GetSize());
		NewSlot->SetAutoSize(SourceSlot->GetAutoSize());
		NewSlot->SetZOrder(SourceSlot->GetZOrder());
		return NewSlot;
	}
}

UPathFinderRouteMapMenuWidget* UPathFinderRouteMapMenuWidget::AttachToMapContainer(UUserWidget* MapContainerWidget)
{
	if (MapContainerWidget == nullptr || MapContainerWidget->WidgetTree == nullptr)
	{
		return nullptr;
	}
	if (LoadObject<UFont>(nullptr, PathFinder::RouteMap::Menu::DescriptionFontPath) == nullptr)
	{
		return nullptr;
	}

	UWidget* VanillaMenu = MapContainerWidget->WidgetTree->FindWidget(TEXT("BPW_MapMenu"));
	int32 MenuIndex = INDEX_NONE;
	UPanelWidget* MenuParent = VanillaMenu != nullptr ? UWidgetTree::FindWidgetParent(VanillaMenu, MenuIndex) : nullptr;
	if (VanillaMenu == nullptr || MenuParent == nullptr || Cast<UCanvasPanelSlot>(VanillaMenu->Slot) == nullptr)
	{
		return nullptr;
	}
	for (int32 ChildIndex = 0; ChildIndex < MenuParent->GetChildrenCount(); ++ChildIndex)
	{
		if (UPathFinderRouteMapMenuWidget* ExistingMenu = Cast<UPathFinderRouteMapMenuWidget>(MenuParent->GetChildAt(ChildIndex)))
		{
			return ExistingMenu;
		}
	}

	UPathFinderRouteMapMenuWidget* RouteMenu = CreateWidget<UPathFinderRouteMapMenuWidget>(
		MapContainerWidget->GetOwningPlayer(), UPathFinderRouteMapMenuWidget::StaticClass(), TEXT("PathFinderRouteMapMenu"));
	if (RouteMenu == nullptr || PathFinder::RouteMap::Menu::CopyCanvasSlot(VanillaMenu, MenuParent, RouteMenu) == nullptr)
	{
		if (RouteMenu != nullptr)
		{
			RouteMenu->RemoveFromParent();
		}
		return nullptr;
	}

	RouteMenu->SetVisibility(ESlateVisibility::Collapsed);
	return RouteMenu;
}

TSharedRef<SWidget> UPathFinderRouteMapMenuWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UBorder* RootBorder = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("PathFinderRouteMenuBackground"));
		RootBorder->SetBrushColor(PathFinder::RouteMap::Menu::RouteMenuBackground);
		RootBorder->SetPadding(FMargin(22.0f, 18.0f));

		UVerticalBox* Content = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PathFinderRouteMenuContent"));
		RootBorder->AddChild(Content);
		PathFinder::RouteMap::Menu::AddText(WidgetTree, Content, TEXT("PathFinderRouteMenuTitle"), NSLOCTEXT("PathFinder", "RouteMenuTitle", "Path Finder"), 24, FLinearColor::White, FMargin(0.0f, 0.0f, 0.0f, 14.0f));

		RouteToggleButton = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("PathFinderRouteVisibilityButton"));
		UTexture2D* WhiteTexture = LoadObject<UTexture2D>(nullptr, PathFinder::RouteMap::Menu::PathFinderRouteMenuWhiteTexturePath);
		FSlateBrush BaseBrush;
		BaseBrush.SetResourceObject(WhiteTexture);
		BaseBrush.DrawAs = ESlateBrushDrawType::Image;
		FSlateBrush NormalBrush = BaseBrush;
		NormalBrush.TintColor = FSlateColor(PathFinder::RouteMap::Menu::RouteMenuControl);
		FSlateBrush HoveredBrush = BaseBrush;
		HoveredBrush.TintColor = FSlateColor(PathFinder::RouteMap::Menu::RouteMenuControlHover);
		FButtonStyle ButtonStyle;
		ButtonStyle.SetNormal(NormalBrush);
		ButtonStyle.SetHovered(HoveredBrush);
		ButtonStyle.SetPressed(HoveredBrush);
		ButtonStyle.SetNormalPadding(FMargin(0.0f));
		ButtonStyle.SetPressedPadding(FMargin(0.0f));
		RouteToggleButton->SetStyle(ButtonStyle);
		if (UVerticalBoxSlot* ToggleSlot = Content->AddChildToVerticalBox(RouteToggleButton))
		{
			ToggleSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 18.0f));
		}

		UHorizontalBox* ToggleContent = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
		RouteToggleButton->AddChild(ToggleContent);
		if (UButtonSlot* ToggleContentSlot = Cast<UButtonSlot>(ToggleContent->Slot))
		{
			ToggleContentSlot->SetPadding(FMargin(14.0f, 11.0f));
			ToggleContentSlot->SetHorizontalAlignment(HAlign_Fill);
		}

		UTextBlock* ToggleLabel = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		ToggleLabel->SetText(NSLOCTEXT("PathFinder", "RouteVisibilityLabel", "Show vehicle routes"));
		ToggleLabel->SetFont(PathFinder::RouteMap::Menu::ResolveMenuFont(13));
		ToggleLabel->SetColorAndOpacity(FSlateColor(FLinearColor::White));
		ToggleContent->AddChildToHorizontalBox(ToggleLabel);
		USpacer* ToggleSpacer = WidgetTree->ConstructWidget<USpacer>(USpacer::StaticClass());
		if (UHorizontalBoxSlot* SpacerSlot = ToggleContent->AddChildToHorizontalBox(ToggleSpacer))
		{
			SpacerSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		RouteToggleStatus = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		RouteToggleStatus->SetFont(PathFinder::RouteMap::Menu::ResolveMenuFont(13));
		RouteToggleStatus->SetColorAndOpacity(FSlateColor(PathFinder::RouteMap::Menu::RouteMenuOrange));
		ToggleContent->AddChildToHorizontalBox(RouteToggleStatus);

		PathFinder::RouteMap::Menu::AddText(WidgetTree, Content, TEXT("PathFinderRouteMenuLegendHeader"), NSLOCTEXT("PathFinder", "RouteMenuLegendHeader", "Legend"), 12, PathFinder::RouteMap::Menu::RouteMenuMutedText, FMargin(0.0f, 0.0f, 0.0f, 7.0f));
		UGridPanel* LegendGrid = WidgetTree->ConstructWidget<UGridPanel>(UGridPanel::StaticClass(), TEXT("PathFinderRouteLegendGrid"));
		Content->AddChildToVerticalBox(LegendGrid);
		FSlateBrush OrangeBrush;
		OrangeBrush.SetResourceObject(WhiteTexture);
		OrangeBrush.DrawAs = ESlateBrushDrawType::Image;
		OrangeBrush.TintColor = FSlateColor(PathFinder::RouteMap::Menu::RouteMenuOrange);
		FSlateBrush GreyBrush = OrangeBrush;
		GreyBrush.TintColor = FSlateColor(PathFinder::RouteMap::Menu::RouteMenuUnusedGrey);
		PathFinder::RouteMap::Menu::AddLegendRow(WidgetTree, LegendGrid, 0, TEXT("PathFinderUnusedRouteLegendSymbol"), GreyBrush, FVector2D(22.0f, 12.0f), NSLOCTEXT("PathFinder", "UnusedRouteLegend", "Unassigned route segment"));
		PathFinder::RouteMap::Menu::AddLegendRow(WidgetTree, LegendGrid, 1, TEXT("PathFinderUsedRouteLegendSymbol"), OrangeBrush, FVector2D(22.0f, 12.0f), NSLOCTEXT("PathFinder", "UsedRouteLegend", "Assigned route segment"));
		FSlateBrush DirectionBrush;
		UTexture2D* DirectionTexture = LoadObject<UTexture2D>(nullptr, PathFinder::RouteMap::Menu::DirectionTexturePath);
		DirectionBrush.SetResourceObject(DirectionTexture);
		DirectionBrush.DrawAs = ESlateBrushDrawType::Image;
		DirectionBrush.TintColor = FSlateColor(FLinearColor::White);
		const float DirectionAspectRatio = DirectionTexture != nullptr && DirectionTexture->GetSizeY() > 0
			? static_cast<float>(DirectionTexture->GetSizeX()) / static_cast<float>(DirectionTexture->GetSizeY())
			: 1.0f;
		PathFinder::RouteMap::Menu::AddLegendRow(
			WidgetTree,
			LegendGrid,
			2,
			TEXT("PathFinderDirectionLegendSymbol"),
			DirectionBrush,
			FVector2D(12.0f * DirectionAspectRatio, 12.0f),
			NSLOCTEXT("PathFinder", "DirectionLegend", "Direction of travel"));

		WidgetTree->RootWidget = RootBorder;
	}
	return Super::RebuildWidget();
}

void UPathFinderRouteMapMenuWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (RouteToggleButton != nullptr && !RouteToggleButton->OnClicked.IsAlreadyBound(this, &UPathFinderRouteMapMenuWidget::HandleRouteToggleClicked))
	{
		RouteToggleButton->OnClicked.AddDynamic(this, &UPathFinderRouteMapMenuWidget::HandleRouteToggleClicked);
	}
	UPathFinderRouteMapSubsystem* Subsystem = GetGameInstance() != nullptr ? GetGameInstance()->GetSubsystem<UPathFinderRouteMapSubsystem>() : nullptr;
	if (Subsystem != nullptr && !Subsystem->OnVisibilityChanged.IsAlreadyBound(this, &UPathFinderRouteMapMenuWidget::HandleRouteVisibilityChanged))
	{
		Subsystem->OnVisibilityChanged.AddDynamic(this, &UPathFinderRouteMapMenuWidget::HandleRouteVisibilityChanged);
	}
	RefreshRouteToggle();
}

void UPathFinderRouteMapMenuWidget::NativeDestruct()
{
	UPathFinderRouteMapSubsystem* Subsystem = GetGameInstance() != nullptr ? GetGameInstance()->GetSubsystem<UPathFinderRouteMapSubsystem>() : nullptr;
	if (Subsystem != nullptr)
	{
		Subsystem->OnVisibilityChanged.RemoveDynamic(this, &UPathFinderRouteMapMenuWidget::HandleRouteVisibilityChanged);
	}
	Super::NativeDestruct();
}

void UPathFinderRouteMapMenuWidget::HandleRouteToggleClicked()
{
	UPathFinderRouteMapSubsystem* Subsystem = GetGameInstance() != nullptr ? GetGameInstance()->GetSubsystem<UPathFinderRouteMapSubsystem>() : nullptr;
	if (Subsystem != nullptr)
	{
		Subsystem->ToggleRouteLayerVisibility();
	}
}

void UPathFinderRouteMapMenuWidget::HandleRouteVisibilityChanged(const bool bVisible)
{
	(void)bVisible;
	RefreshRouteToggle();
}

void UPathFinderRouteMapMenuWidget::RefreshRouteToggle()
{
	if (RouteToggleStatus == nullptr)
	{
		return;
	}
	UPathFinderRouteMapSubsystem* Subsystem = GetGameInstance() != nullptr ? GetGameInstance()->GetSubsystem<UPathFinderRouteMapSubsystem>() : nullptr;
	const bool bVisible = Subsystem == nullptr || Subsystem->IsRouteLayerVisible();
	RouteToggleStatus->SetText(bVisible ? NSLOCTEXT("PathFinder", "RouteVisibilityOn", "ON") : NSLOCTEXT("PathFinder", "RouteVisibilityOff", "OFF"));
	RouteToggleStatus->SetColorAndOpacity(FSlateColor(bVisible ? PathFinder::RouteMap::Menu::RouteMenuOrange : PathFinder::RouteMap::Menu::RouteMenuMutedText));
}
