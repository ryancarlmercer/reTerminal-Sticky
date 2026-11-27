#include "store.h"
#include "hw.h"
#include <FS.h>
#include <SD.h>
#include <algorithm>

namespace store {

struct Mount {
  bool ok;
  Mount() { ok = hw::sdMount(); }
  ~Mount() { if (ok) hw::sdUnmount(); }
};

bool exists(const char* path) {
  Mount m; if (!m.ok) return false;
  return SD.exists(path);
}

bool readText(const char* path, String& out) {
  Mount m; if (!m.ok) return false;
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  out = "";
  out.reserve(f.size() + 1);
  uint8_t buf[512];
  while (f.available()) {
    int n = f.read(buf, sizeof(buf));
    if (n <= 0) break;
    out.concat((const char*)buf, n);
  }
  f.close();
  return true;
}

bool writeText(const char* path, const String& s) {
  Mount m; if (!m.ok) return false;
  String tmp = String(path) + ".tmp";
  File f = SD.open(tmp.c_str(), FILE_WRITE);
  if (!f) return false;
  size_t n = f.print(s);
  f.close();
  if (n != s.length()) { SD.remove(tmp.c_str()); return false; }
  if (SD.exists(path)) SD.remove(path);
  return SD.rename(tmp.c_str(), path);
}

bool appendText(const char* path, const String& s) {
  Mount m; if (!m.ok) return false;
  File f = SD.open(path, FILE_APPEND);
  if (!f) return false;
  size_t n = f.print(s);
  f.close();
  return n == s.length();
}

bool readLines(const char* path, std::vector<String>& lines) {
  lines.clear();
  String all;
  if (!readText(path, all)) return false;
  int start = 0;
  while (start < (int)all.length()) {
    int nl = all.indexOf('\n', start);
    if (nl < 0) nl = all.length();
    String ln = all.substring(start, nl);
    if (ln.endsWith("\r")) ln.remove(ln.length() - 1);
    lines.push_back(ln);
    start = nl + 1;
  }
  while (!lines.empty() && lines.back().length() == 0) lines.pop_back();
  return true;
}

bool writeLines(const char* path, const std::vector<String>& lines) {
  String s;
  for (auto& l : lines) { s += l; s += '\n'; }
  return writeText(path, s);
}

bool remove(const char* path) {
  Mount m; if (!m.ok) return false;
  return SD.remove(path);
}

bool listDir(const char* dir, std::vector<String>& names, const char* ext) {
  names.clear();
  Mount m; if (!m.ok) return false;
  File d = SD.open(dir);
  if (!d || !d.isDirectory()) return false;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    if (!f.isDirectory()) {
      String n = baseName(String(f.name()));
      String lower = n; lower.toLowerCase();
      if (!ext || lower.endsWith(ext)) names.push_back(n);
    }
    f.close();
  }
  d.close();
  std::sort(names.begin(), names.end(), [](const String& a, const String& b) { return a < b; });
  return true;
}

size_t fileSize(const char* path) {
  Mount m; if (!m.ok) return 0;
  File f = SD.open(path, FILE_READ);
  if (!f) return 0;
  size_t s = f.size();
  f.close();
  return s;
}

void ensureDirs() {
  Mount m; if (!m.ok) return;
  const char* dirs[] = {DIR_ROOT, DIR_REC, DIR_STORIES, DIR_SAVES};
  for (auto d : dirs) if (!SD.exists(d)) SD.mkdir(d);
}

String baseName(const String& p) {
  int i = p.lastIndexOf('/');
  return i >= 0 ? p.substring(i + 1) : p;
}

}  // namespace store
