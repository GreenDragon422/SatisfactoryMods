#include "PathFinderGameWorldModule.h"

#include "FGRecipe.h"
#include "FGRecipeManager.h"
#include "PathFinderControlToolRecipe.h"
#include "PathFinderRouteMapSubsystem.h"
#include "Registry/ModContentRegistry.h"

namespace PathFinder::ControlTool
{
	TSubclassOf<UFGRecipe> LoadRecipeClass()
	{
		return LoadClass<UFGRecipe>(
			nullptr,
			TEXT("/PathFinder2/Recipe_PathFinderControlTool.Recipe_PathFinderControlTool_C"));
	}
}

UPathFinderGameWorldModule::UPathFinderGameWorldModule()
{
	bRootModule = true;
}

void UPathFinderGameWorldModule::DispatchLifecycleEvent(const ELifecyclePhase Phase)
{
	Super::DispatchLifecycleEvent(Phase);
	if (Phase == ELifecyclePhase::POST_INITIALIZATION)
	{
		UGameInstance* GameInstance = GetWorld() != nullptr ? GetWorld()->GetGameInstance() : nullptr;
		UPathFinderRouteMapSubsystem* RouteMapSubsystem = GameInstance != nullptr
			? GameInstance->GetSubsystem<UPathFinderRouteMapSubsystem>()
			: nullptr;
		if (RouteMapSubsystem != nullptr)
		{
			RouteMapSubsystem->NotifyWorldReady(GetWorld());
		}
	}

	if (Phase == ELifecyclePhase::INITIALIZATION)
	{
		UModContentRegistry* ModContentRegistry = UModContentRegistry::Get(this);
		const TSubclassOf<UFGRecipe> ControlToolRecipeClass = PathFinder::ControlTool::LoadRecipeClass();
		if (ModContentRegistry != nullptr && ensureMsgf(
			ControlToolRecipeClass != nullptr,
			TEXT("PathFinder could not load Recipe_PathFinderControlTool_C.")))
		{
			ModContentRegistry->RegisterRecipe(GetOwnerModReference(), ControlToolRecipeClass);
		}
	}
	else if (Phase == ELifecyclePhase::POST_INITIALIZATION && GetWorld()->GetAuthGameMode() != nullptr)
	{
		AFGRecipeManager* RecipeManager = AFGRecipeManager::Get(this);
		const TSubclassOf<UFGRecipe> ControlToolRecipeClass = PathFinder::ControlTool::LoadRecipeClass();
		if (RecipeManager != nullptr && ensureMsgf(
			ControlToolRecipeClass != nullptr,
			TEXT("PathFinder could not load Recipe_PathFinderControlTool_C.")))
		{
			TArray<TSubclassOf<UFGRecipe>> RecipesToNormalize;
			RecipesToNormalize.Add(UPathFinderControlToolRecipe::StaticClass());
			RecipesToNormalize.Add(ControlToolRecipeClass);
			RecipeManager->RemoveAvailableRecipes(RecipesToNormalize);
			RecipeManager->AddAvailableRecipe(ControlToolRecipeClass);
		}
	}
}
