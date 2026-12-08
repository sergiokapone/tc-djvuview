// Minimal replacement of the WinDjView (MFC) precompiled header: only what
// Scaling.cpp and the plugin need.
#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <math.h>
#include <stdlib.h>

#include "libdjvu/GSmartPointer.h"
#include "libdjvu/GBitmap.h"
#include "libdjvu/GPixmap.h"
