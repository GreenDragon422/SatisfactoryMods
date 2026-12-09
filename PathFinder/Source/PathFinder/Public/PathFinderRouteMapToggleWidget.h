#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "PathFinderRouteMapToggleWidget.generated.h"

class UButton;
class UWidget;

UCLASS()
class PATHFINDER_API UPathFinderRouteMapToggleWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	static UPathFinderRouteMapToggleWidget* AttachToMapContainer(UUserWidget* MapContainerWidget);
	void Configure(UWidget* MenuWidget, UUserWidget* MapContainerWidget);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:
	UFUNCTION()
	void HandleClicked();

	UFUNCTION()
	void HandleOtherTabClicked();

	void BindOtherTabButtons();
	void CloseOtherOpenMenus();
	void RefreshLabel();

	UPROPERTY(Transient)
	TObjectPtr<UButton> ToggleButton;

	UPROPERTY(Transient)
	TObjectPtr<UWidget> RouteMenuWidget;

	TWeakObjectPtr<UUserWidget> MapContainer;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UButton>> OtherTabButtons;

	UPROPERTY(Transient)
	TObjectPtr<UButton> VanillaTabButton;

	UPROPERTY(Transient)
	TObjectPtr<UWidget> VanillaMenuWidget;

	UPROPERTY(Transient)
	TObjectPtr<UButton> CartographTabButton;

	UPROPERTY(Transient)
	TObjectPtr<UWidget> CartographMenuWidget;
};
