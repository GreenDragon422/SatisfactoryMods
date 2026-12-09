#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GeographSurfaceEvents.generated.h"

class AFGBuildable;
class AFGBuildableSubsystem;

UCLASS()
class UGeographSurfaceEvents : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    virtual void Deinitialize() override;
    void BindBuildables(AFGBuildableSubsystem* Buildables);

private:
    UFUNCTION()
    void OnBuildableChanged(AFGBuildable* Buildable);

    TWeakObjectPtr<AFGBuildableSubsystem> BoundBuildables;
};

namespace Geograph::SurfaceEvents
{
    void Startup();
    void Shutdown();
}
