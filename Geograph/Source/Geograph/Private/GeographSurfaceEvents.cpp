#include "GeographSurfaceEvents.h"

#include "Buildables/FGBuildable.h"
#include "Engine/LevelBounds.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FGBuildableSubsystem.h"
#include "FGLightweightBuildableSubsystem.h"
#include "GeographWorld.h"
#include "Patching/NativeHookManager.h"
#include "UObject/UnrealType.h"

namespace Geograph::SurfaceEvents
{
    static FDelegateHandle LevelAddedHandle;
    static FDelegateHandle LevelRemovedHandle;
#if !WITH_EDITOR
    static FDelegateHandle BuildableBeginPlayHandle;
    static FDelegateHandle LightweightAddedHandle;
    static FDelegateHandle LightweightRemovedHandle;
#endif
    static bool bActive = false;

    static bool HasUsableBounds(const FBox& Bounds)
    {
        return Bounds.IsValid && !Bounds.Min.ContainsNaN() && !Bounds.Max.ContainsNaN() &&
            Bounds.Min.X <= Bounds.Max.X && Bounds.Min.Y <= Bounds.Max.Y && Bounds.Min.Z <= Bounds.Max.Z &&
            !Bounds.GetSize().IsNearlyZero();
    }

    static FBox BuildableBounds(const FBox& LocalBounds, TSubclassOf<AFGBuildable> BuildableClass, const FTransform& Transform)
    {
        if (Transform.ContainsNaN()) return FBox(ForceInit);
        if (HasUsableBounds(LocalBounds))
        {
            const FBox WorldBounds = LocalBounds.TransformBy(Transform);
            if (HasUsableBounds(WorldBounds)) return WorldBounds;
        }
        if (const AFGBuildable* Default = BuildableClass ? BuildableClass->GetDefaultObject<AFGBuildable>() : nullptr)
        {
            const FBox Clearance = Default->GetCombinedClearanceBox();
            if (HasUsableBounds(Clearance))
            {
                const FBox WorldBounds = Clearance.TransformBy(Transform);
                if (HasUsableBounds(WorldBounds)) return WorldBounds;
            }
        }
        // One foundation plus the 500 cm border sample spacing around the origin.
        const FVector Margin(1300.0);
        return FBox(Transform.GetLocation() - Margin, Transform.GetLocation() + Margin);
    }

    static void Invalidate(UWorld* World, const FBox& Bounds)
    {
        if (!bActive || !IsValid(World) || World->bIsTearingDown || !HasUsableBounds(Bounds)) return;
        for (TActorIterator<AGeographWorld> It(World); It; ++It)
            if (IsValid(*It)) It->InvalidateSurface(Bounds);
    }

    static void LevelChanged(ULevel* Level, UWorld* World)
    {
        if (Level) Invalidate(World, ALevelBounds::CalculateLevelBounds(Level));
    }

    static void LightweightChanged(AFGLightweightBuildableSubsystem* Self, TSubclassOf<AFGBuildable> BuildableClass, const FRuntimeBuildableInstanceData& Data)
    {
        if (Self) Invalidate(Self->GetWorld(), BuildableBounds(Data.BoundingBox, BuildableClass, Data.Transform));
    }

    void Startup()
    {
        bActive = true;
        LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddStatic(&LevelChanged);
        LevelRemovedHandle = FWorldDelegates::PreLevelRemovedFromWorld.AddStatic(&LevelChanged);
#if !WITH_EDITOR
        BuildableBeginPlayHandle = SUBSCRIBE_METHOD_VIRTUAL_AFTER(AFGBuildableSubsystem::BeginPlay, GetMutableDefault<AFGBuildableSubsystem>(), [](AFGBuildableSubsystem* Self)
        {
            if (bActive && Self && Self->GetWorld())
                if (UGeographSurfaceEvents* Events = Self->GetWorld()->GetSubsystem<UGeographSurfaceEvents>()) Events->BindBuildables(Self);
        });
        LightweightAddedHandle = SUBSCRIBE_UOBJECT_METHOD_AFTER(AFGLightweightBuildableSubsystem, AddFromBuildableInstanceData,
            [](int32 ReturnValue, AFGLightweightBuildableSubsystem* Self, TSubclassOf<AFGBuildable> BuildableClass, FRuntimeBuildableInstanceData& Data,
                bool bFromSaveData, int32 SaveDataIndex, uint16 ConstructId, AActor* Instigator, int32 BlueprintBuildEffectIndex)
            {
                if (ReturnValue != INDEX_NONE) LightweightChanged(Self, BuildableClass, Data);
            });
        LightweightRemovedHandle = SUBSCRIBE_UOBJECT_METHOD(AFGLightweightBuildableSubsystem, InvalidateRuntimeInstanceDataForIndex,
            [](auto& Scope, AFGLightweightBuildableSubsystem* Self, TSubclassOf<AFGBuildable> BuildableClass, int32 Index)
            {
                if (bActive && Self)
                    if (const FRuntimeBuildableInstanceData* Data = Self->GetRuntimeDataForBuildableClassAndIndex(BuildableClass, Index)) LightweightChanged(Self, BuildableClass, *Data);
            });
#endif
    }

