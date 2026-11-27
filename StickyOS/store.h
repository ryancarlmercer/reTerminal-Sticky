#pragma once
#include <Arduino.h>
#include <vector>

// All SD paths live under /sticky. Every helper mounts and unmounts the card
// itself, so the shared SPI bus is free for the display between operations.
#define DIR_ROOT    "/sticky"
#define DIR_REC     "/sticky/rec"
#define DIR_STORIES "/sticky/stories"
#define DIR_SAVES   "/sticky/stories/saves"

namespace store {
bool exists(const char* path);
bool readText(const char* path, String& out);
bool writeText(const char* path, const String& s);   // atomic via .tmp
bool appendText(const char* path, const String& s);
bool readLines(const char* path, std::vector<String>& lines);
bool writeLines(const char* path, const std::vector<String>& lines);
bool remove(const char* path);
bool listDir(const char* dir, std::vector<String>& names, const char* ext = nullptr);
size_t fileSize(const char* path);
void ensureDirs();
String baseName(const String& path);
}
