#pragma once

#include "Components/ActorComponent.h"
#include "PathFinderPipeXRayComponent.generated.h"

class AFGBuildablePipeline;
class APlayerController;
class APathFinderControlTool;
struct FPathFinderPipeXRayRuntime;

UCLASS()
class UPathFinderPipeXRayComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UPathFinderPipeXRayComponent();
	virtual ~UPathFinderPipeXRayComponent() override;
	static UPathFinderPipeXRayComponent* Find(APlayerController* Controller);
	static UPathFinderPipeXRayComponent* GetOrCreate(APlayerController* Controller);
	void SetDisplayTool(APathFinderControlTool* Tool);
	void ClearDisplayTool(APathFinderControlTool* Tool);
	bool SelectPipe(AFGBuildablePipeline* Pipe, APlayerController* Controller);
	bool IsDetailed() const;
	void ClearSelection();
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
private:
	bool ApplyPipeSelection(AFGBuildablePipeline* Pipe, APlayerController* Controller);
	void RepaintDisplay();
	TWeakObjectPtr<APathFinderControlTool> DisplayTool;
	FPathFinderPipeXRayRuntime* Runtime = nullptr;
};
