#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include "driver/spi_master.h"

// ================= CONFIGURAZIONE RETE & IP STATICO =================
const char *ssid = "IL_TUO_WIFI";
const char *password = "LA_TUA_PASSWORD";

IPAddress local_IP(192, 168, 1, 20);
IPAddress gateway(192, 168, 1, 1);
IPAddress subnet(255, 255, 255, 0);
IPAddress primaryDNS(8, 8, 8, 8);
// ====================================================================

// ================= HARDWARE T-DISPLAY S3 AMOLED (536x240) =================
#define LCD_H_RES 536
#define LCD_V_RES 240

#define TFT_QSPI_CS 6
#define TFT_QSPI_SCK 47
#define TFT_QSPI_D0 18
#define TFT_QSPI_D1 7
#define TFT_QSPI_D2 48
#define TFT_QSPI_D3 5
#define TFT_QSPI_RST 17
#define PIN_LED 38

#define PIN_BUTTON_1 0   // Tasto 1: Dai da mangiare
#define PIN_BUTTON_2 21  // Tasto 2: Bollicine / Gioca
#define PIN_BAT_VOLT 4   // Lettura tensione batteria LiPo

// Colori RGB565
#define C_NERO 0x0000
#define C_ACQUA_SUP 0x039F
#define C_SABBIA 0xCE49
#define C_SABBIA_SCURA 0x9B45
#define C_ALGA_1 0x05E0
#define C_ALGA_2 0x03E0
#define C_ALGA_VETRO 0x14A2
#define C_BOLLA 0x87FF
#define C_CIBO 0xFD20
#define C_POLPO 0x07F2
#define C_POLPO_SCURO 0x04A9
#define C_MEDUSA_CORPO 0xF81F
#define C_MEDUSA_BORDO 0x87FF
#define C_GRANCHIO 0xF800
#define C_CUORE 0xF81F

spi_device_handle_t spi;
uint16_t *framebuffer = nullptr;

WebServer server(80);
Preferences prefs;

// ================= STRUTTURE ACQUARIO =================
struct Pesce {
  bool attivo;
  float x, y;
  float vx, vy;
  int dir;
  uint16_t colCorpo;
  uint16_t colPinne;
  float scala;
  int bocconiMangiati;
  float fame;
  float faseCoda;
  unsigned long prossimoCambio;
};

struct Polpo {
  float x, y;
  float vx, vy;
  float faseTentacoli;
  unsigned long prossimoCambio;
};

struct Medusa {
  float x, y;
  float vx, vy;
  float fase;
};

struct Granchio {
  float x;
  int dir;
  float faseChele;
};

struct Bolla {
  float x, y;
  float vel;
  int raggio;
  bool attiva;
};

struct Cibo {
  float x, y;
  float vy;
  bool attivo;
  int prenotatoDa;  // -1 = libero, 0..2 = indice del pesce che lo sta puntando
};

struct MacchiaAlga {
  int x, y, r;
  bool attiva;
};

const int MAX_PESCI = 3;
Pesce pesci[MAX_PESCI];
Polpo polpo;
Medusa medusa;
Granchio granchio;

const int NUM_BOLLE = 20;
Bolla bolle[NUM_BOLLE];

const int NUM_CIBO = 20;
Cibo cibo[NUM_CIBO];

const int MAX_MACCHIE = 5;
MacchiaAlga macchie[MAX_MACCHIE];

float tempoOnde = 0;
bool luceAccesa = true;
bool autofeedAttivo = true;
int turnoSceltaCibo = 0;  // Ruota la priorità di scelta tra i pesci

unsigned long ultimoTasto1 = 0;
unsigned long ultimoTasto2 = 0;
unsigned long ultimaLetturaBat = 0;
unsigned long ultimaCrescitaAlga = 0;
unsigned long ultimoSalvataggio = 0;
int percentualeBatteria = 100;

unsigned long tempoNascita = 0;
float nascitaX = 0, nascitaY = 0;

unsigned long inizioPressioneT1 = 0;
bool tasto1Premuto = false;
bool puliziaLungaEseguita = false;

const uint16_t paletteCorpo[7] = { 0xFD20, 0x07FF, 0xFFE0, 0xF81F, 0x07E0, 0xF986, 0x3DDF };
const uint16_t palettePinne[7] = { 0xFFFF, 0x041F, 0xFD20, 0x87FF, 0xFFE0, 0xF800, 0xF81F };

// Converte RGB565 in stringa esadecimale HTML (#RRGGBB) per il Canvas del browser
String rgb565ToHex(uint16_t c) {
  uint8_t r = ((c >> 11) & 0x1F) * 255 / 31;
  uint8_t g = ((c >> 5) & 0x3F) * 255 / 63;
  uint8_t b = (c & 0x1F) * 255 / 31;
  char buf[8];
  sprintf(buf, "#%02x%02x%02x", r, g, b);
  return String(buf);
}

// ================= DRIVER DISPLAY QSPI RM67162 =================
void lcd_send_cmd(uint32_t cmd, const uint8_t *dat, uint32_t len) {
  spi_transaction_t t = { 0 };
  t.cmd = 0x02;
  t.addr = cmd << 8;
  t.tx_buffer = dat;
  t.length = len * 8;
  spi_device_polling_transmit(spi, &t);
}

void lcd_set_brightness(uint8_t val) {
  lcd_send_cmd(0x51, &val, 1);
}

void lcd_init() {
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, HIGH);
  delay(50);

  pinMode(TFT_QSPI_RST, OUTPUT);
  digitalWrite(TFT_QSPI_RST, HIGH);
  delay(50);
  digitalWrite(TFT_QSPI_RST, LOW);
  delay(150);
  digitalWrite(TFT_QSPI_RST, HIGH);
  delay(150);

  spi_bus_config_t buscfg = { 0 };
  buscfg.data0_io_num = TFT_QSPI_D0;
  buscfg.data1_io_num = TFT_QSPI_D1;
  buscfg.sclk_io_num = TFT_QSPI_SCK;
  buscfg.data2_io_num = TFT_QSPI_D2;
  buscfg.data3_io_num = TFT_QSPI_D3;
  buscfg.max_transfer_sz = LCD_H_RES * 2 + 8;
  buscfg.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_QUAD;
  spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO);

  spi_device_interface_config_t devcfg = { 0 };
  devcfg.command_bits = 8;
  devcfg.address_bits = 24;
  devcfg.mode = 0;
  devcfg.clock_speed_hz = 40000000;
  devcfg.spics_io_num = TFT_QSPI_CS;
  devcfg.queue_size = 10;
  devcfg.flags = SPI_DEVICE_HALFDUPLEX;
  spi_bus_add_device(SPI2_HOST, &devcfg, &spi);

  lcd_send_cmd(0x11, NULL, 0);
  delay(120);
  uint8_t madctl = 0x60;
  lcd_send_cmd(0x36, &madctl, 1);
  uint8_t colmod = 0x55;
  lcd_send_cmd(0x3A, &colmod, 1);
  uint8_t wrctrld = 0x20;
  lcd_send_cmd(0x53, &wrctrld, 1);
  lcd_set_brightness(0xFF);
  lcd_send_cmd(0x29, NULL, 0);
  delay(50);
}

