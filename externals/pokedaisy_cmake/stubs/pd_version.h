// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com
//
// In place of PokeDaisy's linux/pd_version.h (not vendored): the version companion_ui.cpp shows is our build's.
// Found as "../pd_version.h" from stubs/nds.

#pragma once

#include "common/scm_rev.h"

#define PD_DESKTOP_VERSION (::Common::g_build_version)
