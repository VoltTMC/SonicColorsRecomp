// Builds without online play (CMake SCR_ONLINE off): the generated code still calls the two
// hooks that netplay.cpp and netplay_puppet.cpp own, so pass them straight to the game.
#ifndef SCR_ONLINE
#include "../cpu/ppc_context.h"
#include "../game_addrs.h"

PPC_OVERRIDE(PlayerGetPosPtr)
{
    PPC_ORIGINAL(PlayerGetPosPtr);
}

PPC_OVERRIDE(DrawResMdlDirectly)
{
    PPC_ORIGINAL(DrawResMdlDirectly);
}
#endif
