// Nadal mod (nadal.cpp), called from the hooks of djokovic.cpp
#pragma once
#include <stdint.h>
bool NadalInstall(bool log);                            // reads override\nadal_reglas.txt; false = nothing to do
void NadalLaunch(uint8_t* strike, float* pace);         // before every shot (0xA3E50)
void NadalSolve(uint8_t* strike, uint8_t* ball, int effect);   // before every trajectory (0xB0850) of a shot
void NadalLaunched(uint8_t* strike);                    // after every shot
void NadalFrame(uint8_t* player);                       // once per frame for every player

// Federer mod (federer.cpp)
void FedererLaunch(uint8_t* strike, float* pace);       // before every shot (0xA3E50)

// Del Potro mod (delpotro.cpp)
bool DelPotroInstall();                                 // reads override\delpotro_reglas.txt; false = nothing to do
void DelPotroFrame(uint8_t* player);                    // once per frame for every player
void DelPotroLaunch(uint8_t* strike, float* pace);      // before every shot (0xA3E50)
void DelPotroSolve(uint8_t* strike, uint8_t* ball, float* desc, int effect);   // before every trajectory of a shot
void DelPotroLaunched(uint8_t* strike, float speed);    // after every shot
bool DelPotroSure(uint8_t* strike);                     // double RT / R2, both perfect: this shot cannot miss
void DelPotroMeterPre(uint8_t* strike);                 // around 0x996B0, the RT / LT meter of every stroke
void DelPotroMeterPost(uint8_t* strike);
void DelPotroPad(int port, uint8_t* buttons);           // input.cpp: every reading of a pad, 8 analog buttons
// Redirects "call orig" instructions through a stub that keeps all registers (djokovic.cpp); pre / post get ecx and the arguments.
#include <initializer_list>
typedef void (*HookFn)(uint8_t* self, uint32_t* args);
bool ModHook(const char* what, uint32_t orig, int nargs, HookFn pre, HookFn post, std::initializer_list<uint32_t> sites);
