#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "Module/GameInstanceModule.h"
#include "Module/GameWorldModule.h"
#include "GeographModule.generated.h"

class UWidgetBlueprintHookData;

UCLASS()
class GEOGRAPH_API UGeographGameInstanceModule : public UGameInstanceModule
{
    GENERATED_BODY()
public:
    UGeographGameInstanceModule();
    virtual void DispatchLifecycleEvent(ELifecyclePhase Phase) override;
private:
    UPROPERTY() TObjectPtr<UWidgetBlueprintHookData> PanelHook;
    UPROPERTY() TObjectPtr<UWidgetBlueprintHookData> HeatHook;
};

UCLASS()
class GEOGRAPH_API UGeographGameWorldModule : public UGameWorldModule
{
    GENERATED_BODY()
public:
    UGeographGameWorldModule();
};

class FGeographModule : public IModuleInterface
{
public:
    virtual void StartupModule() override;
    virtual void ShutdownModule() override;
private:
    FDelegateHandle MapLayerOrderHandle;
    FDelegateHandle ControllerBegunPlayHandle;
};
