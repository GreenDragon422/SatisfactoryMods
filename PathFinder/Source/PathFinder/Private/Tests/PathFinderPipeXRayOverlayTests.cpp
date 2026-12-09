#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "PathFinderPipeXRayOverlay.h"
#include "PathFinderPipeXRayComponent.h"
#include "PathFinderControlTool.h"
#include "Buildables/FGBuildablePipeline.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderPipeXRaySceneCanvasTest, "PathFinder.PipeXRay.SceneCanvas",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderPipeXRaySceneCanvasTest::RunTest(const FString& Parameters)
{
	using PathFinder::PipeXRay::ResolveSceneCanvas;
	TestNull(TEXT("Missing HUD has no scene canvas"), ResolveSceneCanvas(nullptr, nullptr));
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Transient test world"), World)) return false;
	AHUD* HUD = World->SpawnActor<AHUD>();
	if (!TestNotNull(TEXT("Test HUD"), HUD)) { World->DestroyWorld(false); return false; }
	UCanvas* Scene = NewObject<UCanvas>(World);
	UCanvas* Foreground = NewObject<UCanvas>(World);
	HUD->SetCanvas(Scene, Foreground);
	TestTrue(TEXT("Uses scene canvas instead of foreground"), ResolveSceneCanvas(HUD, Foreground) == Scene);
	HUD->SetCanvas(nullptr, Foreground);
	TestNull(TEXT("Missing scene canvas does not fall back"), ResolveSceneCanvas(HUD, Foreground));
	HUD->SetCanvas(Foreground, Foreground);
	TestNull(TEXT("Aliased foreground canvas is rejected"), ResolveSceneCanvas(HUD, Foreground));
	HUD->SetCanvas(nullptr, nullptr);
	TestNull(TEXT("Cleared HUD has no scene canvas"), ResolveSceneCanvas(HUD, nullptr));
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderPipeXRayControllerLifetimeTest, "PathFinder.PipeXRay.ControllerLifetime",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderPipeXRayControllerLifetimeTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Transient test world"), World)) return false;
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	APlayerController* Controller = World->SpawnActor<APlayerController>(APlayerController::StaticClass(), FTransform::Identity, SpawnParameters);
	AFGBuildablePipeline* Pipe = World->SpawnActor<AFGBuildablePipeline>(AFGBuildablePipeline::StaticClass(), FTransform::Identity, SpawnParameters);
	APathFinderControlTool* FirstTool = World->SpawnActor<APathFinderControlTool>(APathFinderControlTool::StaticClass(), FTransform::Identity, SpawnParameters);
	APathFinderControlTool* ReplacementTool = World->SpawnActor<APathFinderControlTool>(APathFinderControlTool::StaticClass(), FTransform::Identity, SpawnParameters);
	if (!TestNotNull(TEXT("Controller"), Controller) || !TestNotNull(TEXT("Pipeline"), Pipe)
		|| !TestNotNull(TEXT("First tool"), FirstTool) || !TestNotNull(TEXT("Replacement tool"), ReplacementTool))
	{
		World->DestroyWorld(false);
		return false;
	}
	UPathFinderPipeXRayComponent* Scan = UPathFinderPipeXRayComponent::GetOrCreate(Controller);
	if (!TestNotNull(TEXT("Controller scan component"), Scan)) { World->DestroyWorld(false); return false; }
	Scan->SetDisplayTool(FirstTool);
	TestTrue(TEXT("Selecting a pipe starts the scan"), Scan->SelectPipe(Pipe, Controller));
	TestTrue(TEXT("Active scan ticks"), Scan->IsComponentTickEnabled());
	TestFalse(TEXT("Scan starts with flow detail off"), Scan->IsDetailed());
	TestTrue(TEXT("Selecting the pipe toggles flow detail"), Scan->SelectPipe(Pipe, Controller));
	TestTrue(TEXT("Flow detail is enabled"), Scan->IsDetailed());

	Scan->ClearDisplayTool(FirstTool);
	TestTrue(TEXT("Old tool can be destroyed"), FirstTool->Destroy());
	UPathFinderPipeXRayComponent* ReusedScan = UPathFinderPipeXRayComponent::GetOrCreate(Controller);
	TestTrue(TEXT("The controller reuses the scan after tool removal"), ReusedScan == Scan);
	Scan->SetDisplayTool(ReplacementTool);
	Scan->ClearDisplayTool(FirstTool);
	TestTrue(TEXT("Scan still ticks after replacement"), Scan->IsComponentTickEnabled());
	TestTrue(TEXT("Flow detail survives replacement"), Scan->IsDetailed());
	TestTrue(TEXT("Replacement can toggle flow detail"), ReusedScan->SelectPipe(Pipe, Controller));
	TestFalse(TEXT("Flow detail is disabled"), ReusedScan->IsDetailed());
	TestTrue(TEXT("Replacement can enable flow detail again"), ReusedScan->SelectPipe(Pipe, Controller));
	TestTrue(TEXT("Flow detail is enabled again"), ReusedScan->IsDetailed());

	ReusedScan->ClearSelection();
	TestFalse(TEXT("Clearing stops scan ticking"), Scan->IsComponentTickEnabled());
	TestFalse(TEXT("Clearing resets flow detail"), Scan->IsDetailed());
	TestTrue(TEXT("Clearing retains the controller component"), UPathFinderPipeXRayComponent::GetOrCreate(Controller) == Scan);
	World->DestroyWorld(false);
	return true;
}
#endif
