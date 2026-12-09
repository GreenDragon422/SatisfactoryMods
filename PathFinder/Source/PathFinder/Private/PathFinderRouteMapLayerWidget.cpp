#include "PathFinderRouteMapLayerWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Engine/CanvasRenderTarget2D.h"
#include "PathFinderRouteMapSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogPathFinderRouteMapLayer, Log, All);

UPathFinderRouteMapLayerWidget* UPathFinderRouteMapLayerWidget::AttachToMapWidget(UUserWidget* MapWidget)
{
	if (MapWidget == nullptr || MapWidget->WidgetTree == nullptr)
	{
		return nullptr;
	}

	UWidget* VanillaMapImage = MapWidget->WidgetTree->FindWidget(TEXT("mMap"));
	int32 VanillaMapImageIndex = INDEX_NONE;
	UOverlay* MapOverlay = VanillaMapImage != nullptr
		? Cast<UOverlay>(UWidgetTree::FindWidgetParent(VanillaMapImage, VanillaMapImageIndex))
		: nullptr;
	if (MapOverlay == nullptr)
	{
		UE_LOG(LogPathFinderRouteMapLayer, Error,
			TEXT("Route-map layer attachment failed: mapWidget=%s vanillaMapImage=%s parent=%s"),
			*MapWidget->GetName(),
			*GetNameSafe(VanillaMapImage),
			VanillaMapImage != nullptr ? *GetNameSafe(VanillaMapImage->GetParent()) : TEXT("None"));
		return nullptr;
	}

	for (UWidget* ExistingChild : MapOverlay->GetAllChildren())
	{
		UPathFinderRouteMapLayerWidget* ExistingLayer = Cast<UPathFinderRouteMapLayerWidget>(ExistingChild);
		if (ExistingLayer != nullptr)
		{
			return ExistingLayer;
		}
	}

	UPathFinderRouteMapLayerWidget* NewLayer = CreateWidget<UPathFinderRouteMapLayerWidget>(
		MapWidget,
		UPathFinderRouteMapLayerWidget::StaticClass(),
		TEXT("PathFinderRouteMapLayer"));
	if (NewLayer == nullptr)
	{
		UE_LOG(LogPathFinderRouteMapLayer, Error,
			TEXT("Route-map layer attachment failed: could not create the PathFinder layer"));
		return nullptr;
	}

	UOverlaySlot* LayerSlot = MapOverlay->AddChildToOverlay(NewLayer);
	if (LayerSlot == nullptr)
	{
		NewLayer->RemoveFromParent();
		UE_LOG(LogPathFinderRouteMapLayer, Error,
			TEXT("Route-map layer attachment failed: the live map overlay rejected the PathFinder layer"));
		return nullptr;
	}

	LayerSlot->SetPadding(FMargin(0.0f));
	LayerSlot->SetHorizontalAlignment(HAlign_Fill);
	LayerSlot->SetVerticalAlignment(VAlign_Fill);

	UE_LOG(LogPathFinderRouteMapLayer, Log,
		TEXT("Route-map layer attached to live map widget: layer=%s mapWidget=%s overlay=%s"),
		*NewLayer->GetName(),
		*MapWidget->GetName(),
		*MapOverlay->GetName());
	return NewLayer;
}

TSharedRef<SWidget> UPathFinderRouteMapLayerWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		RouteImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("PathFinderRouteMapImage"));
		RouteImage->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = RouteImage;
	}
	return Super::RebuildWidget();
}

void UPathFinderRouteMapLayerWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);

	UPathFinderRouteMapSubsystem* Subsystem = GetGameInstance() != nullptr
		? GetGameInstance()->GetSubsystem<UPathFinderRouteMapSubsystem>()
		: nullptr;
	if (Subsystem != nullptr && !Subsystem->OnVisibilityChanged.IsAlreadyBound(this, &UPathFinderRouteMapLayerWidget::HandleVisibilityChanged))
	{
		Subsystem->OnVisibilityChanged.AddDynamic(this, &UPathFinderRouteMapLayerWidget::HandleVisibilityChanged);
	}
	if (Subsystem != nullptr && !Subsystem->OnAvailabilityChanged.IsAlreadyBound(this, &UPathFinderRouteMapLayerWidget::HandleAvailabilityChanged))
	{
		Subsystem->OnAvailabilityChanged.AddDynamic(this, &UPathFinderRouteMapLayerWidget::HandleAvailabilityChanged);
	}
	RefreshLayer();
}

void UPathFinderRouteMapLayerWidget::NativeDestruct()
{
	UPathFinderRouteMapSubsystem* Subsystem = GetGameInstance() != nullptr
		? GetGameInstance()->GetSubsystem<UPathFinderRouteMapSubsystem>()
		: nullptr;
	if (Subsystem != nullptr)
	{
		Subsystem->OnVisibilityChanged.RemoveDynamic(this, &UPathFinderRouteMapLayerWidget::HandleVisibilityChanged);
		Subsystem->OnAvailabilityChanged.RemoveDynamic(this, &UPathFinderRouteMapLayerWidget::HandleAvailabilityChanged);
	}
	Super::NativeDestruct();
}

void UPathFinderRouteMapLayerWidget::HandleVisibilityChanged(bool bVisible)
{
	(void)bVisible;
	RefreshLayer();
}

void UPathFinderRouteMapLayerWidget::HandleAvailabilityChanged(bool bAvailable)
{
	(void)bAvailable;
	RefreshLayer();
}

void UPathFinderRouteMapLayerWidget::RefreshLayer()
{
	UPathFinderRouteMapSubsystem* Subsystem = GetGameInstance() != nullptr
		? GetGameInstance()->GetSubsystem<UPathFinderRouteMapSubsystem>()
		: nullptr;
	const bool bRouteLayerEnabled = Subsystem != nullptr && Subsystem->IsRouteLayerVisible();
	UCanvasRenderTarget2D* RenderTarget = bRouteLayerEnabled ? Subsystem->AcquireRenderTarget() : nullptr;
	const bool bVisible = bRouteLayerEnabled && Subsystem->IsRenderTargetAvailable();
	SetVisibility(bVisible ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (!bVisible || RouteImage == nullptr)
	{
		return;
	}

	if (RenderTarget != nullptr)
	{
		FSlateBrush RouteBrush;
		RouteBrush.SetResourceObject(RenderTarget);
		RouteBrush.DrawAs = ESlateBrushDrawType::Image;
		RouteBrush.ImageSize = FVector2D(RenderTarget->SizeX, RenderTarget->SizeY);
		RouteImage->SetBrush(RouteBrush);
	}
}
