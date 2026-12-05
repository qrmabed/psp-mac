#pragma once
#ifdef _MSC_VER
#include "SDL/SDL.h"
#else
#if PPSSPP_PLATFORM(MAC)
#include "SDL2/SDL.h"
#else
#include "SDL.h"
#endif
#endif
#include <map>
#include <string>
#include <vector>

#include "Common/Input/InputState.h"
#include "Common/Input/KeyCodes.h"
#include "Common/Net/Resolve.h"

class SDLJoystick{
public:
	SDLJoystick(bool init_SDL = false);
	~SDLJoystick();

	void registerEventHandler();
	void ProcessInput(const SDL_Event &event);

private:
	void setUpController(int deviceIndex);
	void setUpControllers();
	InputKeyCode getKeycodeForButton(SDL_GameControllerButton button);
	int getDeviceIndex(int instanceId);
	void removeController(int instanceId);

	bool registeredAsEventHandler;
	std::vector<SDL_GameController *> controllers;
	// korys kool konsoles: instance id -> player slot (0 = Player 1, the one PPSSPP's pad mapping uses). The first
	// controller connected gets slot 0; when it goes, the next one moves up, so any pad plays with no setup.
	std::map<int, int> controllerDeviceMap;
	std::map<int, std::string> controllerNames_;  // instance id -> "name"
	std::map<int, std::string> controllerGuids_;  // instance id -> "guid: name" (PPSSPP's pad id)

	// Deduplicate axis events. Pair is device, axis.
	std::map<std::pair<InputDeviceID, InputAxis>, float> prevAxisValue_;
};
