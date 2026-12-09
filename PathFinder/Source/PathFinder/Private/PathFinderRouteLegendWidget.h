#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "PathFinderRouteLegendWidget.generated.h"

UCLASS()
class UPathFinderRouteLegendWidget : public UUserWidget
{
	GENERATED_BODY()

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
};
