// Nadal mod (nadal.cpp), called from the hooks of djokovic.cpp
#pragma once
#include <stdint.h>
bool NadalInstall(bool log);                            // reads override\nadal_reglas.txt; false = nothing to do
void NadalLaunch(uint8_t* strike, float* pace);         // before every shot (0xA3E50)
void NadalFrame(uint8_t* player);                       // once per frame for every player
