#include "GeographModule.h"
#include "GeographLog.h"
#include "Shared/SatisfactoryMapLayerOrder.h"
#include "GeographMapLayoutApplied.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Engine/Engine.h"
#include "FGPlayerController.h"
#include "GeographAreas.h"
#include "GeographPanel.h"
#include "GeographMap.h"
#include "GeographSurfaceEvents.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "Patching/NativeHookManager.h"
#include "Patching/WidgetBlueprintHookManager.h"
#include "UI/FGMapWidget.h"

void GeographInstallMap(UUserWidget* Map);
void GeographInstallWorld(APlayerController* Controller);

DEFINE_LOG_CATEGORY(LogGeograph);

namespace Geograph::Module
{
    IConsoleObject* LoggingCommand = nullptr;

    void SetLogging(const TArray<FString>& Args, FOutputDevice& Output)
    {
        if (Args.Num() != 1 || (!Args[0].Equals(TEXT("on"), ESearchCase::IgnoreCase)
            && !Args[0].Equals(TEXT("off"), ESearchCase::IgnoreCase)
            && !Args[0].Equals(TEXT("status"), ESearchCase::IgnoreCase)))
        {
            Output.Logf(TEXT("Usage: Geograph.Logging <on|off|status>"));
            return;
        }

        if (Args[0].Equals(TEXT("on"), ESearchCase::IgnoreCase))
        {
            LogGeograph.SetVerbosity(ELogVerbosity::Log);
        }
        else if (Args[0].Equals(TEXT("off"), ESearchCase::IgnoreCase))
        {
            LogGeograph.SetVerbosity(ELogVerbosity::Warning);
        }

        Output.Logf(TEXT("GeoGraph diagnostic logging is %s."),
            LogGeograph.GetVerbosity() >= ELogVerbosity::Display ? TEXT("on") : TEXT("off"));
    }

    void OnControllerBegunPlay(AFGPlayerController* Controller)
    {
        UE_LOG(LogGeograph, Display, TEXT("Controller.BeginPlay valid=%d local=%d"), IsValid(Controller), IsValid(Controller) && Controller->IsLocalController());
        if (Controller && Controller->IsLocalController()) GeographInstallWorld(Controller);
    }
}

UGeographGameInstanceModule::UGeographGameInstanceModule()
{
    bRootModule = true;
    RemoteCallObjects.Add(UGeographRemoteCallObject::StaticClass());
}

void UGeographGameInstanceModule::DispatchLifecycleEvent(ELifecyclePhase Phase)
{
    Super::DispatchLifecycleEvent(Phase);
    if (Phase != ELifecyclePhase::INITIALIZATION || IsRunningDedicatedServer() || PanelHook) return;
    UWidgetBlueprintHookManager* Hooks = GEngine ? GEngine->GetEngineSubsystem<UWidgetBlueprintHookManager>() : nullptr;
    if (!Hooks) { UE_LOG(LogGeograph, Warning, TEXT("Hooks.Register failed: widget hook manager unavailable")); return; }
    HeatHook = NewObject<UWidgetBlueprintHookData>(this);
    HeatHook->WidgetClass = TSoftClassPtr<UUserWidget>(FSoftObjectPath(TEXT("/Game/FactoryGame/Interface/UI/Minimap/Widget_Map.Widget_Map_C")));
    HeatHook->NewWidgetClass = UGeographHeatLayer::StaticClass();
    HeatHook->NewWidgetName = TEXT("GeographHeatLayer");
    HeatHook->ParentWidgetType = EWidgetBlueprintHookParentType::Indirect_Child;
    HeatHook->ParentWidgetName = TEXT("mMap");
    HeatHook->SlotConfiguration = NewObject<UWidgetBlueprintHookSlot_Generic>(HeatHook);
    Hooks->RegisterWidgetBlueprintHook(HeatHook);
    PanelHook = NewObject<UWidgetBlueprintHookData>(this);
    PanelHook->WidgetClass = TSoftClassPtr<UUserWidget>(FSoftObjectPath(TEXT("/Game/FactoryGame/Interface/UI/Minimap/Widget_MapContainer.Widget_MapContainer_C")));
    PanelHook->NewWidgetClass = UGeographPanelHost::StaticClass();
    PanelHook->NewWidgetName = TEXT("GeographPanelHost");
    PanelHook->ParentWidgetType = EWidgetBlueprintHookParentType::Indirect_Child;
    PanelHook->ParentWidgetName = TEXT("mZoomSlider");
    UWidgetBlueprintHookSlot_Canvas* Slot = NewObject<UWidgetBlueprintHookSlot_Canvas>(PanelHook);
    Slot->LayoutData.Offsets = FMargin(16.f, 90.f, 0.f, 0.f);
    Slot->bAutoSize = true;
    Slot->ZOrder = 3;
    PanelHook->SlotConfiguration = Slot;
    Hooks->RegisterWidgetBlueprintHook(PanelHook);
    UE_LOG(LogGeograph, Display, TEXT("Hooks.Register heat=mMap panel=mZoomSlider"));
}

