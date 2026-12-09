#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Async/Future.h"
#include "GeographTerrain.generated.h"

class UTexture2D;

UCLASS()
class GEOGRAPH_API UGeographTerrain : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    static UGeographTerrain* Get(const UObject* Context);
    bool Sample(FVector2D Position, float& Height, float& Slope01, bool* bBudgetPending = nullptr);
    void PrepareHeatmap();
    UTexture2D* GetSlopeTexture() const { return SlopeTexture; }
    UTexture2D* GetThresholdTexture() const { return ThresholdTexture; }
    struct FFogDiagnostic
    {
        int32 Format = -1, Stride = 0, Bytes = 0, Checked = 0, RedPassOldMinFail = 0;
        int32 RejectedX = -1, RejectedY = -1, Channels[4] = { -1, -1, -1, -1 }, Red = -1, Threshold = -1;
        const TCHAR* Reason = TEXT("none");
    };
    bool IsRevealed(FVector2D Min, FVector2D Max, FFogDiagnostic* Diagnostic = nullptr);
    bool CaptureFog(FVector2D Min, FVector2D Max, TArray<uint8>& Snapshot);
    uint64 GetHeightRevision() const { return HeightRevision; }

private:
    struct FHeightEntry
    {
        float Height = 0;
        double RetryAfter = 0;
        bool bValid = false;
    };
    bool HeightAt(FIntPoint Grid, float& Height, bool* bBudgetPending);
    bool LoadBakedHeights();
    uint8 FogThreshold(int32 X, int32 Y);
    bool BakedHeightAt(FVector2D Position, float& Height) const;
    TMap<FIntPoint, FHeightEntry> Heights;
    TArray<uint16> BakedHeights;
    TArray<uint8> FogThresholds;
    TArray<uint8> FogThresholdValid;
    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> SlopeTexture;
    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> ThresholdTexture;
    TFuture<TArray<uint8>> HeatFuture;
    bool bTriedHeatmap = false;
    bool bLoggedMissingHeatSource = false;
    int32 BakedSize = 0;
    float LowestHeight = 0;
    float HighestHeight = 0;
    bool bTriedBakedHeights = false;
    uint64 BudgetFrame = MAX_uint64;
    int32 TracesThisFrame = 0;
    uint64 HeightRevision = 0;
};
