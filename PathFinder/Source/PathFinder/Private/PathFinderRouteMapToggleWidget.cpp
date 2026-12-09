#include "PathFinderRouteMapToggleWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/PanelWidget.h"
#include "Components/SizeBox.h"
#include "PathFinderRouteMapMenuWidget.h"
#include "UObject/UnrealType.h"

namespace PathFinder::RouteMap::Toggle
{
	const TCHAR* ToggleStandardButtonClassPath = TEXT("/Game/FactoryGame/Interface/UI/InGame/-Shared/Widget_StandardButton.Widget_StandardButton_C");

	UHorizontalBox* ResolveOrCreateMenuButtonBox(UUserWidget* MapContainerWidget)
	{
		UWidgetTree* WidgetTree = MapContainerWidget != nullptr ? MapContainerWidget->WidgetTree : nullptr;
		if (WidgetTree == nullptr)
		{
			return nullptr;
		}

		if (UHorizontalBox* CartographButtonBox = Cast<UHorizontalBox>(WidgetTree->FindWidget(TEXT("MenuShowHideButtonHBox"))))
		{
			return CartographButtonBox;
		}
		if (UHorizontalBox* PathFinderButtonBox = Cast<UHorizontalBox>(WidgetTree->FindWidget(TEXT("PathFinderMenuShowHideButtonHBox"))))
		{
			return PathFinderButtonBox;
		}

		UWidget* VanillaButton = WidgetTree->FindWidget(TEXT("ShowHideButton"));
		UCanvasPanelSlot* VanillaButtonSlot = Cast<UCanvasPanelSlot>(VanillaButton != nullptr ? VanillaButton->Slot : nullptr);
		int32 VanillaButtonIndex = INDEX_NONE;
		UPanelWidget* ButtonParent = VanillaButton != nullptr ? UWidgetTree::FindWidgetParent(VanillaButton, VanillaButtonIndex) : nullptr;
		if (VanillaButton == nullptr || VanillaButtonSlot == nullptr || ButtonParent == nullptr || VanillaButtonIndex == INDEX_NONE)
		{
			return nullptr;
		}

		const FAnchorData OriginalLayout = VanillaButtonSlot->GetLayout();
		const FVector2D OriginalPosition = VanillaButtonSlot->GetPosition();
		const FVector2D OriginalSize = VanillaButtonSlot->GetSize();
		const bool bOriginalAutoSize = VanillaButtonSlot->GetAutoSize();
		const int32 OriginalZOrder = VanillaButtonSlot->GetZOrder();
		ButtonParent->RemoveChildAt(VanillaButtonIndex);

		UHorizontalBox* ButtonBox = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("PathFinderMenuShowHideButtonHBox"));
		UCanvasPanelSlot* ButtonBoxSlot = Cast<UCanvasPanelSlot>(ButtonParent->InsertChildAt(VanillaButtonIndex, ButtonBox));
		if (ButtonBoxSlot == nullptr)
		{
			UCanvasPanelSlot* RestoredButtonSlot = Cast<UCanvasPanelSlot>(ButtonParent->InsertChildAt(VanillaButtonIndex, VanillaButton));
			if (RestoredButtonSlot != nullptr)
			{
				RestoredButtonSlot->SetLayout(OriginalLayout);
				RestoredButtonSlot->SetPosition(OriginalPosition);
				RestoredButtonSlot->SetSize(OriginalSize);
				RestoredButtonSlot->SetAutoSize(bOriginalAutoSize);
				RestoredButtonSlot->SetZOrder(OriginalZOrder);
			}
			return nullptr;
		}
		ButtonBoxSlot->SetLayout(OriginalLayout);
		ButtonBoxSlot->SetPosition(OriginalPosition);
		ButtonBoxSlot->SetSize(OriginalSize);
		ButtonBoxSlot->SetAutoSize(bOriginalAutoSize);
		ButtonBoxSlot->SetZOrder(OriginalZOrder);
		ButtonBox->AddChild(VanillaButton);
		return ButtonBox;
	}

	bool SetTextProperty(UObject* Object, const FName PropertyName, const FText& Text)
	{
		FProperty* TextProperty = Object != nullptr ? Object->GetClass()->FindPropertyByName(PropertyName) : nullptr;
		if (TextProperty == nullptr)
		{
			return false;
		}
		FText* TextValue = TextProperty->ContainerPtrToValuePtr<FText>(Object);
		if (TextValue == nullptr)
		{
			return false;
		}
		*TextValue = Text;
		return true;
	}

	UButton* ResolveNativeTabButton(UWidget* TabWidget)
	{
		UUserWidget* StandardButtonWidget = Cast<UUserWidget>(TabWidget);
		if (StandardButtonWidget == nullptr || StandardButtonWidget->WidgetTree == nullptr)
		{
			return nullptr;
		}
		return Cast<UButton>(StandardButtonWidget->WidgetTree->FindWidget(TEXT("mButton")));
	}
}

