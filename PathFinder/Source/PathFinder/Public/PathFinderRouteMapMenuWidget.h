#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "PathFinderRouteMapMenuWidget.generated.h"

class UButton;
class UTextBlock;

UCLASS()
class PATHFINDER_API UPathFinderRouteMapMenuWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	static UPathFinderRouteMapMenuWidget* AttachToMapContainer(UUserWidget* MapContainerWidget);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:
	UFUNCTION()
	void HandleRouteToggleClicked();

	UFUNCTION()
	void HandleRouteVisibilityChanged(bool bVisible);

	void RefreshRouteToggle();

	UPROPERTY(Transient)
	TObjectPtr<UButton> RouteToggleButton;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> RouteToggleStatus;

};