void lcd_push_frame() {
  uint8_t data[4];
  data[0] = 0;
  data[1] = 0;
  data[2] = (LCD_H_RES - 1) >> 8;
  data[3] = (LCD_H_RES - 1) & 0xFF;
  lcd_send_cmd(0x2A, data, 4);

  data[0] = 0;
  data[1] = 0;
  data[2] = (LCD_V_RES - 1) >> 8;
  data[3] = (LCD_V_RES - 1) & 0xFF;
  lcd_send_cmd(0x2B, data, 4);

  static uint16_t *dma_line = nullptr;
  if (!dma_line) {
    dma_line = (uint16_t *)heap_caps_malloc(LCD_H_RES * 2, MALLOC_CAP_DMA);
  }

  for (int y = 0; y < LCD_V_RES; y++) {
    memcpy(dma_line, &framebuffer[y * LCD_H_RES], LCD_H_RES * 2);
    spi_transaction_t t = { 0 };
    t.flags = SPI_TRANS_MODE_QIO;
    t.cmd = 0x32;
    t.addr = (y == 0) ? (0x2C << 8) : (0x3C << 8);
    t.tx_buffer = dma_line;
    t.length = LCD_H_RES * 16;
    spi_device_polling_transmit(spi, &t);
  }
}

// ================= FUNZIONI GRAFICHE VELOCI =================
inline void putPixel(int x, int y, uint16_t color) {
  if ((unsigned int)x < LCD_H_RES && (unsigned int)y < LCD_V_RES) {
    framebuffer[y * LCD_H_RES + x] = (color >> 8) | (color << 8);
  }
}

void fillRect(int x, int y, int w, int h, uint16_t color) {
  uint16_t sw = (color >> 8) | (color << 8);
  int x2 = min(LCD_H_RES, x + w);
  int y2 = min(LCD_V_RES, y + h);
  x = max(0, x);
  y = max(0, y);
  for (int py = y; py < y2; py++) {
    uint16_t *row = &framebuffer[py * LCD_H_RES];
    for (int px = x; px < x2; px++) row[px] = sw;
  }
}

void drawRect(int x, int y, int w, int h, uint16_t color) {
  fillRect(x, y, w, 1, color);
  fillRect(x, y + h - 1, w, 1, color);
  fillRect(x, y, 1, h, color);
  fillRect(x + w - 1, y, 1, h, color);
}

void fillCircle(int cx, int cy, int r, uint16_t color) {
  for (int dy = -r; dy <= r; dy++) {
    int dxMax = sqrt(r * r - dy * dy);
    fillRect(cx - dxMax, cy + dy, dxMax * 2 + 1, 1, color);
  }
}

void fillEllipse(int cx, int cy, int rx, int ry, uint16_t color) {
  if (rx <= 0 || ry <= 0) return;
  for (int dy = -ry; dy <= ry; dy++) {
    float normY = (float)dy / ry;
    int dxMax = rx * sqrt(max(0.0f, 1.0f - normY * normY));
    fillRect(cx - dxMax, cy + dy, dxMax * 2 + 1, 1, color);
  }
}

void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) {
  if (y0 > y1) {
    std::swap(y0, y1);
    std::swap(x0, x1);
  }
  if (y1 > y2) {
    std::swap(y1, y2);
    std::swap(x1, x2);
  }
  if (y0 > y1) {
    std::swap(y0, y1);
    std::swap(x0, x1);
  }

  int total_height = y2 - y0;
  if (total_height == 0) return;

  for (int i = 0; i < total_height; i++) {
    bool second_half = i > y1 - y0 || y1 == y0;
    int segment_height = second_half ? y2 - y1 : y1 - y0;
    float alpha = (float)i / total_height;
    float beta = (float)(i - (second_half ? y1 - y0 : 0)) / segment_height;
    int ax = x0 + (x2 - x0) * alpha;
    int bx = second_half ? x1 + (x2 - x1) * beta : x0 + (x1 - x0) * beta;
    if (ax > bx) std::swap(ax, bx);
    fillRect(ax, y0 + i, bx - ax + 1, 1, color);
  }
}

void disegnaCuore(int cx, int cy, uint16_t col) {
  fillCircle(cx - 3, cy - 2, 3, col);
  fillCircle(cx + 3, cy - 2, 3, col);
  fillTriangle(cx - 6, cy - 1, cx + 6, cy - 1, cx, cy + 6, col);
}

// ================= SALVATAGGIO IN FLASH (NVS) =================
void salvaProgressi() {
  prefs.begin("acquario", false);
  prefs.putBool("autofeed", autofeedAttivo);

  prefs.putUShort("p0_cC", pesci[0].colCorpo);
  prefs.putUShort("p0_cP", pesci[0].colPinne);
  prefs.putFloat("p0_sc", pesci[0].scala);
  prefs.putInt("p0_boc", pesci[0].bocconiMangiati);

  prefs.putUShort("p1_cC", pesci[1].colCorpo);
  prefs.putUShort("p1_cP", pesci[1].colPinne);
  prefs.putFloat("p1_sc", pesci[1].scala);
  prefs.putInt("p1_boc", pesci[1].bocconiMangiati);

  prefs.putBool("p2_att", pesci[2].attivo);
  prefs.putUShort("p2_cC", pesci[2].colCorpo);
  prefs.putUShort("p2_cP", pesci[2].colPinne);
  prefs.putFloat("p2_sc", pesci[2].scala);
  prefs.putInt("p2_boc", pesci[2].bocconiMangiati);
  prefs.end();
}

