// Audio recorder: PDM microphone -> 16-bit mono WAV on the SD card.
// A reader task on core 0 fills a PSRAM ring buffer so SD write stalls never drop audio.
// The device has no speaker (only a buzzer), so play recordings on a computer.
#include "apps.h"
#include "ui.h"
#include "store.h"
#include "settings.h"
#include "pins.h"
#include <ESP_I2S.h>
#include <FS.h>
#include <SD.h>

using namespace hw;
using ui::W; using ui::H;

static I2SClass i2s;
static int16_t* ring = nullptr;
static constexpr size_t RING = 16000 * 10;  // samples (10 s at 16 kHz, 20 s at 8 kHz)
static volatile size_t wpos = 0, rpos = 0;
static volatile bool recRun = false, recTaskDone = true;
static volatile uint32_t overruns = 0;
static volatile int32_t peak = 0;

static void put16(uint8_t* p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void put32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static void wavHeader(uint8_t* h, uint32_t dataBytes, uint32_t rate) {
  memcpy(h, "RIFF", 4); put32(h + 4, 36 + dataBytes);
  memcpy(h + 8, "WAVEfmt ", 8); put32(h + 16, 16);
  put16(h + 20, 1); put16(h + 22, 1);          // PCM, mono
  put32(h + 24, rate); put32(h + 28, rate * 2);
  put16(h + 32, 2); put16(h + 34, 16);
  memcpy(h + 36, "data", 4); put32(h + 40, dataBytes);
}

static void recTask(void*) {
  int16_t buf[512];
  float prevX = 0, prevY = 0;  // DC blocker state
  const int gain = cfg.recGain;
  while (recRun) {
    size_t n = i2s.readBytes((char*)buf, sizeof(buf)) / 2;
    for (size_t i = 0; i < n; i++) {
      float x = buf[i];
      float y = x - prevX + 0.995f * prevY;
      prevX = x; prevY = y;
      int32_t v = (int32_t)(y * gain);
      if (v > 32767) v = 32767;
      if (v < -32768) v = -32768;
      int32_t a = v < 0 ? -v : v;
      if (a > peak) peak = a;
      if (wpos - rpos >= RING) { overruns = overruns + 1; continue; }
      ring[wpos % RING] = (int16_t)v;
      wpos = wpos + 1;
    }
  }
  recTaskDone = true;
  vTaskDelete(nullptr);
}

static String nextName() {
  std::vector<String> names;
  store::listDir(DIR_REC, names, ".wav");
  int mx = 0;
  for (auto& n : names) if (n.startsWith("REC_")) mx = max(mx, (int)n.substring(4, 8).toInt());
  char b[32];
  snprintf(b, sizeof(b), DIR_REC "/REC_%04d.wav", mx + 1);
  return String(b);
}

static String fmtDur(uint32_t s) {
  char b[16];
  snprintf(b, sizeof(b), "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
  return String(b);
}

static void record() {
  if (!sdPresent()) { ui::message("Recorder", "Insert a microSD card first."); return; }
  if (!ring) ring = (int16_t*)ps_malloc(RING * sizeof(int16_t));
  if (!ring) { ui::message("Recorder", "Not enough PSRAM. Enable Tools > PSRAM > OPI PSRAM when building."); return; }

  String path = nextName();
  String startedAt = stamp();
  ui::clear(); ui::header("Recording");
  ui::footer("OK = stop");
  display.fillCircle(90, 170, 40, TFT_BLACK);
  ui::text("REC", 150, 150, 6);
  ui::text(store::baseName(path), 150, 220, 3);
  ui::text("Started " + startedAt, 150, 260, 2);
  ui::text(String(cfg.recRate) + " Hz, 16-bit mono, gain x" + String(cfg.recGain), 150, 290, 2);
  ui::text("The screen will not update while recording.", 40, 360, 2);
  ui::text("Press OK to stop and save.", 40, 390, 3);
  show(R_FAST);

  if (!sdMount()) { ui::message("Recorder", "Could not open the SD card."); return; }
  File f = SD.open(path.c_str(), FILE_WRITE);
  if (!f) { sdUnmount(); ui::message("Recorder", "Could not create " + path); return; }
  uint8_t hdr[44];
  wavHeader(hdr, 0, cfg.recRate);
  f.write(hdr, 44);

  i2s.setPinsPdmRx(PIN_MIC_CLK, PIN_MIC_DATA);
  if (!i2s.begin(I2S_MODE_PDM_RX, cfg.recRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO)) {
    f.close(); SD.remove(path.c_str()); sdUnmount();
    ui::message("Recorder", "Microphone failed to start.");
    return;
  }
  // discard the first ~100 ms (PDM filter settling)
  { int16_t junk[256]; for (int i = 0; i < 8; i++) i2s.readBytes((char*)junk, sizeof(junk)); }

  wpos = 0; rpos = 0; overruns = 0; peak = 0;
  recRun = true; recTaskDone = false;
  keepAwake(true);
  flushInput();
  xTaskCreatePinnedToCore(recTask, "rec", 4096, nullptr, 10, nullptr, 0);
  beep(1500, 60);

  uint32_t written = 0;
  bool writeErr = false;
  const size_t CHUNK = 4096;  // samples
  static int16_t out[4096];
  for (;;) {
    Event e;
    bool stop = false;
    while (poll(e)) if ((e.type == EV_PRESS || e.type == EV_LONG) && e.btn == BTN_OK) stop = true;
    if (stop) break;  // the rest of the buffer is drained below
    size_t avail = wpos - rpos;
    if (avail >= CHUNK) {
      for (size_t i = 0; i < CHUNK; i++) out[i] = ring[(rpos + i) % RING];
      size_t w = f.write((uint8_t*)out, CHUNK * 2);
      rpos += CHUNK;
      written += w;
      if (w != CHUNK * 2) { writeErr = true; break; }
    }
    delay(2);
  }
  recRun = false;
  while (!recTaskDone) delay(5);
  // drain anything captured after the stop request
  while (wpos - rpos > 0 && !writeErr) {
    size_t n = min((size_t)(wpos - rpos), CHUNK);
    for (size_t i = 0; i < n; i++) out[i] = ring[(rpos + i) % RING];
    written += f.write((uint8_t*)out, n * 2);
    rpos += n;
  }
  i2s.end();
  wavHeader(hdr, written, cfg.recRate);
  f.seek(0);
  f.write(hdr, 44);
  f.close();
  sdUnmount();
  keepAwake(false);
  beep(900, 80);

  uint32_t secs = written / 2 / cfg.recRate;
  String msg = "Saved " + store::baseName(path) + "\nLength " + fmtDur(secs) + "  (" + String(written / 1024) + " KB)";
  msg += "\nPeak level " + String(peak * 100 / 32767) + "%";
  if (peak < 1500) msg += "  (quiet: try a higher gain)";
  if (peak >= 32700) msg += "  (clipping: try a lower gain)";
  if (overruns) msg += "\nWarning: " + String(overruns) + " samples dropped (slow SD card?)";
  if (writeErr) msg += "\nStopped early: SD card full or write error.";
  ui::message("Recorder", msg);
}

static void recordings() {
  int sel = 0;
  for (;;) {
    std::vector<String> names;
    store::listDir(DIR_REC, names, ".wav");
    if (names.empty()) { ui::message("Recordings", "No recordings yet."); return; }
    std::vector<String> items;
    std::vector<uint32_t> sizes;
    hw::sdMount();
    for (auto& n : names) {
      String p = String(DIR_REC) + "/" + n;
      File f = SD.open(p.c_str(), FILE_READ);
      uint32_t sz = f ? f.size() : 0;
      uint32_t rate = 16000;
      if (f && sz >= 44) { uint8_t h[28]; f.read(h, 28); rate = h[24] | (h[25] << 8) | (h[26] << 16) | ((uint32_t)h[27] << 24); if (!rate) rate = 16000; }
      if (f) f.close();
      sizes.push_back(sz);
      items.push_back(n + "   " + fmtDur(sz > 44 ? (sz - 44) / 2 / rate : 0));
    }
    hw::sdUnmount();
    sel = ui::menu(("Recordings (" + String(names.size()) + ")").c_str(), items, sel);
    if (sel < 0) return;
    String p = String(DIR_REC) + "/" + names[sel];
    int a = ui::menu(names[sel].c_str(), {"Info", "Delete"});
    if (a == 0) ui::message(names[sel].c_str(), "File: " + p + "\nSize: " + String(sizes[sel] / 1024) + " KB\n\nCopy it from the SD card to play it on a computer or phone.");
    else if (a == 1 && ui::confirm("Delete?", "Delete " + names[sel] + "? This cannot be undone.")) {
      store::remove(p.c_str());
      sel = max(0, sel - 1);
    }
  }
}

void appRecorder() {
  int sel = 0;
  for (;;) {
    std::vector<String> items = {
      "Record now",
      "Recordings",
      "Gain: x" + String(cfg.recGain),
      "Sample rate: " + String(cfg.recRate) + " Hz",
    };
    sel = ui::menu("Audio Recorder", items, sel);
    if (sel < 0) { settingsSave(); return; }
    if (sel == 0) record();
    else if (sel == 1) recordings();
    else if (sel == 2) { int v = cfg.recGain; if (ui::pickNumber("Microphone gain", v, 1, 32, 1, "x")) cfg.recGain = v; }
    else if (sel == 3) {
      int r = ui::menu("Sample rate", {"8000 Hz (voice, small)", "16000 Hz (voice, default)", "22050 Hz", "44100 Hz (needs a fast card)"});
      const uint16_t rates[] = {8000, 16000, 22050, 44100};
      if (r >= 0) cfg.recRate = rates[r];
    }
  }
}
