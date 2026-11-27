// Browser access: a small file manager for the SD card, served over WiFi.
// Protected by a 6-digit PIN shown on the Sticky's screen (new PIN each session).
// Only paths under /sticky are reachable.
#include "apps.h"
#include "ui.h"
#include "store.h"
#include "net.h"
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <FS.h>
#include <SD.h>

using namespace hw;
using ui::W; using ui::H;

static WebServer* server = nullptr;
static String pin, token;
static File uploadFile;
static bool uploadOk = false;

static const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Sticky files</title>
<style>
body{font:15px system-ui,sans-serif;margin:0;background:#f4f4f2;color:#111}
header{background:#111;color:#fff;padding:12px 16px;font-weight:600}
main{max-width:900px;margin:0 auto;padding:12px}
.bar{display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin:8px 0}
button,input[type=file]{font:inherit}
button{border:1px solid #111;background:#fff;padding:5px 10px;border-radius:6px;cursor:pointer}
button.primary{background:#111;color:#fff}
table{width:100%;border-collapse:collapse;background:#fff}
td{padding:7px 8px;border-bottom:1px solid #ddd}
td.n{width:60%}a{color:#111}
textarea{width:100%;height:60vh;font:14px ui-monospace,monospace;box-sizing:border-box;padding:8px}
.crumb a{margin-right:4px}#msg{color:#555;min-height:1.2em}
</style></head><body><header>Sticky &middot; SD card</header><main>
<div id="login" hidden><p>Enter the PIN shown on the Sticky's screen.</p>
<div class="bar"><input id="pin" inputmode="numeric" maxlength="6" autofocus>
<button class="primary" onclick="login()">Unlock</button></div></div>
<div id="app" hidden>
<div class="bar crumb" id="crumb"></div>
<div class="bar"><input type="file" id="up" multiple><button onclick="upload()">Upload</button>
<button onclick="newFile()">New file</button><button onclick="newDir()">New folder</button></div>
<div id="msg"></div><table id="list"></table>
<div id="ed" hidden><div class="bar"><b id="edname"></b><button class="primary" onclick="saveFile()">Save</button>
<button onclick="closeEd()">Close</button></div><textarea id="text" spellcheck="false"></textarea></div>
</div>
<script>
let dir='/sticky',editing=null;
const $=id=>document.getElementById(id),msg=t=>$('msg').textContent=t;
async function api(p,o){const r=await fetch(p,o);if(r.status==401){show(false);throw 'auth'}return r}
function show(ok){$('login').hidden=ok;$('app').hidden=!ok}
async function login(){const r=await fetch('/login',{method:'POST',body:new URLSearchParams({pin:$('pin').value})});
 if(r.ok){show(true);load()}else alert('Wrong PIN')}
function fmt(n){return n<1024?n+' B':n<1048576?(n/1024).toFixed(1)+' KB':(n/1048576).toFixed(1)+' MB'}
const textExt=/\.(txt|cyoa|csv|md|json|ini|cfg)$/i;
async function load(){const r=await api('/api/list?dir='+encodeURIComponent(dir));const j=await r.json();
 let parts=dir.split('/').filter(x=>x),c='',h='';parts.forEach((p,i)=>{c+='/'+p;h+=`<a href="#" onclick="go('${c}');return false">${p}</a>/`});$('crumb').innerHTML=h;
 j.sort((a,b)=>(b.dir-a.dir)||a.name.localeCompare(b.name));
 let t='';if(dir!='/sticky')t+=`<tr><td class=n><a href="#" onclick="go('${dir.replace(/\/[^/]+$/,'')}');return false">..</a></td><td></td><td></td></tr>`;
 for(const f of j){const p=dir+'/'+f.name;
  if(f.dir)t+=`<tr><td class=n><a href="#" onclick="go('${p}');return false">${f.name}/</a></td><td></td><td><button onclick="del('${p}')">Delete</button></td></tr>`;
  else t+=`<tr><td class=n>${textExt.test(f.name)?`<a href="#" onclick="edit('${p}');return false">${f.name}</a>`:f.name}</td><td>${fmt(f.size)}</td>
  <td><a href="/api/file?dl=1&path=${encodeURIComponent(p)}">Download</a> <button onclick="del('${p}')">Delete</button></td></tr>`}
 $('list').innerHTML=t||'<tr><td>(empty)</td></tr>'}
function go(d){dir=d;closeEd();load()}
async function edit(p){const r=await api('/api/file?path='+encodeURIComponent(p));$('text').value=await r.text();editing=p;$('edname').textContent=p;$('ed').hidden=false;$('list').hidden=true}
function closeEd(){$('ed').hidden=true;$('list').hidden=false;editing=null}
async function saveFile(){const r=await api('/api/save?path='+encodeURIComponent(editing),{method:'POST',body:$('text').value});msg(r.ok?'Saved '+editing:'Save failed');load()}
async function del(p){if(!confirm('Delete '+p+'?'))return;const r=await api('/api/delete?path='+encodeURIComponent(p),{method:'POST'});msg(r.ok?'Deleted':'Delete failed (folders must be empty)');load()}
async function newFile(){const n=prompt('File name (e.g. notes.txt)');if(!n)return;await api('/api/save?path='+encodeURIComponent(dir+'/'+n),{method:'POST',body:''});load();edit(dir+'/'+n)}
async function newDir(){const n=prompt('Folder name');if(!n)return;await api('/api/mkdir?path='+encodeURIComponent(dir+'/'+n),{method:'POST'});load()}
async function upload(){const fs=$('up').files;for(const f of fs){msg('Uploading '+f.name+'...');const fd=new FormData();fd.append('file',f,f.name);
 const r=await api('/api/upload?dir='+encodeURIComponent(dir),{method:'POST',body:fd});msg(r.ok?'Uploaded '+f.name:'Upload failed: '+f.name)}$('up').value='';load()}
fetch('/api/list?dir=/sticky').then(r=>{show(r.ok);if(r.ok)load()});
</script></main></body></html>)HTML";

static bool authed() {
  String c = server->header("Cookie");
  return token.length() && c.indexOf("s=" + token) >= 0;
}

static bool safePath(const String& p) {
  return (p == "/sticky" || p.startsWith("/sticky/")) && p.indexOf("..") < 0 && p.indexOf('\\') < 0;
}

static bool guard(String* path, const char* arg = "path") {
  if (!authed()) { server->send(401, "text/plain", "PIN required"); return false; }
  if (path) {
    *path = server->arg(arg);
    while (path->length() > 1 && path->endsWith("/")) path->remove(path->length() - 1);
    if (!safePath(*path)) { server->send(403, "text/plain", "Only /sticky is accessible"); return false; }
  }
  return true;
}

static String jsonEscape(const String& s) {
  String o;
  for (unsigned i = 0; i < s.length(); i++) { char c = s[i]; if (c == '"' || c == '\\') o += '\\'; if ((uint8_t)c >= 0x20) o += c; }
  return o;
}

static const char* mime(const String& p) {
  String l = p; l.toLowerCase();
  if (l.endsWith(".wav")) return "audio/wav";
  if (l.endsWith(".csv")) return "text/csv";
  if (l.endsWith(".txt") || l.endsWith(".cyoa") || l.endsWith(".md")) return "text/plain; charset=utf-8";
  if (l.endsWith(".json")) return "application/json";
  return "application/octet-stream";
}

static void setupRoutes() {
  const char* hdrs[] = {"Cookie"};
  server->collectHeaders(hdrs, 1);

  server->on("/", HTTP_GET, [] { server->send_P(200, "text/html", PAGE); });

  server->on("/login", HTTP_POST, [] {
    if (server->arg("pin") != pin) { delay(800); server->send(403, "text/plain", "Wrong PIN"); return; }
    char b[33];
    for (int i = 0; i < 16; i++) snprintf(b + i * 2, 3, "%02x", (unsigned)(esp_random() & 0xFF));
    token = b;
    server->sendHeader("Set-Cookie", "s=" + token + "; Path=/; HttpOnly; SameSite=Strict");
    server->send(200, "text/plain", "ok");
  });

  server->on("/api/list", HTTP_GET, [] {
    String d;
    if (!guard(&d, "dir")) return;
    File dir = SD.open(d.c_str());
    if (!dir || !dir.isDirectory()) { server->send(404, "text/plain", "not a folder"); return; }
    String j = "[";
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
      String n = store::baseName(String(f.name()));
      if (j.length() > 1) j += ",";
      j += "{\"name\":\"" + jsonEscape(n) + "\",\"size\":" + String((unsigned long)f.size()) + ",\"dir\":" + (f.isDirectory() ? "1" : "0") + "}";
      f.close();
    }
    dir.close();
    server->send(200, "application/json", j + "]");
  });

  server->on("/api/file", HTTP_GET, [] {
    String p;
    if (!guard(&p)) return;
    File f = SD.open(p.c_str(), FILE_READ);
    if (!f || f.isDirectory()) { server->send(404, "text/plain", "not found"); return; }
    if (server->hasArg("dl")) server->sendHeader("Content-Disposition", "attachment; filename=\"" + store::baseName(p) + "\"");
    server->streamFile(f, mime(p));
    f.close();
  });

  server->on("/api/save", HTTP_POST, [] {
    String p;
    if (!guard(&p)) return;
    File f = SD.open(p.c_str(), FILE_WRITE);
    if (!f) { server->send(500, "text/plain", "cannot write"); return; }
    const String& body = server->arg("plain");
    size_t n = f.print(body);
    f.close();
    server->send(n == body.length() ? 200 : 500, "text/plain", n == body.length() ? "saved" : "write failed");
  });

  server->on("/api/delete", HTTP_POST, [] {
    String p;
    if (!guard(&p)) return;
    if (p == "/sticky") { server->send(403, "text/plain", "no"); return; }
    File f = SD.open(p.c_str());
    bool isDir = f && f.isDirectory();
    if (f) f.close();
    bool ok = isDir ? SD.rmdir(p.c_str()) : SD.remove(p.c_str());
    server->send(ok ? 200 : 500, "text/plain", ok ? "deleted" : "failed");
  });

  server->on("/api/mkdir", HTTP_POST, [] {
    String p;
    if (!guard(&p)) return;
    server->send(SD.mkdir(p.c_str()) ? 200 : 500, "text/plain", "ok");
  });

  server->on("/api/upload", HTTP_POST,
    [] {
      if (!authed()) { server->send(401, "text/plain", "PIN required"); return; }
      server->send(uploadOk ? 200 : 500, "text/plain", uploadOk ? "uploaded" : "upload failed");
    },
    [] {
      HTTPUpload& up = server->upload();
      if (up.status == UPLOAD_FILE_START) {
        uploadOk = false;
        if (!authed()) return;
        String d = server->arg("dir");
        String name = store::baseName(up.filename);
        name.replace("..", "_");
        String p = d + "/" + name;
        if (!safePath(d) || !name.length()) return;
        uploadFile = SD.open(p.c_str(), FILE_WRITE);
        uploadOk = (bool)uploadFile;
      } else if (up.status == UPLOAD_FILE_WRITE) {
        if (uploadFile && uploadFile.write(up.buf, up.currentSize) != up.currentSize) uploadOk = false;
      } else if (up.status == UPLOAD_FILE_END || up.status == UPLOAD_FILE_ABORTED) {
        if (uploadFile) uploadFile.close();
        if (up.status == UPLOAD_FILE_ABORTED) uploadOk = false;
      }
    });

  server->onNotFound([] { server->send(404, "text/plain", "not found"); });
}

void appWeb() {
  if (!sdPresent()) { ui::message("Browser access", "Insert a microSD card first."); return; }
  if (!net::hasCredentials()) { ui::message("Browser access", "Set up WiFi first: Settings > WiFi network."); return; }
  ui::clear(); ui::header("Browser access"); ui::text("Connecting to " + net::ssid() + "...", 40, 200, 3); show(R_FAST);
  while (net::syncing()) delay(100);
  if (!net::connect()) { net::disconnect(); ui::message("Browser access", "Could not connect to " + net::ssid() + ". Check the password in Settings > WiFi network."); return; }

  char pb[8];
  snprintf(pb, sizeof(pb), "%06u", (unsigned)(esp_random() % 1000000));
  pin = pb; token = "";
  String ip = net::ip();

  // Draw the screen now: the display is not refreshed while the SD card is in use.
  ui::clear(); ui::header("Browser access");
  ui::footer("Hold OK or tap the header to stop");
  ui::text("On a computer or phone on the same WiFi, open:", 40, 66, 3);
  ui::text("http://" + ip + "/", 40, 110, 5);
  ui::text("or  http://sticky.local/", 40, 178, 3);
  ui::text("PIN", 40, 240, 3);
  ui::text(pin, 110, 222, 8);
  ui::text("You can edit the logbook, to-do list, timers and stories, upload", 40, 330, 2);
  ui::text("books (.txt) to /sticky/books and download recordings.", 40, 356, 2);
  ui::text("The screen stays like this until you stop.", 40, 396, 2);
  show(R_FULL);

  if (!sdMount()) { net::disconnect(); ui::message("Browser access", "Could not open the SD card."); return; }
  MDNS.begin("sticky");
  MDNS.addService("http", "tcp", 80);
  server = new WebServer(80);
  setupRoutes();
  server->begin();
  keepAwake(true);
  flushInput();
  for (;;) {
    server->handleClient();
    Event e;
    bool stop = false;
    while (poll(e)) if ((e.type == EV_LONG && e.btn == BTN_OK) || (e.type == EV_TAP && e.y < ui::HEADER)) stop = true;
    if (stop) break;
    delay(2);
  }
  server->stop();
  delete server; server = nullptr;
  MDNS.end();
  if (uploadFile) uploadFile.close();
  sdUnmount();
  net::disconnect();
  keepAwake(false);
  token = "";
  flushInput();
  ui::message("Browser access", "Stopped. WiFi is off again.", 1500);
}
