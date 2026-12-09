#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class AHUD;
class APlayerController;
class UCanvas;
class UTexture2D;

namespace PathFinder::PipeXRay
{
	struct FNodeVisual;

	// Only call during HUD PostRender; the HUD clears this canvas afterwards.
	UCanvas* ResolveSceneCanvas(AHUD* HUD, UCanvas* ForegroundCanvas);

	// The caller owns the node array and must keep it alive until Stop().
	class FOverlay
	{
	public:
		FOverlay() = default;
		~FOverlay();
		FOverlay(const FOverlay&) = delete;
		FOverlay& operator=(const FOverlay&) = delete;

		bool Start(APlayerController* Controller, const TArray<FNodeVisual>& Nodes);
		void Stop();
		void SetDetailed(bool bInDetailed) { bDetailed = bInDetailed; }

	private:
		void Draw(AHUD* HUD, UCanvas* Canvas);
		TWeakObjectPtr<APlayerController> Owner;
		const TArray<FNodeVisual>* Visuals = nullptr;
		bool bDetailed = false;
		FDelegateHandle RenderHandle;
		TArray<TStrongObjectPtr<UTexture2D>> Icons;
	};
}