void caricaProgressi() {
  prefs.begin("acquario", true);
  autofeedAttivo = prefs.getBool("autofeed", true);

  pesci[0].colCorpo = prefs.getUShort("p0_cC", 0xFD20);
  pesci[0].colPinne = prefs.getUShort("p0_cP", 0xFFFF);
  pesci[0].scala = prefs.getFloat("p0_sc", 14.0f);
  pesci[0].bocconiMangiati = prefs.getInt("p0_boc", 0);

  pesci[1].colCorpo = prefs.getUShort("p1_cC", 0x07FF);
  pesci[1].colPinne = prefs.getUShort("p1_cP", 0x041F);
  pesci[1].scala = prefs.getFloat("p1_sc", 13.5f);
  pesci[1].bocconiMangiati = prefs.getInt("p1_boc", 0);

  pesci[2].attivo = prefs.getBool("p2_att", false);
  pesci[2].colCorpo = prefs.getUShort("p2_cC", pesci[0].colCorpo);
  pesci[2].colPinne = prefs.getUShort("p2_cP", pesci[1].colCorpo);
  pesci[2].scala = prefs.getFloat("p2_sc", 7.5f);
  pesci[2].bocconiMangiati = prefs.getInt("p2_boc", 0);
  prefs.end();
}
// ================= BATTERIA & BARRETTA FAME =================
void aggiornaBatteria() {
  uint32_t mv = analogReadMilliVolts(PIN_BAT_VOLT) * 2;
  if (mv >= 4150) percentualeBatteria = 100;
  else if (mv <= 3300) percentualeBatteria = 5;
  else percentualeBatteria = map(mv, 3300, 4150, 5, 100);
}
void disegnaBatteria() {
  int bx = LCD_H_RES - 28;
  int by = 4;
  drawRect(bx, by, 22, 10, 0x7BEF);
  fillRect(bx + 22, by + 3, 2, 4, 0x7BEF);
  uint16_t colBat = 0x07E0;
  if (percentualeBatteria < 25) colBat = 0xF800;
  else if (percentualeBatteria < 55) colBat = 0xFFE0;
  int fillW = map(percentualeBatteria, 0, 100, 1, 18);
  fillRect(bx + 2, by + 2, fillW, 6, colBat);
}
void lanciaCibo(int targetX = -1) {
  int aggiunti = 0;
  for (int i = 0; i < NUM_CIBO && aggiunti < 6; i++) {
    if (!cibo[i].attivo) {
      if (targetX >= 0) {
        cibo[i].x = constrain(targetX + random(-24, 25), 30, LCD_H_RES - 30);
      } else {
        cibo[i].x = random(50, LCD_H_RES - 50);
      }
      cibo[i].y = 18;
      cibo[i].vy = random(6, 11) / 10.0f;
      cibo[i].attivo = true;
      cibo[i].prenotatoDa = -1;
      aggiunti++;
    }
  }
}
void disegnaFameEAutofeed() {
  float maxFame = 0.0f;
  for (int i = 0; i < MAX_PESCI; i++) {
    if (pesci[i].attivo && pesci[i].fame > maxFame) {
      maxFame = pesci[i].fame;
    }
  }
  if (maxFame >= 95.0f && autofeedAttivo) {
    lanciaCibo(-1);
    return;
  }
  if (maxFame > 55.0f) {
    int sazieta = 100 - (int)maxFame;
    int bx = 8;
    int by = 5;
    drawRect(bx, by, 44, 7, 0x7BEF);
    uint16_t colBarra = (sazieta < 20) ? 0xF800 : 0xFD20;
    int fillW = map(constrain(sazieta, 0, 45), 0, 45, 2, 40);
    if (sazieta >= 20 || (millis() / 400) % 2 == 0) {
      fillRect(bx + 2, by + 2, fillW, 3, colBarra);
    }
  }
}
// ================= LOGICA CREATURE, RESET E VETRO =================
void lanciaBolle() {
  for (int i = 0; i < NUM_BOLLE; i++) {
    bolle[i].x = random(30, LCD_H_RES - 30);
    bolle[i].y = LCD_V_RES - 22 - random(0, 40);
    bolle[i].vel = random(12, 24) / 10.0f;
    bolle[i].raggio = random(2, 6);
    bolle[i].attiva = true;
  }
  for (int i = 0; i < MAX_PESCI; i++) {
    if (pesci[i].attivo) pesci[i].vx = pesci[i].dir * 3.4f;
  }
  polpo.vy = -1.8f;
  medusa.vy = -1.6f;
}
void initAcquario() {
  pesci[0].attivo = true;
  pesci[0].x = 120.0f;
  pesci[0].y = 85.0f;
  pesci[0].dir = 1;
  pesci[0].vx = 1.5f;
  pesci[0].vy = 0;
  pesci[0].fame = 25.0f;
  pesci[0].faseCoda = 0;
  pesci[0].prossimoCambio = millis() + 2000;
  pesci[1].attivo = true;
  pesci[1].x = 410.0f;
  pesci[1].y = 145.0f;
  pesci[1].dir = -1;
  pesci[1].vx = -1.4f;
  pesci[1].vy = 0;
  pesci[1].fame = 25.0f;
  pesci[1].faseCoda = 1.5f;
  pesci[1].prossimoCambio = millis() + 2500;
  pesci[2].attivo = false;
  pesci[2].x = 260.0f;
  pesci[2].y = 110.0f;
  pesci[2].dir = 1;
  pesci[2].vx = 2.0f;
  pesci[2].vy = 0;
  pesci[2].fame = 15.0f;
  pesci[2].faseCoda = 0;
  pesci[2].prossimoCambio = millis() + 1200;
  caricaProgressi();
  // Polpo a destra, Medusa a sinistra: partono ben separati
  polpo.x = 420.0f;
  polpo.y = 135.0f;
  polpo.vx = -0.6f;
  polpo.vy = -0.3f;
  polpo.faseTentacoli = 0;
  polpo.prossimoCambio = millis() + 2500;
  medusa.x = 140.0f;
  medusa.y = 65.0f;
  medusa.vx = 0.35f;
  medusa.vy = 0.0f;
  medusa.fase = 0.0f;
  granchio.x = 220.0f;
  granchio.dir = 1;
  granchio.faseChele = 0;
  for (int i = 0; i < NUM_BOLLE; i++) {
    bolle[i].x = random(20, LCD_H_RES - 20);
    bolle[i].y = random(30, LCD_V_RES - 20);
    bolle[i].vel = random(8, 18) / 10.0f;
    bolle[i].raggio = random(2, 5);
    bolle[i].attiva = (i < 8);
  }
  for (int i = 0; i < NUM_CIBO; i++) {
    cibo[i].attivo = false;
    cibo[i].prenotatoDa = -1;
  }
  for (int i = 0; i < MAX_MACCHIE; i++) macchie[i].attiva = false;
}
void resetVascaCasuale() {
  int idx0 = random(0, 7);
  int idx1 = (idx0 + random(1, 6)) % 7;
  pesci[0].attivo = true;
  pesci[0].x = 120.0f;
  pesci[0].y = 85.0f;
  pesci[0].dir = 1;
  pesci[0].colCorpo = paletteCorpo[idx0];
  pesci[0].colPinne = palettePinne[idx0];
  pesci[0].scala = 12.0f;
  pesci[0].bocconiMangiati = 0;
  pesci[0].fame = 15.0f;
  pesci[1].attivo = true;
  pesci[1].x = 410.0f;
  pesci[1].y = 140.0f;
  pesci[1].dir = -1;
  pesci[1].colCorpo = paletteCorpo[idx1];
  pesci[1].colPinne = palettePinne[idx1];
  pesci[1].scala = 11.5f;
  pesci[1].bocconiMangiati = 0;
  pesci[1].fame = 15.0f;
  pesci[2].attivo = false;
  pesci[2].scala = 7.5f;
  pesci[2].bocconiMangiati = 0;
  for (int i = 0; i < MAX_MACCHIE; i++) macchie[i].attiva = false;
  for (int i = 0; i < NUM_CIBO; i++) {
    cibo[i].attivo = false;
    cibo[i].prenotatoDa = -1;
  }
  salvaProgressi();
  lanciaBolle();
}
void controllaNascitaPiccolo() {
  if (pesci[2].attivo) return;
  if (pesci[0].bocconiMangiati >= 12 && pesci[1].bocconiMangiati >= 12) {
    pesci[2].attivo = true;
    pesci[2].x = (pesci[0].x + pesci[1].x) * 0.5f;
    pesci[2].y = (pesci[0].y + pesci[1].y) * 0.5f;
    pesci[2].colCorpo = pesci[0].colCorpo;
    pesci[2].colPinne = pesci[1].colCorpo;
    pesci[2].scala = 7.5f;
    pesci[2].bocconiMangiati = 0;
    tempoNascita = millis();
    nascitaX = pesci[2].x;
    nascitaY = pesci[2].y;
    salvaProgressi();
  }
}
void aggiungiMacchiaAlga() {
  for (int i = 0; i < MAX_MACCHIE; i++) {
    if (!macchie[i].attiva) {
      macchie[i].x = random(30, LCD_H_RES - 30);
      macchie[i].y = random(30, LCD_V_RES - 30);
      macchie[i].r = random(8, 16);
      macchie[i].attiva = true;
      break;
    }
  }
}
void pulisciZonaVetro(int cx, int cy, int raggioSponge = 45) {
  for (int i = 0; i < MAX_MACCHIE; i++) {
    if (macchie[i].attiva) {
      int dx = macchie[i].x - cx;
      int dy = macchie[i].y - cy;
      if ((dx * dx + dy * dy) <= (raggioSponge * raggioSponge)) {
        macchie[i].attiva = false;
      }
    }
  }
}
void impostaLuce(bool accesa) {
  luceAccesa = accesa;
  lcd_set_brightness(luceAccesa ? 0xFF : 0x35);
}
void disegnaAmbiente() {
  memset(framebuffer, 0, LCD_H_RES * LCD_V_RES * 2);
  for (int i = 0; i < MAX_MACCHIE; i++) {
    if (macchie[i].attiva) {
      fillCircle(macchie[i].x, macchie[i].y, macchie[i].r, C_ALGA_VETRO);
      fillCircle(macchie[i].x + 4, macchie[i].y - 3, macchie[i].r / 2, 0x0A60);
    }
  }
  for (int x = 60; x < LCD_H_RES - 35; x += 2) {
    int yOnda = 14 + sin((x * 0.04f) + tempoOnde) * 2;
    putPixel(x, yOnda, C_ACQUA_SUP);
    putPixel(x + 1, yOnda, C_ACQUA_SUP);
  }
  for (int x = 0; x < LCD_H_RES; x++) {
    int hSabbia = 16 + sin(x * 0.025f) * 4;
    fillRect(x, LCD_V_RES - hSabbia, 1, hSabbia, C_SABBIA);
  }
  fillEllipse(85, LCD_V_RES - 16, 14, 6, C_SABBIA_SCURA);
  fillEllipse(102, LCD_V_RES - 14, 9, 5, 0x7BEF);
  fillEllipse(420, LCD_V_RES - 15, 16, 7, C_SABBIA_SCURA);
  int posAlghe[4] = { 55, 175, 345, 475 };
  int altAlghe[4] = { 75, 55, 85, 65 };
  for (int a = 0; a < 4; a++) {
    int baseX = posAlghe[a];
    int baseY = LCD_V_RES - 15;
    for (int h = 0; h < altAlghe[a]; h += 3) {
      int sway = sin(tempoOnde * 1.4f + h * 0.08f + a) * (h * 0.14f);
      uint16_t col = (a % 2 == 0) ? C_ALGA_1 : C_ALGA_2;
      fillCircle(baseX + sway, baseY - h, 3, col);
    }
  }
}
void aggiornaEDisegnaPolpo() {
  unsigned long adesso = millis();
  if (adesso > polpo.prossimoCambio) {
    polpo.vx = random(-9, 10) / 10.0f;
    polpo.vy = random(-8, 7) / 10.0f;
    polpo.prossimoCambio = adesso + random(2000, 4500);
  }
  // Repulsione morbida dalla medusa così non si sovrappongono mai al centro
  float dxM = polpo.x - medusa.x;
  float dyM = polpo.y - medusa.y;
  float distM = sqrt(dxM * dxM + dyM * dyM);
  if (distM > 0.1f && distM < 95.0f) {
    polpo.vx += (dxM / distM) * 0.06f;
    polpo.vy += (dyM / distM) * 0.05f;
  }
  float modLuce = luceAccesa ? 1.0f : 0.4f;
  polpo.faseTentacoli += 0.14f * modLuce;
  float spinta = sin(polpo.faseTentacoli);
  polpo.x += polpo.vx * modLuce;
  polpo.y += (polpo.vy - (spinta > 0.7f ? 0.6f : 0.0f)) * modLuce;
  if (polpo.x < 55) {
    polpo.x = 55;
    polpo.vx = fabs(polpo.vx);
  }
  if (polpo.x > LCD_H_RES - 55) {
    polpo.x = LCD_H_RES - 55;
    polpo.vx = -fabs(polpo.vx);
  }
  if (polpo.y < 48) {
    polpo.y = 48;
    polpo.vy = fabs(polpo.vy);
  }
  if (polpo.y > LCD_V_RES - 65) {
    polpo.y = LCD_V_RES - 65;
    polpo.vy = -fabs(polpo.vy);
  }
  int px = (int)polpo.x;
  int py = (int)polpo.y;
  int offsetTentacoli[6] = { -13, -8, -3, 3, 8, 13 };
  for (int t = 0; t < 6; t++) {
    int startX = px + offsetTentacoli[t];
    int startY = py + 8;
    for (int seg = 0; seg < 22; seg += 2) {
      float onda = sin(polpo.faseTentacoli * 1.3f - seg * 0.22f + t * 0.8f) * (seg * 0.35f);
      int spessore = (seg < 12) ? 3 : 2;
      fillCircle(startX + (int)onda, startY + seg, spessore, (t % 2 == 0) ? C_POLPO : C_POLPO_SCURO);
    }
  }
  int rxTesta = 17 - (int)(spinta * 2);
  int ryTesta = 19 + (int)(spinta * 2);
  fillCircle(px, py - 6, rxTesta, C_POLPO);
  fillEllipse(px, py + 4, rxTesta + 2, 10, C_POLPO);
  fillCircle(px - 6, py - 12, 4, 0x87FF);
  fillCircle(px - 7, py + 2, 5, 0xFFFF);
  fillCircle(px + 7, py + 2, 5, 0xFFFF);
  int lookX = (polpo.vx > 0.1f) ? 1 : ((polpo.vx < -0.1f) ? -1 : 0);
  fillCircle(px - 7 + lookX, py + 2, 2, C_NERO);
  fillCircle(px + 7 + lookX, py + 2, 2, C_NERO);
  putPixel(px - 2, py + 7, C_NERO);
  putPixel(px - 1, py + 8, C_NERO);
  putPixel(px, py + 8, C_NERO);
  putPixel(px + 1, py + 8, C_NERO);
  putPixel(px + 2, py + 7, C_NERO);
}
void aggiornaEDisegnaMedusa() {
  float modLuce = luceAccesa ? 1.0f : 0.45f;
  medusa.fase += 0.09f * modLuce;
  float pulso = sin(medusa.fase);
  if (pulso > 0.65f) medusa.vy -= 0.09f * modLuce;
  else medusa.vy += 0.022f * modLuce;
  // Repulsione morbida dal polpo per mantenere le distanze
  float dxP = medusa.x - polpo.x;
  float dyP = medusa.y - polpo.y;
  float distP = sqrt(dxP * dxP + dyP * dyP);
  if (distP > 0.1f && distP < 95.0f) {
    medusa.vx += (dxP / distP) * 0.06f;
    medusa.vy += (dyP / distP) * 0.05f;
  }
  medusa.vy *= 0.94f;
  medusa.vx += sin(medusa.fase * 0.4f) * 0.015f;
  medusa.vx *= 0.96f;
  medusa.x += medusa.vx;
  medusa.y += medusa.vy;
  if (medusa.x < 45) {
    medusa.x = 45;
    medusa.vx = fabs(medusa.vx);
  }
  if (medusa.x > LCD_H_RES - 45) {
    medusa.x = LCD_H_RES - 45;
    medusa.vx = -fabs(medusa.vx);
  }
  if (medusa.y < 36) {
    medusa.y = 36;
    medusa.vy = 0.2f;
  }
  if (medusa.y > LCD_V_RES - 65) {
    medusa.y = LCD_V_RES - 65;
    medusa.vy = -0.6f;
  }
  int mx = (int)medusa.x;
  int my = (int)medusa.y;
  int rx = 14 - (int)(pulso * 3.0f);
  int ry = 10 + (int)(pulso * 2.5f);
  int offsetFili[5] = { -8, -4, 0, 4, 8 };
  for (int f = 0; f < 5; f++) {
    int lunghezza = (f == 2) ? 24 : ((f % 2 == 0) ? 20 : 16);
    for (int s = 0; s < lunghezza; s += 2) {
      int ondaX = sin(medusa.fase * 1.4f - s * 0.25f + f) * (s * 0.22f);
      uint16_t colFilo = (f % 2 == 0) ? C_MEDUSA_BORDO : C_MEDUSA_CORPO;
      putPixel(mx + offsetFili[f] + ondaX, my + 2 + s, colFilo);
      if (s < 10) putPixel(mx + offsetFili[f] + ondaX + 1, my + 2 + s, colFilo);
    }
  }
  for (int dy = -ry; dy <= 1; dy++) {
    float normY = (float)dy / ry;
    int dxMax = rx * sqrt(max(0.0f, 1.0f - normY * normY));
    fillRect(mx - dxMax, my + dy, dxMax * 2 + 1, 1, C_MEDUSA_CORPO);
  }
  fillRect(mx - rx, my + 1, rx * 2 + 1, 2, C_MEDUSA_BORDO);
  fillEllipse(mx - 4, my - (ry / 2), 3, 2, 0xFFFF);
}
void aggiornaEDisegnaGranchio() {
  float modLuce = luceAccesa ? 1.0f : 0.3f;
  granchio.x += granchio.dir * 0.55f * modLuce;
  granchio.faseChele += 0.18f * modLuce;
  if (granchio.x < 125) {
    granchio.x = 125;
    granchio.dir = 1;
  }
  if (granchio.x > 395) {
    granchio.x = 395;
    granchio.dir = -1;
  }
  int gx = (int)granchio.x;
  int gy = LCD_V_RES - 19;
  int stepZampa = sin(granchio.faseChele * 2.0f) * 2;
  fillRect(gx - 13, gy + 2 + stepZampa, 4, 4, C_GRANCHIO);
  fillRect(gx - 11, gy + 4 - stepZampa, 4, 4, C_GRANCHIO);
  fillRect(gx + 9, gy + 2 - stepZampa, 4, 4, C_GRANCHIO);
  fillRect(gx + 7, gy + 4 + stepZampa, 4, 4, C_GRANCHIO);
  int alzataChela = sin(granchio.faseChele) * 3;
  fillCircle(gx - 12, gy - 6 + alzataChela, 4, C_GRANCHIO);
  fillCircle(gx + 12, gy - 6 - alzataChela, 4, C_GRANCHIO);
  fillEllipse(gx, gy, 10, 6, C_GRANCHIO);
  fillRect(gx - 5, gy - 8, 2, 4, C_GRANCHIO);
  fillRect(gx + 3, gy - 8, 2, 4, C_GRANCHIO);
  fillCircle(gx - 4, gy - 9, 2, 0xFFFF);
  fillCircle(gx + 4, gy - 9, 2, 0xFFFF);
  putPixel(gx - 4, gy - 9, C_NERO);
  putPixel(gx + 4, gy - 9, C_NERO);
}
void aggiornaEDisegnaPesci() {
  unsigned long adesso = millis();
  float modLuce = luceAccesa ? 1.0f : 0.35f;
  // Azzera prenotazioni cibo non più valide (es. cibo mangiato o pesce non attivo)
  for (int c = 0; c < NUM_CIBO; c++) {
    if (!cibo[c].attivo) cibo[c].prenotatoDa = -1;
    else if (cibo[c].prenotatoDa >= 0 && !pesci[cibo[c].prenotatoDa].attivo) cibo[c].prenotatoDa = -1;
  }
  // Ruota l'ordine di scelta del cibo a ogni frame così nessuno monopolizza la vasca!
  turnoSceltaCibo = (turnoSceltaCibo + 1) % MAX_PESCI;
  for (int k = 0; k < MAX_PESCI; k++) {
    int i = (k + turnoSceltaCibo) % MAX_PESCI;
    if (!pesci[i].attivo) continue;
    Pesce &p = pesci[i];
    if (p.fame < 100.0f) p.fame += 0.012f;
    // 1. Controlla se questo pesce ha già una briciola prenotata attiva
    int ciboTarget = -1;
    float minDist = 99999.0f;
    for (int c = 0; c < NUM_CIBO; c++) {
      if (cibo[c].attivo && cibo[c].prenotatoDa == i) {
        float dx = cibo[c].x - p.x;
        float dy = cibo[c].y - p.y;
        minDist = sqrt(dx * dx + dy * dy);
        ciboTarget = c;
        break;
      }
    }
    // 2. Se non ha una briciola prenotata, cerca tra quelle LIBERE (prenotatoDa == -1)
    if (ciboTarget == -1) {
      for (int c = 0; c < NUM_CIBO; c++) {
        if (cibo[c].attivo && cibo[c].prenotatoDa == -1) {
          float dx = cibo[c].x - p.x;
          float dy = cibo[c].y - p.y;
          float d = sqrt(dx * dx + dy * dy);
          if (d < minDist) {
            minDist = d;
            ciboTarget = c;
          }
        }
      }
      if (ciboTarget != -1) {
        cibo[ciboTarget].prenotatoDa = i;  // Prenota questa briciola!
      }
    }
    // 3. Fallback: se ci sono più pesci che briciole rimaste, punta comunque alla più vicina
    if (ciboTarget == -1) {
      for (int c = 0; c < NUM_CIBO; c++) {
        if (cibo[c].attivo) {
          float dx = cibo[c].x - p.x;
          float dy = cibo[c].y - p.y;
          float d = sqrt(dx * dx + dy * dy);
          if (d < minDist) {
            minDist = d;
            ciboTarget = c;
          }
        }
      }
    }
    if (ciboTarget != -1) {
      float dx = cibo[ciboTarget].x - p.x;
      float dy = cibo[ciboTarget].y - p.y;
      p.dir = (dx >= 0) ? 1 : -1;
      float ang = atan2(dy, dx);
      float velCaccia = (i == 2) ? 3.2f : ((p.fame > 50.0f) ? 3.0f : 2.5f);
      p.vx = cos(ang) * velCaccia;
      p.vy = sin(ang) * (velCaccia * 0.8f);
      if (minDist < p.scala + 6) {
        cibo[ciboTarget].attivo = false;
        cibo[ciboTarget].prenotatoDa = -1;
        p.fame = max(0.0f, p.fame - 35.0f);
        p.bocconiMangiati++;
        float scalaMax = (i == 2) ? 14.0f : 21.0f;
        if (p.bocconiMangiati % 3 == 0 && p.scala < scalaMax) {
          p.scala += 1.0f;
        }
        controllaNascitaPiccolo();
        p.vx = p.dir * 1.6f;
        p.vy = 0;
      }
    } else {
      if (adesso > p.prossimoCambio) {
        if (random(0, 10) < 3) p.dir = -p.dir;
        float fattoreFame = (p.fame > 75.0f) ? 0.65f : 1.0f;
        float bonusCucciolo = (i == 2) ? 1.25f : 1.0f;
        float velBase = (random(10, 21) / 10.0f) * fattoreFame * bonusCucciolo * modLuce;
        p.vx = p.dir * velBase;
        p.vy = (p.fame > 75.0f) ? 0.35f : ((random(-8, 9) / 10.0f) * modLuce);
        p.prossimoCambio = adesso + random(1500, 4000);
      }
      if (fabs(p.vx) > 2.2f) p.vx *= 0.96f;
    }
    // Separazione dagli altri pesci
    for (int j = 0; j < MAX_PESCI; j++) {
      if (i == j || !pesci[j].attivo) continue;
      float dx = p.x - pesci[j].x;
      float dy = p.y - pesci[j].y;
      float dist = sqrt(dx * dx + dy * dy);
      float distMinima = (p.scala + pesci[j].scala) * 1.75f;
      if (dist > 0.1f && dist < distMinima) {
        p.vx += (dx / dist) * 0.28f;
        p.vy += (dy / dist) * 0.28f;
      }
    }
    // Leggera repulsione da Polpo e Medusa per evitare affollamenti al centro
    float dxPol = p.x - polpo.x;
    float dyPol = p.y - polpo.y;
    float distPol = sqrt(dxPol * dxPol + dyPol * dyPol);
    if (distPol > 0.1f && distPol < 48.0f) {
      p.vx += (dxPol / distPol) * 0.15f;
      p.vy += (dyPol / distPol) * 0.15f;
    }
    float dxMed = p.x - medusa.x;
    float dyMed = p.y - medusa.y;
    float distMed = sqrt(dxMed * dxMed + dyMed * dyMed);
    if (distMed > 0.1f && distMed < 42.0f) {
      p.vx += (dxMed / distMed) * 0.15f;
      p.vy += (dyMed / distMed) * 0.15f;
    }
    p.x += p.vx;
    p.y += p.vy;
    if (p.x < 35) {
      p.x = 35;
      p.dir = 1;
      p.vx = fabs(p.vx);
    }
    if (p.x > LCD_H_RES - 35) {
      p.x = LCD_H_RES - 35;
      p.dir = -1;
      p.vx = -fabs(p.vx);
    }
    if (p.y < 32) {
      p.y = 32;
      p.vy = fabs(p.vy);
    }
    if (p.y > LCD_V_RES - 34) {
      p.y = LCD_V_RES - 34;
      p.vy = -fabs(p.vy);
    }
  }
  // Disegno ordinato dei pesci
  for (int i = 0; i < MAX_PESCI; i++) {
    if (!pesci[i].attivo) continue;
    Pesce &p = pesci[i];
    p.faseCoda += (0.25f + fabs(p.vx) * 0.12f) * modLuce;
    int rx = (int)p.scala;
    int ry = max(4, (int)(p.scala * 0.62f));
    int oscCoda = sin(p.faseCoda) * max(2, (int)(rx * 0.35f));
    int cx = (int)p.x;
    int cy = (int)p.y;
    int codaX = cx - p.dir * rx;
    int puntaCodaX = cx - p.dir * (rx + max(5, (int)(rx * 0.75f)));
    fillTriangle(codaX, cy, puntaCodaX, cy - ry + oscCoda, puntaCodaX, cy + ry + oscCoda, p.colPinne);
    fillTriangle(cx - p.dir * 2, cy - ry + 1, cx - p.dir * (int)(rx * 0.6f), cy - ry - 4, cx + p.dir * 3, cy - ry + 1, p.colPinne);
    fillTriangle(cx, cy + ry - 1, cx - p.dir * 5, cy + ry + 4, cx + p.dir * 3, cy + ry - 1, p.colPinne);
    fillEllipse(cx, cy, rx, ry, p.colCorpo);
    int largStriscia = (rx < 10) ? 2 : 4;
    fillRect(cx - (largStriscia / 2), cy - ry + 2, largStriscia, max(2, ry * 2 - 4), p.colPinne);
    int occhioX = cx + p.dir * (int)(rx * 0.55f);
    int occhioY = cy - (int)(ry * 0.2f);
    int rOcchio = max(2, rx / 4);
    fillCircle(occhioX, occhioY, rOcchio, 0xFFFF);
    fillCircle(occhioX + (p.dir > 0 ? 1 : -1), occhioY, max(1, rOcchio / 2), C_NERO);
  }
  if (tempoNascita > 0 && (adesso - tempoNascita < 3500)) {
    int dy = (adesso - tempoNascita) / 45;
    disegnaCuore((int)nascitaX - 18, (int)nascitaY - 15 - dy, C_CUORE);
    disegnaCuore((int)nascitaX + 18, (int)nascitaY - 22 - dy, C_CUORE);
    disegnaCuore((int)nascitaX, (int)nascitaY - 32 - dy, 0xF800);
  }
}
void aggiornaEDisegnaCiboEBolle() {
  for (int i = 0; i < NUM_CIBO; i++) {
    if (cibo[i].attivo) {
      cibo[i].y += cibo[i].vy;
      cibo[i].x += sin(cibo[i].y * 0.15f) * 0.4f;
      if (cibo[i].y >= LCD_V_RES - 18) {
        cibo[i].attivo = false;
        cibo[i].prenotatoDa = -1;
      } else {
        fillCircle((int)cibo[i].x, (int)cibo[i].y, 3, C_CIBO);
      }
    }
  }
  for (int i = 0; i < NUM_BOLLE; i++) {
    if (bolle[i].attiva) {
      bolle[i].y -= bolle[i].vel;
      bolle[i].x += sin(bolle[i].y * 0.1f + i) * 0.5f;
      if (bolle[i].y < 18) {
        if (i < 6) {
          bolle[i].y = LCD_V_RES - 20;
          bolle[i].x = random(30, LCD_H_RES - 30);
        } else {
          bolle[i].attiva = false;
        }
      } else {
        int bx = (int)bolle[i].x;
        int by = (int)bolle[i].y;
        int r = bolle[i].raggio;
        for (int a = 0; a < 360; a += 20) {
          float rad = a * 0.0174533f;
          putPixel(bx + cos(rad) * r, by + sin(rad) * r, C_BOLLA);
        }
      }
    }
  }
}

