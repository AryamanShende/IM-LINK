// Unico posto dove cambiare la versione. Dal 21 dic 2026 segue i numeri del Mac (mac/app/costruisci.sh, VERSIONE).
#pragma once
#define IML_VERSIONE   "0.14"
#define IML_VERSIONE_W L"0.14"
// Build = data e ora (come il Mac, es. 20261221.1502): la scrive costruisci.sh in build.h.
#if __has_include("build.h")
#include "build.h"
#else
#define IML_BUILD "dev"
#define IML_BUILD_W L"dev"
#define IML_BUILD_N 0,0
#endif
#define IML_VERSIONE_N 0,14,IML_BUILD_N
