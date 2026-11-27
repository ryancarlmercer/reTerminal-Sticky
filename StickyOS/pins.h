#pragma once
// reTerminal Sticky pin map (from Seeed's Sticky developer docs)

// Buttons (active LOW)
#define PIN_BTN_OK     4
#define PIN_BTN_UP     5
#define PIN_BTN_DOWN   6

// Buzzer (PWM)
#define PIN_BUZZER     48

// microSD (shares SCK/MOSI/MISO with the e-ink panel)
#define PIN_SD_CS      8
#define PIN_SD_EN      10   // HIGH = slot powered
#define PIN_SD_DET     11   // LOW  = card inserted
#define PIN_SPI_MISO   12
#define PIN_SPI_SCK    13
#define PIN_SPI_MOSI   14
#define PIN_EPD_CS     15

// Power
#define PIN_PWR_HOLD   45   // drive HIGH to stay powered
#define PIN_PWR_LOCK   46   // drive HIGH to stay powered
#define PIN_CHG_EN     39   // LOW = charger enabled
#define PIN_VBUS_DET   9    // HIGH = USB power present

// Sensor I2C bus (BQ27220 fuel gauge 0x55, PCF8563 RTC 0x51, SHT40 0x44, IMU 0x6A)
#define PIN_I2C_SDA    1
#define PIN_I2C_SCL    0
#define I2C_ADDR_FUEL  0x55
#define I2C_ADDR_RTC   0x51
#define I2C_ADDR_SHT40 0x44

// Touch I2C bus (controller chip not documented; probed at boot)
#define PIN_TP_SDA     3
#define PIN_TP_SCL     2
#define PIN_TP_INT     21
#define PIN_TP_RST     41
#define PIN_TP_EN      42

// PDM microphone
#define PIN_MIC_CLK    19
#define PIN_MIC_DATA   20
