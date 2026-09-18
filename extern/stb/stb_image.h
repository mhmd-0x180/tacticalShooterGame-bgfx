#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// Provide SDL3 scalar types expected by internal stb_image.h
#ifndef Uint8
typedef uint8_t Uint8;
#endif
#ifndef Uint16
typedef uint16_t Uint16;
#endif

#include "../SDL3/src/video/stb_image.h"
