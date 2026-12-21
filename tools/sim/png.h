// Minimal PNG writer for RGB565 frames (stored deflate blocks - no zlib).
#pragma once
#include <stdint.h>

#include <string>

bool writePng(const std::string& path, const uint16_t* rgb565, int w, int h);
