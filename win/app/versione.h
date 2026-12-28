// Unico posto dove cambiare la versione. STX Link 1.0 parte da IM-LINK Win 0.14.
#pragma once
#define IML_VERSIONE   "1.0"
#define IML_VERSIONE_W L"1.0"
// Build = data e ora (come il Mac, es. 20261221.1502): la scrive costruisci.sh in build.h.
#if __has_include("build.h")
#include "build.h"
#else
#define IML_BUILD "dev"
#define IML_BUILD_W L"dev"
#define IML_BUILD_N 0,0
#endif
#define IML_VERSIONE_N 1,0,IML_BUILD_N