    void Shutdown()
    {
        bActive = false;
        FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
        FWorldDelegates::PreLevelRemovedFromWorld.Remove(LevelRemovedHandle);
#if !WITH_EDITOR
        UNSUBSCRIBE_METHOD(AFGBuildableSubsystem::BeginPlay, BuildableBeginPlayHandle);
        UNSUBSCRIBE_UOBJECT_METHOD(AFGLightweightBuildableSubsystem, AddFromBuildableInstanceData, LightweightAddedHandle);
        UNSUBSCRIBE_UOBJECT_METHOD(AFGLightweightBuildableSubsystem, InvalidateRuntimeInstanceDataForIndex, LightweightRemovedHandle);
#endif
    }
}

void UGeographSurfaceEvents::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
    if (AFGBuildableSubsystem* Buildables = AFGBuildableSubsystem::Get(&InWorld)) BindBuildables(Buildables);
}

void UGeographSurfaceEvents::BindBuildables(AFGBuildableSubsystem* Buildables)
{
    if (!IsValid(Buildables) || BoundBuildables.Get() == Buildables) return;
    if (BoundBuildables.IsValid()) return;
    UFunction* Handler = FindFunction(FName(TEXT("OnBuildableChanged")));
    if (!Handler) return;
    const auto Bind = [this, Buildables, Handler](const TCHAR* PropertyName)
    {
        if (const FMulticastDelegateProperty* Property = FindFProperty<FMulticastDelegateProperty>(AFGBuildableSubsystem::StaticClass(), PropertyName))
        {
            if (!Property->SignatureFunction || !Property->SignatureFunction->IsSignatureCompatibleWith(Handler)) return;
            FScriptDelegate Delegate;
            Delegate.BindUFunction(this, TEXT("OnBuildableChanged"));
            Property->AddDelegate(MoveTemp(Delegate), Buildables);
        }
    };
    Bind(TEXT("mBuildableAddedDelegate"));
    Bind(TEXT("mBuildableRemovedDelegate"));
    BoundBuildables = Buildables;
}

void UGeographSurfaceEvents::Deinitialize()
{
    if (AFGBuildableSubsystem* Buildables = BoundBuildables.Get())
    {
        const auto Unbind = [this, Buildables](const TCHAR* PropertyName)
        {
            if (const FMulticastDelegateProperty* Property = FindFProperty<FMulticastDelegateProperty>(AFGBuildableSubsystem::StaticClass(), PropertyName))
            {
                FScriptDelegate Delegate;
                Delegate.BindUFunction(this, TEXT("OnBuildableChanged"));
                Property->RemoveDelegate(Delegate, Buildables);
            }
        };
        Unbind(TEXT("mBuildableAddedDelegate"));
        Unbind(TEXT("mBuildableRemovedDelegate"));
    }
    BoundBuildables.Reset();
    Super::Deinitialize();
}

void UGeographSurfaceEvents::OnBuildableChanged(AFGBuildable* Buildable)
{
    if (IsValid(Buildable) && Buildable->GetWorld() == GetWorld())
    {
        const FBox Bounds = Buildable->GetComponentsBoundingBox(true);
        Geograph::SurfaceEvents::Invalidate(GetWorld(), Geograph::SurfaceEvents::HasUsableBounds(Bounds) ? Bounds :
            Geograph::SurfaceEvents::BuildableBounds(FBox(ForceInit), Buildable->GetClass(), Buildable->GetActorTransform()));
    }
}
