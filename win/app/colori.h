// Colore dell'app, in un posto solo: azzurro della stessa tinta del logo (#3178D9), schiarito perché si legga sul nero.
// Il giallo resta solo per gli stati (in attesa, in collegamento, livello audio alto), fra il rosso e il verde.
#pragma once
#include <windows.h>
#define STX_ACCENTO 0x5a, 0xa7, 0xff                 // per Color(alfa, STX_ACCENTO) di GDI+
constexpr COLORREF kAccentoGdi = 0x00ffa75a;         // lo stesso per GDI (0x00BBGGRR)