UGeographGameWorldModule::UGeographGameWorldModule()
{
    bRootModule = true;
    ModSubsystems.Add(AGeographAreas::StaticClass());
}

void FGeographModule::StartupModule()
{
    LogGeograph.SetVerbosity(ELogVerbosity::Warning);
    Geograph::Module::LoggingCommand = IConsoleManager::Get().RegisterConsoleCommand(
        TEXT("Geograph.Logging"),
        TEXT("Control GeoGraph diagnostic logging: Geograph.Logging <on|off|status>"),
        FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateStatic(&Geograph::Module::SetLogging),
        ECVF_Default);
    UE_LOG(LogGeograph, Display, TEXT("Module.Start build=%s %s editor=%d"), TEXT(__DATE__), TEXT(__TIME__), WITH_EDITOR);
    Geograph::SurfaceEvents::Startup();
#if !WITH_EDITOR
    if (GIsClient && !IsRunningDedicatedServer())
    {
        MapLayerOrderHandle = SatisfactoryMapLayout::Install(UGeographMapLayoutApplied::StaticClass(),
            [](UUserWidget* Container)
            {
                UGeographPanelHost* Host = Container->WidgetTree
                    ? Cast<UGeographPanelHost>(Container->WidgetTree->FindWidget(TEXT("GeographPanelHost"))) : nullptr;
                if (Host) Host->SetupMapMenu(Container);
            });
    }
    ControllerBegunPlayHandle = AFGPlayerController::PlayerControllerBegunPlay.AddStatic(&Geograph::Module::OnControllerBegunPlay);
    UE_LOG(LogGeograph, Display, TEXT("Hooks.Native controller=%d map=registered"), ControllerBegunPlayHandle.IsValid());
    SUBSCRIBE_METHOD_VIRTUAL_AFTER(UUserWidget::Initialize, GetMutableDefault<UFGMapWidget>(), [](const bool& bInitialized, UUserWidget* Self)
    {
        if (Cast<UFGMapWidget>(Self))
        {
            UE_LOG(LogGeograph, Display, TEXT("Map.Initialize success=%d"), bInitialized);
            if (bInitialized) GeographInstallMap(Self);
        }
    });
#endif
}

void FGeographModule::ShutdownModule()
{
    UE_LOG(LogGeograph, Display, TEXT("Module.Shutdown"));
    if (Geograph::Module::LoggingCommand)
    {
        IConsoleManager::Get().UnregisterConsoleObject(Geograph::Module::LoggingCommand);
        Geograph::Module::LoggingCommand = nullptr;
    }
    Geograph::SurfaceEvents::Shutdown();
#if !WITH_EDITOR
    if (MapLayerOrderHandle.IsValid())
    {
        SatisfactoryMapLayout::Uninstall(MapLayerOrderHandle);
        MapLayerOrderHandle.Reset();
    }
    AFGPlayerController::PlayerControllerBegunPlay.Remove(ControllerBegunPlayHandle);
#endif
}

IMPLEMENT_MODULE(FGeographModule, Geograph)