UPathFinderRouteMapToggleWidget* UPathFinderRouteMapToggleWidget::AttachToMapContainer(UUserWidget* MapContainerWidget)
{
	if (MapContainerWidget == nullptr || MapContainerWidget->WidgetTree == nullptr)
	{
		return nullptr;
	}

	UHorizontalBox* ButtonBox = PathFinder::RouteMap::Toggle::ResolveOrCreateMenuButtonBox(MapContainerWidget);
	if (ButtonBox == nullptr)
	{
		return nullptr;
	}
	for (int32 ChildIndex = 0; ChildIndex < ButtonBox->GetChildrenCount(); ++ChildIndex)
	{
		if (UPathFinderRouteMapToggleWidget* ExistingToggle = Cast<UPathFinderRouteMapToggleWidget>(ButtonBox->GetChildAt(ChildIndex)))
		{
			ExistingToggle->Configure(ExistingToggle->RouteMenuWidget, MapContainerWidget);
			return ExistingToggle;
		}
	}

	UPathFinderRouteMapMenuWidget* RouteMenu = UPathFinderRouteMapMenuWidget::AttachToMapContainer(MapContainerWidget);
	if (RouteMenu == nullptr)
	{
		return nullptr;
	}

	UPathFinderRouteMapToggleWidget* NewToggle = CreateWidget<UPathFinderRouteMapToggleWidget>(
		MapContainerWidget->GetOwningPlayer(), UPathFinderRouteMapToggleWidget::StaticClass(), TEXT("PathFinderRouteMapTab"));
	if (NewToggle == nullptr)
	{
		return nullptr;
	}
	NewToggle->TakeWidget();
	NewToggle->Configure(RouteMenu, MapContainerWidget);
	UHorizontalBoxSlot* ToggleSlot = Cast<UHorizontalBoxSlot>(ButtonBox->AddChild(NewToggle));
	if (ToggleSlot == nullptr)
	{
		NewToggle->RemoveFromParent();
		return nullptr;
	}
	ToggleSlot->SetPadding(FMargin(10.0f, 0.0f, 0.0f, 0.0f));
	return NewToggle;
}

void UPathFinderRouteMapToggleWidget::Configure(UWidget* MenuWidget, UUserWidget* MapContainerWidget)
{
	RouteMenuWidget = MenuWidget;
	MapContainer = MapContainerWidget;
	for (UButton* OtherTabButton : OtherTabButtons)
	{
		if (OtherTabButton != nullptr)
		{
			OtherTabButton->OnClicked.RemoveDynamic(this, &UPathFinderRouteMapToggleWidget::HandleOtherTabClicked);
		}
	}
	OtherTabButtons.Reset();
	VanillaTabButton = nullptr;
	VanillaMenuWidget = nullptr;
	CartographTabButton = nullptr;
	CartographMenuWidget = nullptr;
	if (MapContainerWidget != nullptr && MapContainerWidget->WidgetTree != nullptr)
	{
		UWidgetTree* MapWidgetTree = MapContainerWidget->WidgetTree;
		VanillaTabButton = PathFinder::RouteMap::Toggle::ResolveNativeTabButton(MapWidgetTree->FindWidget(TEXT("ShowHideButton")));
		VanillaMenuWidget = MapWidgetTree->FindWidget(TEXT("BPW_MapMenu"));
		CartographTabButton = PathFinder::RouteMap::Toggle::ResolveNativeTabButton(MapWidgetTree->FindWidget(TEXT("CartographMenuShowHideButton")));
		CartographMenuWidget = MapWidgetTree->FindWidget(TEXT("CartographMenu"));
		if (VanillaTabButton != nullptr)
		{
			OtherTabButtons.Add(VanillaTabButton);
		}
		if (CartographTabButton != nullptr)
		{
			OtherTabButtons.Add(CartographTabButton);
		}
	}
	BindOtherTabButtons();
	RefreshLabel();
}

