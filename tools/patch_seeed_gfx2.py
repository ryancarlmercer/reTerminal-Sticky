"""Patch Seeed_GFX2 so it builds with the ESP32 Arduino core 4.x (ESP-IDF 6).

Only the QSPI and RGB display buses fail to build, and the Sticky uses neither
(it uses plain SPI). The fixes are type casts plus a version guard around a
field that IDF 6 removed. It is safe to run more than once.

Usage:  python tools/patch_seeed_gfx2.py [path\\to\\Seeed_GFX2]
        (default: E:\\Arduino\\libraries\\Seeed_GFX2)
"""
import pathlib
import re
import sys

lib = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else r"E:\Arduino\libraries\Seeed_GFX2")
bus = lib / "src" / "bus"

GPIO_FIELDS = r"(cs_gpio_num|dc_gpio_num|hsync_gpio_num|vsync_gpio_num|de_gpio_num|pclk_gpio_num|disp_gpio_num|data_gpio_nums\[i\])"


def cast_gpio(text):
    # "x.cs_gpio_num = expr;"  ->  "x.cs_gpio_num = static_cast<gpio_num_t>(expr);"
    pat = re.compile(r"(\." + GPIO_FIELDS + r"\s*=\s*)([^;]+);")

    def fix(m):
        value = m.group(3).strip()
        if value.startswith("static_cast<gpio_num_t>"):
            return m.group(0)
        return f"{m.group(1)}static_cast<gpio_num_t>({value});"

    return pat.sub(fix, text)


changed = []
for name in ("Bus_ESP32QSPI.cpp", "Bus_ESP32RGB.cpp"):
    p = bus / name
    if not p.exists():
        continue
    src = p.read_text(encoding="utf-8")
    new = cast_gpio(src)
    if name == "Bus_ESP32RGB.cpp" and "ESP_IDF_VERSION_MAJOR < 6" not in new:
        new = new.replace(
            "    panelConfig.bits_per_pixel = 16;\n",
            "#if ESP_IDF_VERSION_MAJOR < 6\n    panelConfig.bits_per_pixel = 16;\n#endif\n",
        )
        if "esp_idf_version.h" not in new:
            new = '#include "esp_idf_version.h"\n' + new
    if new != src:
        p.write_text(new, encoding="utf-8")
        changed.append(name)

print("patched: " + (", ".join(changed) if changed else "nothing (already patched)"))
