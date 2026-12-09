#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "GeographIconPicker.generated.h"

class UOverlay;
class UTexture2D;

UCLASS()
class UGeographIconPickerHost : public UUserWidget
{
    GENERATED_BODY()

public:
    bool Open(UUserWidget* Owner, UUserWidget* Container, int32 Current, TFunction<void(int32)> OnChosen);

private:
    UFUNCTION() void ImageSelected(UObject* Object, int32 ImageID);
    UFUNCTION() void Cancelled();
    void Close();

    UPROPERTY() TObjectPtr<UUserWidget> Browser;
    TWeakObjectPtr<UUserWidget> OwnerWidget;
    TWeakObjectPtr<UUserWidget> MapContainer;
    TWeakObjectPtr<UOverlay> PopupOverlay;
    TFunction<void(int32)> Chosen;
};

bool GeographOpenIconPicker(UUserWidget* Owner, UUserWidget* Container, int32 Current, TFunction<void(int32)> OnChosen);
UTexture2D* GeographResolveIcon(const UObject* Context, int32 IconID);