TSharedRef<SWidget> UPathFinderRouteMapToggleWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		USizeBox* RootSizeBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PathFinderRouteToggleSize"));
	UClass* StandardButtonClass = LoadClass<UUserWidget>(nullptr, PathFinder::RouteMap::Toggle::ToggleStandardButtonClassPath);
		UUserWidget* StandardButton = StandardButtonClass != nullptr
			? WidgetTree->ConstructWidget<UUserWidget>(StandardButtonClass, TEXT("PathFinderRouteStandardButton"))
			: nullptr;
		if (StandardButton != nullptr)
		{
			PathFinder::RouteMap::Toggle::SetTextProperty(StandardButton, TEXT("mText"), NSLOCTEXT("PathFinder", "RouteMapTab", "Path Finder"));
			RootSizeBox->AddChild(StandardButton);
			ToggleButton = Cast<UButton>(StandardButton->WidgetTree != nullptr ? StandardButton->WidgetTree->FindWidget(TEXT("mButton")) : nullptr);
		}
		WidgetTree->RootWidget = RootSizeBox;
	}
	return Super::RebuildWidget();
}

void UPathFinderRouteMapToggleWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (ToggleButton != nullptr && !ToggleButton->OnClicked.IsAlreadyBound(this, &UPathFinderRouteMapToggleWidget::HandleClicked))
	{
		ToggleButton->OnClicked.AddDynamic(this, &UPathFinderRouteMapToggleWidget::HandleClicked);
	}
	BindOtherTabButtons();
	RefreshLabel();
}

void UPathFinderRouteMapToggleWidget::NativeDestruct()
{
	for (UButton* OtherTabButton : OtherTabButtons)
	{
		if (OtherTabButton != nullptr)
		{
			OtherTabButton->OnClicked.RemoveDynamic(this, &UPathFinderRouteMapToggleWidget::HandleOtherTabClicked);
		}
	}
	Super::NativeDestruct();
}

void UPathFinderRouteMapToggleWidget::HandleClicked()
{
	if (RouteMenuWidget == nullptr)
	{
		return;
	}
	const bool bOpening = RouteMenuWidget->GetVisibility() == ESlateVisibility::Collapsed;
	if (bOpening)
	{
		Configure(RouteMenuWidget, MapContainer.Get());
		CloseOtherOpenMenus();
	}
	RouteMenuWidget->SetVisibility(bOpening ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	RefreshLabel();
}

void UPathFinderRouteMapToggleWidget::HandleOtherTabClicked()
{
	if (RouteMenuWidget != nullptr
		&& RouteMenuWidget->GetVisibility() != ESlateVisibility::Collapsed
		&& ToggleButton != nullptr)
	{
		ToggleButton->OnClicked.Broadcast();
	}
}

void UPathFinderRouteMapToggleWidget::BindOtherTabButtons()
{
	for (UButton* OtherTabButton : OtherTabButtons)
	{
		if (OtherTabButton != nullptr && !OtherTabButton->OnClicked.IsAlreadyBound(this, &UPathFinderRouteMapToggleWidget::HandleOtherTabClicked))
		{
			OtherTabButton->OnClicked.AddDynamic(this, &UPathFinderRouteMapToggleWidget::HandleOtherTabClicked);
		}
	}
}

void UPathFinderRouteMapToggleWidget::CloseOtherOpenMenus()
{
	if (VanillaMenuWidget != nullptr
		&& VanillaMenuWidget->GetVisibility() != ESlateVisibility::Collapsed
		&& VanillaTabButton != nullptr)
	{
		VanillaTabButton->OnClicked.Broadcast();
	}
	if (CartographMenuWidget != nullptr
		&& CartographMenuWidget->GetVisibility() != ESlateVisibility::Collapsed
		&& CartographTabButton != nullptr)
	{
		CartographTabButton->OnClicked.Broadcast();
	}
}

void UPathFinderRouteMapToggleWidget::RefreshLabel()
{
	SetToolTipText(RouteMenuWidget != nullptr && RouteMenuWidget->GetVisibility() != ESlateVisibility::Collapsed
		? NSLOCTEXT("PathFinder", "HideRouteMenuTooltip", "Hide Path Finder menu")
		: NSLOCTEXT("PathFinder", "ShowRouteMenuTooltip", "Show Path Finder menu"));
}