// ================= INTERFACCIA WEB LIVE CANVAS (192.168.1.20) =================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="it">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no">
<title>Mini Acquario S3 Live</title>
<style>
  body { background:#0a0e17; color:#fff; font-family:sans-serif; text-align:center; margin:0; padding:10px; touch-action:none; }
  h2 { color:#00e5ff; margin:4px 0 8px; font-size:1.25rem; }
  .hint { color:#8899aa; font-size:0.82rem; margin-bottom:8px; }
  #tankCanvas {
    width: 100%; max-width: 536px; height: auto; aspect-ratio: 536 / 240;
    background: #000000; border: 2px solid #00e5ff; border-radius: 12px;
    display: block; margin: 0 auto 12px; box-shadow: 0 0 18px rgba(0,229,255,0.22);
  }
  .btns { display:grid; grid-template-columns: 1fr 1fr 1fr; gap:8px; max-width:536px; margin:0 auto 8px; }
  .btns2 { display:grid; grid-template-columns: 1fr 1fr; gap:8px; max-width:536px; margin:0 auto 12px; }
  button {
    background:#162238; color:#fff; border:1px solid #2b4166; border-radius:10px;
    padding:11px 6px; font-size:0.9rem; font-weight:bold; cursor:pointer;
  }
  button:active { background:#00e5ff; color:#000; }
  .btn-danger { border-color:#7f1d1d; background:#2a1215; color:#fca5a5; }
  .stats {
    max-width:536px; margin:0 auto; background:#111827; border-radius:10px;
    padding:9px 12px; font-size:0.88rem; color:#cbd5e1; text-align:left;
  }
  .row { display:flex; justify-content:space-between; padding:4px 0; border-bottom:1px solid #1f2937; }
  .row:last-child { border:none; }
</style>
</head>
<body>
  <h2>🐠 Mini Acquario AMOLED Live</h2>
  <div class="hint">Tocca un punto per lanciare cibo • Striscia il dito per pulire le alghe</div>
  <canvas id="tankCanvas" width="536" height="240"></canvas>
  <div class="btns">
    <button onclick="cmd('/bolle')">🫧 Bollicine</button>
    <button onclick="cmd('/luce')">💡 Luce</button>
    <button onclick="cmd('/pulisci_tutto')">🧽 Pulisci</button>
    <button id="btnLive" onclick="toggleLive()" style="margin-bottom:8px; padding:6px 14px; font-size:0.82rem;">👁️ Live View: ON</button>
  </div>
  <div class="btns2">
    <button id="btnAuto" onclick="cmd('/autofeed')">🤖 Autofeed: ON</button>
    <button class="btn-danger" onclick="confermaReset()">🔄 Reset Vasca</button>
  </div>
  <div class="stats" id="stats">Connessione all'acquario...</div>

<script>
const cvs = document.getElementById('tankCanvas');
const ctx = cvs.getContext('2d');
let isDragging = false;
let lastClean = 0;
let liveData = null;
let fxList = [];
let liveEnabled = true;

function toggleLive() {
  liveEnabled = !liveEnabled;
  document.getElementById('btnLive').innerText = liveEnabled ? '👁️ Live View: ON' : '👁️ Live View: OFF';
  if (!liveEnabled) liveData = null; // Svuota il canvas lasciando solo il touchpad nero
}

function getCoords(e) {
  const rect = cvs.getBoundingClientRect();
  const clientX = e.touches ? e.touches[0].clientX : e.clientX;
  const clientY = e.touches ? e.touches[0].clientY : e.clientY;
  const lcdX = Math.round(((clientX - rect.left) / rect.width) * 536);
  const lcdY = Math.round(((clientY - rect.top) / rect.height) * 240);
  return { lcdX, lcdY };
}

cvs.addEventListener('pointerdown', (e) => {
  isDragging = true;
  const c = getCoords(e);
  fxList.push({ x: c.lcdX, y: c.lcdY, r: 4, col: '#ffaa00', life: 1.0 });
  fetch(`/feed?x=${c.lcdX}`);
});

cvs.addEventListener('pointermove', (e) => {
  if (!isDragging) return;
  const now = Date.now();
  if (now - lastClean < 70) return;
  lastClean = now;
  const c = getCoords(e);
  fxList.push({ x: c.lcdX, y: c.lcdY, r: 16, col: '#00ffb4', life: 1.0 });
  fetch(`/clean?x=${c.lcdX}&y=${c.lcdY}`);
});

window.addEventListener('pointerup', () => { isDragging = false; });

function cmd(url) { fetch(url); }

function confermaReset() {
  if (confirm('Vuoi ricominciare con due nuovi pesci dai colori casuali?')) {
    cmd('/reset');
  }
}

function renderLive() {
  ctx.fillStyle = '#000000';
  ctx.fillRect(0, 0, 536, 240);

  const t = Date.now() * 0.004;

  // Sabbia sul fondo
  ctx.fillStyle = '#c89648';
  ctx.fillRect(0, 224, 536, 16);

  // Alghe fisse
  const alghePos = [55, 175, 345, 475]; 
  const algheAlt = [75, 55, 85, 65];
  alghePos.forEach((ax, idx) => {
    ctx.strokeStyle = idx % 2 === 0 ? '#00bb00' : '#007a00';
    ctx.lineWidth = 5;
    ctx.lineCap = 'round';
    ctx.beginPath();
    ctx.moveTo(ax, 225);
    ctx.quadraticCurveTo(ax + Math.sin(t + idx) * 10, 225 - algheAlt[idx] / 2, ax + Math.sin(t * 1.3 + idx) * 12, 225 - algheAlt[idx]);
    ctx.stroke();
  });

  // Superficie acqua
  ctx.strokeStyle = '#0077ff';
  ctx.lineWidth = 2;
  ctx.beginPath();
  for (let x = 0; x <= 536; x += 12) {
    const y = 14 + Math.sin(x * 0.04 + t) * 2;
    if (x === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
  }
  ctx.stroke();

  if (liveData) {
    // Macchie di alga sul vetro
    liveData.macchie.forEach(m => {
      ctx.fillStyle = 'rgba(20, 145, 35, 0.55)';
      ctx.beginPath();
      ctx.arc(m[0], m[1], m[2], 0, Math.PI * 2);
      ctx.fill();
    });

    // Granchio
    ctx.fillStyle = '#ff2222';
    ctx.beginPath();
    ctx.ellipse(liveData.granchio, 220, 10, 6, 0, 0, Math.PI * 2);
    ctx.fill();

    // Polpo verde smeraldo
    const px = liveData.polpo[0], py = liveData.polpo[1];
    ctx.strokeStyle = '#00b36b';
    ctx.lineWidth = 3;
    [-12, -6, 0, 6, 12].forEach((ox, idx) => {
      ctx.beginPath();
      ctx.moveTo(px + ox, py + 8);
      ctx.quadraticCurveTo(px + ox + Math.sin(t * 2 + idx) * 6, py + 18, px + ox - Math.sin(t * 2 + idx) * 5, py + 28);
      ctx.stroke();
    });
    ctx.fillStyle = '#00ff95';
    ctx.beginPath();
    ctx.arc(px, py - 4, 15, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#fff';
    ctx.fillRect(px - 8, py, 4, 4);
    ctx.fillRect(px + 4, py, 4, 4);

    // Medusa rosa/ciano
    const mx = liveData.medusa[0], my = liveData.medusa[1];
    ctx.strokeStyle = '#80ffff';
    ctx.lineWidth = 1.5;
    [-7, -2, 3, 8].forEach((ox, idx) => {
      ctx.beginPath();
      ctx.moveTo(mx + ox, my + 2);
      ctx.lineTo(mx + ox + Math.sin(t * 2.5 + idx) * 4, my + 22);
      ctx.stroke();
    });
    ctx.fillStyle = '#ff00ff';
    ctx.beginPath();
    ctx.arc(mx, my + 2, 13, Math.PI, 0);
    ctx.fill();

    // Cibo
    ctx.fillStyle = '#ffa500';
    liveData.cibo.forEach(c => {
      ctx.beginPath();
      ctx.arc(c[0], c[1], 3, 0, Math.PI * 2);
      ctx.fill();
    });

    // Pesci
    liveData.pesci.forEach(p => {
      const rx = p.sc, ry = p.sc * 0.62;
      ctx.fillStyle = p.cP;
      ctx.beginPath();
      ctx.moveTo(p.x - p.dir * rx, p.y);
      ctx.lineTo(p.x - p.dir * (rx * 1.75), p.y - ry);
      ctx.lineTo(p.x - p.dir * (rx * 1.75), p.y + ry);
      ctx.closePath();
      ctx.fill();

      ctx.fillStyle = p.cC;
      ctx.beginPath();
      ctx.ellipse(p.x, p.y, rx, ry, 0, 0, Math.PI * 2);
      ctx.fill();

      ctx.fillStyle = '#fff';
      ctx.beginPath();
      ctx.arc(p.x + p.dir * rx * 0.5, p.y - ry * 0.2, Math.max(2, rx * 0.25), 0, Math.PI * 2);
      ctx.fill();
      ctx.fillStyle = '#000';
      ctx.beginPath();
      ctx.arc(p.x + p.dir * rx * 0.55, p.y - ry * 0.2, Math.max(1, rx * 0.12), 0, Math.PI * 2);
      ctx.fill();
    });

    // Effetto notte
    if (!liveData.luce) {
      ctx.fillStyle = 'rgba(0, 0, 20, 0.55)';
      ctx.fillRect(0, 0, 536, 240);
    }
  }

  fxList.forEach(fx => {
    ctx.strokeStyle = fx.col;
    ctx.globalAlpha = fx.life;
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.arc(fx.x, fx.y, fx.r, 0, Math.PI * 2);
    ctx.stroke();
    fx.r += 1.5;
    fx.life -= 0.06;
  });
  ctx.globalAlpha = 1.0;
  fxList = fxList.filter(fx => fx.life > 0);

  requestAnimationFrame(renderLive);
}

function pollLive() {
  fetch('/live').then(r => r.json()).then(d => {
    liveData = d;
    document.getElementById('btnAuto').innerText = d.autofeed ? '🤖 Autofeed: ON' : '🤖 Autofeed: OFF';
    document.getElementById('stats').innerHTML =
      `<div class="row"><span>🐟 Pesce 1:</span><span>Taglia ${d.pesci[0].sc} • Fame ${d.pesci[0].fame}%</span></div>` +
      `<div class="row"><span>🐠 Pesce 2:</span><span>Taglia ${d.pesci[1].sc} • Fame ${d.pesci[1].fame}%</span></div>` +
      `<div class="row"><span>🐣 Pesciolino:</span><span>${d.pesci.length > 2 ? 'Nato! (Taglia ' + d.pesci[2].sc + ')' : 'In attesa (' + d.b0 + '/12 & ' + d.b1 + '/12 bocconi)'}</span></div>` +
      `<div class="row"><span>🌿 Alghe sul vetro:</span><span>${d.macchie.length} macchie • 💡 Luce: ${d.luce ? 'ON' : 'Notte'}</span></div>`;
  }).catch(()=>{}).finally(() => setTimeout(pollLive, liveEnabled ? 100 : 2000));
}

renderLive();
pollLive();
</script>
</body>
</html>
)rawliteral";

void setupWebServer() {
  server.on("/", []() {
    server.send_P(200, "text/html", INDEX_HTML);
  });

  server.on("/feed", []() {
    int x = server.hasArg("x") ? server.arg("x").toInt() : -1;
    lanciaCibo(x);
    server.send(200, "text/plain", "OK");
  });

  server.on("/clean", []() {
    if (server.hasArg("x") && server.hasArg("y")) {
      pulisciZonaVetro(server.arg("x").toInt(), server.arg("y").toInt(), 48);
    }
    server.send(200, "text/plain", "OK");
  });

  server.on("/pulisci_tutto", []() {
    for (int i = 0; i < MAX_MACCHIE; i++) macchie[i].attiva = false;
    server.send(200, "text/plain", "OK");
  });

  server.on("/bolle", []() {
    lanciaBolle();
    server.send(200, "text/plain", "OK");
  });

  server.on("/luce", []() {
    impostaLuce(!luceAccesa);
    server.send(200, "text/plain", "OK");
  });

  server.on("/autofeed", []() {
    autofeedAttivo = !autofeedAttivo;
    salvaProgressi();
    server.send(200, "text/plain", "OK");
  });

  server.on("/reset", []() {
    resetVascaCasuale();
    server.send(200, "text/plain", "OK");
  });

  server.on("/live", []() {
    String json = "{\"pesci\":[";
    bool primoP = true;
    for (int i = 0; i < MAX_PESCI; i++) {
      if (!pesci[i].attivo) continue;
      if (!primoP) json += ",";
      primoP = false;
      json += "{\"x\":" + String((int)pesci[i].x) + ",\"y\":" + String((int)pesci[i].y) + ",\"dir\":" + String(pesci[i].dir) + ",\"sc\":" + String((int)pesci[i].scala) + ",\"fame\":" + String((int)pesci[i].fame) + ",\"cC\":\"" + rgb565ToHex(pesci[i].colCorpo) + "\"" + ",\"cP\":\"" + rgb565ToHex(pesci[i].colPinne) + "\"}";
    }
    json += "],\"polpo\":[" + String((int)polpo.x) + "," + String((int)polpo.y) + "],";
    json += "\"medusa\":[" + String((int)medusa.x) + "," + String((int)medusa.y) + "],";
    json += "\"granchio\":" + String((int)granchio.x) + ",";

    json += "\"cibo\":[";
    bool primoC = true;
    for (int i = 0; i < NUM_CIBO; i++) {
      if (!cibo[i].attivo) continue;
      if (!primoC) json += ",";
      primoC = false;
      json += "[" + String((int)cibo[i].x) + "," + String((int)cibo[i].y) + "]";
    }
    json += "],\"macchie\":[";
    bool primoM = true;
    for (int i = 0; i < MAX_MACCHIE; i++) {
      if (!macchie[i].attiva) continue;
      if (!primoM) json += ",";
      primoM = false;
      json += "[" + String(macchie[i].x) + "," + String(macchie[i].y) + "," + String(macchie[i].r) + "]";
    }
    json += "],\"b0\":" + String(pesci[0].bocconiMangiati) + ",\"b1\":" + String(pesci[1].bocconiMangiati) + ",\"luce\":" + String(luceAccesa ? "true" : "false") + ",\"autofeed\":" + String(autofeedAttivo ? "true" : "false") + "}";
    server.send(200, "application/json", json);
  });

  server.begin();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUTTON_1, INPUT_PULLUP);
  pinMode(PIN_BUTTON_2, INPUT_PULLUP);
  pinMode(PIN_BAT_VOLT, INPUT);
  framebuffer = (uint16_t *)heap_caps_malloc(LCD_H_RES * LCD_V_RES * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!framebuffer) {
    Serial.println("ERRORE: Attiva OPI PSRAM!");
    while (1) delay(100);
  }
  lcd_init();
  aggiornaBatteria();
  initAcquario();
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true);
  delay(100);
  WiFi.config(local_IP, gateway, subnet, primaryDNS);
  WiFi.begin(ssid, password);
  ArduinoOTA.setHostname("VCORP-MINI-TANK");
  ArduinoOTA.setPassword("LA_TUA_PASSWORD");
  ArduinoOTA.onStart([]() {
    salvaProgressi();
    lcd_set_brightness(0x20);
  });
  ArduinoOTA.begin();

  setupWebServer();
  ultimaCrescitaAlga = millis();
  ultimoSalvataggio = millis();
}
void loop() {
  unsigned long adesso = millis();
  server.handleClient();
  ArduinoOTA.handle();
  if (adesso - ultimaLetturaBat > 10000) {
    aggiornaBatteria();
    ultimaLetturaBat = adesso;
  }
  if (adesso - ultimaCrescitaAlga > 120000) {
    aggiungiMacchiaAlga();
    ultimaCrescitaAlga = adesso;
  }
  if (adesso - ultimoSalvataggio > 300000) {
    salvaProgressi();
    ultimoSalvataggio = adesso;
  }
  /*if (digitalRead(PIN_BUTTON_1) == LOW && (adesso - ultimoTasto1 > 400)) {
    lanciaCibo(-1);
    ultimoTasto1 = adesso;
  }
  if (digitalRead(PIN_BUTTON_2) == LOW && (adesso - ultimoTasto2 > 400)) {
    lanciaBolle();
    ultimoTasto2 = adesso;
  }*/
    // Tasto 1 (GPIO 0): Pressione breve = Cibo | Pressione lunga (> 1s) = Pulisci vetro
  int statoT1 = digitalRead(PIN_BUTTON_1);
  if (statoT1 == LOW) {
    if (!tasto1Premuto) {
      tasto1Premuto = true;
      inizioPressioneT1 = adesso;
      puliziaLungaEseguita = false;
    } else if (!puliziaLungaEseguita && (adesso - inizioPressioneT1 > 1000)) {
      // Dopo 1 secondo tenuto premuto: pulisce tutte le alghe e fa bollicine!
      for (int i = 0; i < MAX_MACCHIE; i++) macchie[i].attiva = false;
      lanciaBolle();
      puliziaLungaEseguita = true;
    }
  } else if (tasto1Premuto) {
    // Al rilascio: se era una pressione breve (< 1s), lancia il cibo
    if (!puliziaLungaEseguita && (adesso - inizioPressioneT1 > 50)) {
      lanciaCibo(-1);
    }
    tasto1Premuto = false;
  }

  tempoOnde += luceAccesa ? 0.08f : 0.03f;
  disegnaAmbiente();
  aggiornaEDisegnaGranchio();
  aggiornaEDisegnaPolpo();
  aggiornaEDisegnaMedusa();
  aggiornaEDisegnaCiboEBolle();
  aggiornaEDisegnaPesci();
  disegnaBatteria();
  disegnaFameEAutofeed();
  lcd_push_frame();
  delay(20);
}