#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "PathFinderRouteMaintenanceStatusWidget.generated.h"

class UTextBlock;

UCLASS()
class PATHFINDER_API UPathFinderRouteMaintenanceStatusWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetStatusText(const FText& Text, bool bSucceeded);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> StatusText;
};
