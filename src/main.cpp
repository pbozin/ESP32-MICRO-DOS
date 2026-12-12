#include <Arduino.h>
#include <SPI.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <HTTPClient.h>
#include "NetFS.h"

#if defined(ENABLE_JPEG)
#include <TJpg_Decoder.h>
#endif

#if defined(ENABLE_PICOC)
extern "C" {
#include "picoc.h"
extern jmp_buf HostExitBuf;
}
Picoc pc;
#endif


#define KEY_REPEAT_DELAY 300
#define KEY_FRAME_TIME 33

#define SYSTEM_RAM_SIZE 128

#define MAX_VAR_NAME_LEN 12
#define MAX_STR_LEN 100

#define MAX_STACK_DEPTH 12
#define MAX_FOR_NEST 4

#define FILENAME_SIZE 20
#define PROMPT_SIZE 50
#define CURSOR_SIZE 2
#define MAX_LINE_LEN 100

#define KEY_ROWS 4
#define KEY_COLS 10

#define CHAR_WIDTH 6
#define CHAR_HEIGHT 12

#define COLOR_DEPTH 4

#define F_KEY_LABEL_SIZE 7
#define TKN_F1 '\x11'
#define TKN_F2 '\x12'
#define TKN_F3 '\x13'
#define TKN_F4 '\x14'
#define TKN_F5 '\x15'

#if defined(ENABLE_OLLAMA)
#define CONTEXT_BUF_SIZE 2048
#endif

// =================================

// --- CORE SYSTEM CONTROL PINS ---
#ifndef RND_SEED_PIN
  #define RND_SEED_PIN     -1
#endif
#ifndef HARD_BREAK_PIN
  #define HARD_BREAK_PIN   -1
#endif

// --- DISPLAY BUS PINS ---
#ifndef TFT_BL
  #define TFT_BL           -1
#endif
#ifndef TFT_CS
  #define TFT_CS           -1
#endif
#ifndef TFT_SCK
  #define TFT_SCK          -1
#endif
#ifndef TFT_DC
  #define TFT_DC           -1
#endif
#ifndef TFT_MOSI
  #define TFT_MOSI         -1
#endif
#ifndef TFT_MISO
  #define TFT_MISO         -1
#endif
#ifndef TFT_D0
  #define TFT_D0           -1
#endif
#ifndef TFT_D1
  #define TFT_D1           -1
#endif
#ifndef TFT_D2
  #define TFT_D2           -1
#endif
#ifndef TFT_D3
  #define TFT_D3           -1
#endif

// --- TOUCH INTERFACE PINS ---
#ifndef TOUCH_CS
  #define TOUCH_CS         -1
#endif
#ifndef TOUCH_INT
  #define TOUCH_INT        -1
#endif
#ifndef TOUCH_SDA
  #define TOUCH_SDA        -1
#endif
#ifndef TOUCH_SCL
  #define TOUCH_SCL        -1
#endif

// --- STORAGE BUS PINS (SD & SD_MMC) ---
#ifndef SYS_SD_CS
  #define SYS_SD_CS        -1
#endif
#ifndef SYS_SD_CLK
  #define SYS_SD_CLK       -1
#endif
#ifndef SYS_SD_CMD
  #define SYS_SD_CMD       -1
#endif
#ifndef SYS_SD_D0
  #define SYS_SD_D0        -1
#endif

// =================================

#if defined(BOARD_CYD)
#include <SD.h>
#include <TFT_eSPI.h>
TFT_eSPI tft = TFT_eSPI();
SPIClass sdSPI(HSPI);

#elif defined(BOARD_JC3248)
#include <Arduino_GFX_Library.h>
#include <Wire.h>
#include <SD_MMC.h>
#define SD SD_MMC
#define TFT_BLACK     0x0000
#define TFT_BLUE      0x001F
#define TFT_RED       0xF800
#define TFT_GREEN     0x07E0
#define TFT_CYAN      0x07FF
#define TFT_MAGENTA   0xF81F
#define TFT_YELLOW    0xFFE0
#define TFT_WHITE     0xFFFF
#define TFT_DARKGREY  0x7BEF
#define TFT_LIGHTGREY 0xD69A
#define TFT_ORANGE    0xFD20
#define TFT_MAROON    0x8000
#define TFT_DARKGREEN 0x03E0
#define TFT_DARKCYAN  0x03EF
#define TFT_NAVY      0x000F
#define TFT_PINK      0xFE19
#endif

static uint16_t currentActivePaletteId = TFT_GREEN;
static uint16_t currentActiveBgPaletteId = TFT_BLACK;

const uint16_t ramOSPalette[16] = {
    TFT_BLACK,      // Index 0
    TFT_WHITE,      // Index 1
    TFT_LIGHTGREY,  // Index 2
    TFT_RED,        // Index 3
    TFT_ORANGE,     // Index 4
    TFT_YELLOW,     // Index 5
    TFT_GREEN,      // Index 6
    TFT_CYAN,       // Index 7
    TFT_BLUE,       // Index 8
    TFT_MAGENTA,    // Index 9
    TFT_MAROON,     // Index 10
    TFT_DARKGREEN,  // Index 11
    TFT_DARKCYAN,   // Index 12
    TFT_NAVY,       // Index 13
    TFT_PINK,       // Index 14
    TFT_DARKGREY    // Index 15  <- Chroma key or dark grey
};

uint8_t getClosestPaletteIndex(uint16_t color) {
    int r = (color >> 11) & 0x1F;
    int g = (color >> 5)  & 0x3F;
    int b = color         & 0x1F;

    int minDistance = 0x7FFFFFFF;
    uint8_t closestIndex = 0;

    for (uint8_t i = 0; i < 16; i++) {
        uint16_t pColor = ramOSPalette[i];
        int dr = r - ((pColor >> 11) & 0x1F);
        int dg = g - ((pColor >> 5)  & 0x3F);
        int db = b - (pColor         & 0x1F);

        int distance = (dr * dr) + (dg * dg) + (db * db);
        if (distance < minDistance) {
            minDistance = distance;
            closestIndex = i;
            if (distance == 0) break;
        }
    }
    return closestIndex;
}

#define TERM_COLS   int(TFT_WIDTH / CHAR_WIDTH)
#define TERM_ROWS   int(TFT_WIDTH / CHAR_HEIGHT)

#define TOTAL_ROWS (TERM_ROWS * 4)

#define INPUT_BUF_SIZE (TERM_COLS * 2)

#define STATUS_HEIGHT  (TFT_HEIGHT / 20)

#define KEY_HEIGHT ((TFT_HEIGHT - TFT_WIDTH - STATUS_HEIGHT) / KEY_ROWS)
#define KEY_WIDTH  (TFT_WIDTH / KEY_COLS)
#define KEY_Y_OFFSET int((TFT_HEIGHT-240)/20)
#define KEY_X_OFFSET int((TFT_WIDTH-100)/16)

#define STATUS_Y_START  (TFT_HEIGHT - (KEY_ROWS*KEY_HEIGHT) - STATUS_HEIGHT)

#define TFT_HEIGHT_DRAW STATUS_Y_START
#define TFT_WIDTH_DRAW TFT_WIDTH

#define KEYBOARD_Y_START (TFT_HEIGHT - (KEY_ROWS*KEY_HEIGHT))

#define CLAMP(val, min, max) ((val) < (min) ? (min) : ((val) > (max) ? (max) : (val)))

#if defined(BOARD_JC3248)
  static bool isCalibrated = false;
  static uint16_t calibrationData[5] = {0, TFT_WIDTH, 0, TFT_HEIGHT, 0};
  static Arduino_DataBus *bus = new Arduino_ESP32QSPI(TFT_CS, TFT_SCK, TFT_D0, TFT_D1, TFT_D2, TFT_D3);

  static Arduino_GFX *tft_base = new Arduino_AXS15231B(
    bus, GFX_NOT_DEFINED /* RST */, 0 /* Rotation */, false /* IPS */, TFT_WIDTH, TFT_HEIGHT
  );

  static Arduino_Canvas *canvas_bridge = new Arduino_Canvas(
    TFT_WIDTH, TFT_HEIGHT, tft_base, 0 /* output_x */, 0 /* output_y */, 0 /* rotation */
  );

  static Arduino_GFX *tft_driver = canvas_bridge;

  class GFX_CompatibilityWrapper {
  public:
    void init() {

      tft_driver->begin();
      tft_driver->fillScreen(TFT_GREEN);

      pinMode(TOUCH_INT, INPUT_PULLUP);
      Wire.begin(TOUCH_SDA, TOUCH_SCL);
      Wire.setClock(TOUCH_FREQUENCY);

      static const uint8_t AXS_READ_TOUCHPAD[8] = { 0xB5, 0xAB, 0xA5, 0x5A, 0x00, 0x00, 0x00, 0x06 };
      Wire.beginTransmission(0x3B);
      Wire.write(AXS_READ_TOUCHPAD, 8);
      Wire.endTransmission();
    }
    void initDMA() {}
    void setRotation(uint8_t r) { tft_driver->setRotation(r); }
    void fillScreen(uint16_t color) { tft_driver->fillScreen(color); canvas_bridge->flush(); }
    void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) { tft_driver->fillRect(x,y,w,h,c);}
    void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) { tft_driver->drawRect(x,y,w,h,c);}
    void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t c) { tft_driver->drawLine(x0,y0,x1,y1,c);}
    void drawPixel(int16_t x, int16_t y, uint16_t c) { tft_driver->drawPixel(x,y,c); }
    void fillCircle(int16_t x, int16_t y, int16_t r, uint16_t c) { tft_driver->fillCircle(x, y, r, c);}
    void drawCircle(int16_t x, int16_t y, int16_t r, uint16_t c) { tft_driver->drawCircle(x, y, r, c);}
    void drawChar(char c, int16_t x, int16_t y) { tft_driver->drawChar(x, y, (unsigned char)c, currentActivePaletteId, currentActiveBgPaletteId);}

    void setTextColor(uint16_t c) { tft_driver->setTextColor(c, currentActiveBgPaletteId); }
    void setTextColor(uint16_t c, uint16_t b) { tft_driver->setTextColor(c, b); }

    void setCursor(int16_t x, int16_t y) { tft_driver->setCursor(x, y); }

    void print(const char* str) { tft_driver->print(str); }
    void print(char c) { tft_driver->print(c); }

    void setTextFont(uint8_t f) { /* tft_driver->setFont(f);*/ }
    void setTextSize(uint8_t s) { tft_driver->setTextSize(s); }
    int16_t textWidth(const char* str) { return strlen(str) * 6; }
    void drawString(const char* str, int16_t x, int16_t y) {
      tft_driver->setCursor(x, y);
      tft_driver->print(str);
    }

    void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t c) { tft_driver->drawFastHLine(x, y, w, c);}
    void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t c) { tft_driver->drawFastVLine(x, y, h, c);}
    int16_t width() { return TFT_WIDTH; }
    int16_t height() { return TFT_HEIGHT; }
    void pushImage(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t* bitmap) {
      tft_driver->draw16bitRGBBitmap(x, y, bitmap, w, h);
      canvas_bridge->flush();
    }
    void setTouch(uint16_t* params) {
      for (int i=0; i < 5; i++)
        calibrationData[i] = (uint16_t)params[i];
      isCalibrated = true;
    }
    bool getTouch(uint16_t *x, uint16_t *y) {
      *x = 0;
      *y = 0;
      Wire.requestFrom(0x3B, 6);
      if (Wire.available() >= 6) {
        uint8_t packet[6];
        for (int i = 0; i < 6; i++) {
          packet[i] = Wire.read();
        }
        uint8_t eventType = packet[2] >> 6;

        if (eventType != 0x02 || packet[1] == 0x00) {
	  return false;
	}

        uint16_t rawX = ((uint16_t)(packet[2] & 0x0F) << 8) | packet[3];
        uint16_t rawY = ((uint16_t)(packet[4] & 0x0F) << 8) | packet[5];

        int32_t pixelX = rawX;
        int32_t pixelY = rawY;

	if (isCalibrated) {
            pixelX = map(rawX, calibrationData[0], calibrationData[1], 1, TFT_WIDTH-1);
            pixelY = map(rawY, calibrationData[2], calibrationData[3], 1, TFT_HEIGHT-1);

	    pixelX = constrain(pixelX, 1, TFT_WIDTH-1);
	    pixelY = constrain(pixelY, 1, TFT_HEIGHT-1);

            if (pixelX < 1)
		   pixelX = 1;
	    if (pixelX > TFT_WIDTH - 1)
		   pixelX = TFT_WIDTH - 1;
	    if (pixelY < 1)
		   pixelY = 1;
	    if (pixelY > TFT_HEIGHT - 1)
		    pixelY = TFT_HEIGHT - 1;
	}

        *x = (uint16_t)pixelX;
        *y = (uint16_t)pixelY;
        return true;
      }
      return false;
    }
    void calibrateTouch(uint16_t *calData, uint32_t color_fg, uint32_t color_bg, uint8_t size) {
      if (!calData) return;

      int16_t cornerX[4] = { 0, 0, (int16_t)(TFT_WIDTH - size), (int16_t)(TFT_WIDTH - size) };
      int16_t cornerY[4] = { 0, (int16_t)(TFT_HEIGHT - size), 0, (int16_t)(TFT_HEIGHT - size) };

      uint16_t sampleX[4] = {0, 0, 0, 0};
      uint16_t sampleY[4] = {0, 0, 0, 0};

      tft_driver->fillScreen(TFT_BLACK);
      for (uint8_t i = 0; i < 4; i++) {
        tft_driver->fillRect(cornerX[i], cornerY[i], size, size, color_bg);
      }
      if (canvas_bridge) canvas_bridge->flush();

      for (uint8_t i = 0; i < 4; i++) {

        tft_driver->drawRect(cornerX[i], cornerY[i], size, size, color_fg);

        if (canvas_bridge) canvas_bridge->flush();

        uint16_t tx = 0, ty = 0;
        while (!getTouch(&tx, &ty)) {
          delay(10);
        }

        sampleX[i] = tx;
        sampleY[i] = ty;

        tft_driver->fillRect(cornerX[i], cornerY[i], size, size, color_bg);

        while (getTouch(&tx, &ty)) {
          delay(10);
        }
        delay(500);
      }

      calData[0] = (sampleX[0] + sampleX[1]) / 2;
      calData[1] = (sampleX[2] + sampleX[3]) / 2;
      calData[2] = (sampleY[0] + sampleY[2]) / 2;
      calData[3] = (sampleY[1] + sampleY[3]) / 2;
      calData[4] = 0;

      tft_driver->fillScreen(TFT_BLACK);
      if (canvas_bridge) canvas_bridge->flush();
      delay(500);
    }
  };
  static GFX_CompatibilityWrapper tft;

  class TFT_eSprite {
  private:
    int16_t _w = 0;
    int16_t _h = 0;
    uint8_t* _fb = nullptr;
    uint16_t* _palette = nullptr;

  public:
    TFT_eSprite(void* tft_ptr) {}
    ~TFT_eSprite() { deleteSprite(); }

    uint8_t* frameBuffer(uint8_t component) { return _fb; }
    int16_t width()  { return _w; }
    int16_t height() { return _h; }
    void setColorDepth(uint8_t d) { }

    void createSprite(int16_t w, int16_t h) {
      deleteSprite();
      _w = w; _h = h;
      int allocationSize = (_w * _h) / 2;
      _fb = (uint8_t*)malloc(allocationSize);
      if (_fb) memset(_fb, 0, allocationSize);
    }

    void deleteSprite() {
      if (_fb) { free(_fb); _fb = nullptr; }
      _w = 0; _h = 0;
    }

    void createPalette(uint16_t* paletteArray) { _palette = paletteArray; }

    void fillSprite(uint16_t colorIndex) {
      if (!_fb) return;
      uint8_t packedByte = ((colorIndex & 0x0F) << 4) | (colorIndex & 0x0F);
      memset(_fb, packedByte, (_w * _h) / 2);
    }

    void drawPixel(int16_t x, int16_t y, uint16_t colorIndex) {
      if (!_fb || x < 0 || x >= _w || y < 0 || y >= _h) return;
      int globalPixelIdx = (y * _w) + x;
      int byteIdx = globalPixelIdx >> 1;
      if ((globalPixelIdx & 1) == 0) {
        _fb[byteIdx] = (_fb[byteIdx] & 0x0F) | ((colorIndex & 0x0F) << 4);
      } else {
        _fb[byteIdx] = (_fb[byteIdx] & 0xF0) | (colorIndex & 0x0F);
      }
    }

    void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t colorIndex) {
      int16_t dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
      int16_t dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
      int16_t err = dx + dy, e2;
      while (true) {
        drawPixel(x0, y0, colorIndex);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
      }
    }

    void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t colorIndex) {
      for (int16_t j = y; j < y + h; j++) {
        for (int16_t i = x; i < x + w; i++) {
          drawPixel(i, j, colorIndex);
        }
      }
    }

    void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t colorIndex) {
      drawLine(x, y, x+w, y, colorIndex);
      drawLine(x+w, y, x+w, y+h, colorIndex);
      drawLine(x+w, y+h, x, y+h, colorIndex);
      drawLine(x, y+h, x, y, colorIndex);
    }

    void fillCircle(int16_t x0, int16_t y0, int16_t r, uint16_t colorIndex) {
      for (int16_t y = -r; y <= r; y++) {
        for (int16_t x = -r; x <= r; x++) {
          if (x*x + y*y <= r*r) {
            drawPixel(x0 + x, y0 + y, colorIndex);
          }
        }
      }
    }

    void drawCircle(int16_t x0, int16_t y0, int16_t r, uint16_t colorIndex) {
      for (int16_t y = -r; y <= r; y++) {
        for (int16_t x = -r; x <= r; x++) {
          if (x*x + y*y == r*r) {
            drawPixel(x0 + x, y0 + y, colorIndex);
          }
        }
      }
    }

    void print(const char* str) { tft_driver->print(str); }
    void print(char c) { tft_driver->print(c); }

    void pushImage(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t* bitmap) {
      if (!_fb || !_palette) return;
      for (int16_t row = 0; row < h; row++) {
        for (int16_t col = 0; col < w; col++) {
          uint16_t color = bitmap[row * w + col];
          drawPixel(x + col, y + row, color);
        }
      }
    }

    void pushPacked4BitImage(int16_t x, int16_t y, int16_t w, int16_t h, const uint8_t* packedBitmap) {
        if (!_fb) return;

        int totalPixels = w * h;
        for (int i = 0; i < totalPixels; i++) {
            int localX = i % w;
            int localY = i / w;
            int targetX = x + localX;
            int targetY = y + localY;
            if (targetX < 0 || targetX >= _w || targetY < 0 || targetY >= _h) continue;
            uint8_t colorIndex = (i % 2 == 0) ? (packedBitmap[i / 2] >> 4) : (packedBitmap[i / 2] & 0x0F);
            drawPixel(targetX, targetY, colorIndex);
        }
    }

    void pushSprite(int16_t x, int16_t y) {
      if (!_fb || !_palette) return;
      uint16_t rowBuffer[TFT_WIDTH];
      int16_t targetWidth = (_w > TFT_WIDTH) ? TFT_WIDTH : _w;
      int16_t targetHeight = (_h > TFT_HEIGHT_DRAW) ? TFT_WIDTH_DRAW : _h;

      for (int16_t row = 0; row < targetHeight; row++) {
        int canvasRowOffset = row * (_w / 2);
        for (int16_t col = 0; col < targetWidth; col++) {
          int byteIdx = canvasRowOffset + (col >> 1);
          uint8_t rawByte = _fb[byteIdx];
          uint8_t paletteIndex = ((col & 1) == 0) ? ((rawByte >> 4) & 0x0F) : (rawByte & 0x0F);
          rowBuffer[col] = _palette[paletteIndex];
        }
        tft_driver->draw16bitRGBBitmap(x, y + row, rowBuffer, targetWidth, 1);
      }
    }

    void setTextColor(uint16_t c, uint16_t b) { tft_driver->setTextColor(c, b); }
    void setCursor(int16_t x, int16_t y) { tft_driver->setCursor(x, y); }
    int16_t textWidth(const char* str) { return strlen(str) * 6; }
  };

#endif

static TFT_eSprite bgCanvas = TFT_eSprite(&tft);
static TFT_eSprite renderSprite = TFT_eSprite(&tft);
static TFT_eSprite tempSprite = TFT_eSprite(&tft);

#define MATRIX_ACTIVE (bgCanvas.frameBuffer(0) != nullptr)

#ifndef ENABLE_PICOC
typedef struct TouchState_t { bool isPressed; int x; int y; } TouchState;
#endif

bool matchFuncBounds(const char* str, const char* prefix, int prefixLen, int &innerLen);
bool runMultiStatementLine(const char* fullLine, int &nextIdx);
bool runSingleLine(const char* rawLine, int &currentLineIdx);
bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap);
char getKeyPress(bool blocking);
const char* getStringVariable(const char* name);
int evaluateExpression(const char* rawExpr);
int getVariable(const char* name);
uint16_t getPaletteColor(int cId);
void api_setup();
void appendToBuffer(char* dest, const char* src, size_t destMaxSize);
void clearConversationContext();
void clearProgram();
void drawKeyboard();
void drawStatusBar();
void executeProgram();
void handleKeyPress(char key);
void initSD();
void setupSD();
void listProgram();
void listProgramRange(int start, int end);
void loadBuffer(const char* filename);
void loadFile(const char* filename);
#if defined(ENABLE_JPEG)
void loadJpegToScreen(const char* filename, int16_t xOut, int16_t yOut);
#endif
void loop();
void nativeBinaryTaskWorker(void* pvParameters);
void playBeep(int frequency, int durationMs);
void printLogo();
bool captureScreenshot();
void processCommand(const char* cmd);
void processCommand(const char* rawCmd);
void processTerminalTouchScrolling(uint16_t x, uint16_t y);
void redrawTerminal();
void renderFullWrappedInputLine();
void saveBuffer(const char* filename);
void saveFile(const char* filename);
void setStringVariable(const char* name, const char* val);
void setup();
void setVariable(const char* name, int val);
void slideWindowAppend(char* dest, const char* src, size_t maxWindowSize);
void storeLine(int num, const char* codeLine);
void stripQuotes(char* str);
void terminalPrint(const char* text);
void terminalPrintln(const char* text = "");
void terminalPrintln(const char* text);
void terminalScrollDaemonTask(void* pvParameters);
void trimCString(char* str);
void writeEscapedToStream(WiFiClient* stream, const char* src);
void kernel_getTouchState(TouchState* state);
void decompressRLEToCanvas(TFT_eSprite* canvas, int startX, int startY, const uint8_t* rleData, int rleSize);
int compress4BitRLE(const uint8_t* source, uint8_t* destination);
bool isPinProtected(int pin);
int processIncomingToken(const char* token,
		         bool &isRecordingCode,
			 char* textAccumulator,
			 size_t textAccumMaxSize,
			 char* markdownBuffer,
			 size_t mdMaxSize,
			 bool &insideThinkBlock,
			 char* fullAssistantResponse,
			 size_t farMaxSize,
			 int streamToConsole,
			 char* outBuf,
			 int outBufSize);

enum DriveId : uint8_t { DRIVE_C = 0, DRIVE_N = 1 };
DriveId currentDrive = DRIVE_C;
bool netFsMounted = false;

fs::FS& getActiveFS(DriveId drv = currentDrive) {
    if (drv == DRIVE_N && netFsMounted) {
        return NetFS;
    }
#ifdef BOARD_JC3248
    return SD_MMC;
#else
    return SD;
#endif
}

fs::FS& resolveDosPath(const char* input, char* outPath, size_t outCap) {
    DriveId targetDrive = currentDrive;
    const char* p = input ? input : "";

    // Check for explicit drive prefix like "N:" or "C:"
    if (*p != '\0' && *(p + 1) == ':') {
        char d = static_cast<char>(toupper(static_cast<unsigned char>(*p)));
        if (d == 'N') targetDrive = DRIVE_N;
        else if (d == 'C') targetDrive = DRIVE_C;
        p += 2;
    }

    // Normalize backslashes to forward slashes and ensure leading '/'
    size_t idx = 0;
    if (*p != '/' && *p != '\\') {
        if (idx < outCap - 1) outPath[idx++] = '/';
    }
    while (*p != '\0' && idx < outCap - 1) {
        outPath[idx++] = (*p == '\\') ? '/' : *p;
        p++;
    }
    outPath[idx] = '\0';
    return getActiveFS(targetDrive);
}

int host_serialOpen(uint32_t baud, int txPin, int rxPin) {
    int resolved_tx = (txPin == -1) ? SYS_UART_TX : txPin;
    int resolved_rx = (rxPin == -1) ? SYS_UART_RX : rxPin;

    if (isPinProtected(resolved_tx) || isPinProtected(resolved_rx)) {
        return -1;
    }

    Serial2.begin(baud, SERIAL_8N1, resolved_rx, resolved_tx);

    return 0;
}

void host_serialWrite(const uint8_t* buffer, unsigned int length) {
    if (buffer && length > 0) {
        Serial2.write(buffer, length);
    }
}

int host_serialRead(uint8_t* buffer, unsigned int maxLength) {
    if (!buffer || maxLength == 0) return -1;

    int availableBytes = Serial2.available();
    if (availableBytes <= 0) {
        return 0;
    }

    unsigned int bytesToRead = (availableBytes > (int)maxLength) ? maxLength : (unsigned int)availableBytes;

    unsigned int bytesRead = Serial2.readBytes(buffer, bytesToRead);

    return (int)bytesRead;
}

void host_serialClose() {
    Serial2.end();
}

uint16_t getPaletteColor(int cId) {
  if (cId >= 0 && cId < 16) {
    return ramOSPalette[cId];
  }
  return TFT_GREEN;
}

int systemRAM[SYSTEM_RAM_SIZE];

#if defined(ENABLE_OLLAMA)
static char chatContext[CONTEXT_BUF_SIZE] = "";
static char* activeContext = NULL;
static char cachedServer[32] = "";
static char cachedModel[32] = "";
#endif

static char terminalBuffer[TOTAL_ROWS][MAX_LINE_LEN + 1];
static uint8_t colorBuffer[TOTAL_ROWS][MAX_LINE_LEN];

static int inputCursorPos = 0;

static char inputBuffer[INPUT_BUF_SIZE] = "";
static char cursor[CURSOR_SIZE] = "_";
static char previousPrompt[PROMPT_SIZE] = ": ";
static char currentPrompt[PROMPT_SIZE] = "> ";
static char logBuf[TERM_COLS];
static char errBuf[TERM_COLS];
static char baseFilename[FILENAME_SIZE];
static char fixedFilename[FILENAME_SIZE];

static bool programHalted = false;

static const char fTable[5] = { TKN_F1, TKN_F2, TKN_F3, TKN_F4, TKN_F5 };

static const char fKeyLabelsDefault[5][F_KEY_LABEL_SIZE] = { "  <-  ", "  ->  ", "  ESC ", "  DEL ", "  <X  " };
static char fKeyLabels[5][F_KEY_LABEL_SIZE] = { "  <-  ", "  ->  ", "  ESC ", "  DEL ", "  <X  " };

static bool fKeysOverlayActive = false;

static bool shiftPressed = true;

static int scrollOffset = 0;
static int scrollOffsetX = 0;
static int activeRowIndex = 0;

static bool symbolModeActive = false;

struct OSSprite_t {
    bool isOnScreen = false;
    uint8_t** rawFrames = NULL;
    size_t* frameSizes = NULL;
    int totalFrames = 1;
    int currentFrame = 0;
    uint8_t* backupSprite = NULL;
    size_t backupSize = 0;
    size_t spriteSize = 0;
    int lastX = 0;
    int lastY = 0;
};

int getCompressedSize4BitRLE(const uint8_t* source, size_t spriteSize) {
    int srcIdx = 0;
    int destIdx = 0;
    int totalPixels = spriteSize * spriteSize;

    while (srcIdx < totalPixels) {
        uint8_t currentColor = (srcIdx % 2 == 0) ? (source[srcIdx / 2] >> 4) : (source[srcIdx / 2] & 0x0F);
        uint8_t runLength = 1;
        srcIdx++;

        while (srcIdx < totalPixels && runLength < 15) {
            uint8_t nextColor = (srcIdx % 2 == 0) ? (source[srcIdx / 2] >> 4) : (source[srcIdx / 2] & 0x0F);
            if (nextColor == currentColor) {
                runLength++;
                srcIdx++;
            } else {
                break;
            }
        }
        destIdx++;
    }
    while (destIdx % 4 != 0)
	destIdx++;

    return destIdx;
}


int compress4BitRLE(const uint8_t* source, uint8_t* destination, size_t spriteSize) {
    int srcIdx = 0;
    int destIdx = 0;
    int totalPixels = spriteSize * spriteSize;

    while (srcIdx < totalPixels) {
        uint8_t currentColor = (srcIdx % 2 == 0) ? (source[srcIdx / 2] >> 4) : (source[srcIdx / 2] & 0x0F);
        uint8_t runLength = 1;
        srcIdx++;

        while (srcIdx < totalPixels && runLength < 15) {
            uint8_t nextColor = (srcIdx % 2 == 0) ? (source[srcIdx / 2] >> 4) : (source[srcIdx / 2] & 0x0F);
            if (nextColor == currentColor) {
                runLength++;
                srcIdx++;
            } else {
                break;
            }
        }
        destination[destIdx++] = (currentColor << 4) | (runLength & 0x0F);
    }
    return destIdx;
}

void decompressRLEToCanvas(TFT_eSprite* canvas, int startX, int startY, const uint8_t* rleData, int rleSize, size_t spriteSize) {
    uint8_t* buffer = (uint8_t*)canvas->frameBuffer(0);
    if (!buffer) return;

    int canvasWidth = canvas->width();
    int pixelCount = 0;

    for (int i = 0; i < rleSize; i++) {
        uint8_t color = rleData[i] >> 4;
        uint8_t run   = rleData[i] & 0x0F;

        for (int r = 0; r < run; r++) {
            int localX = pixelCount % spriteSize;
            int localY = pixelCount / spriteSize;
            pixelCount++;

            int targetX = startX + localX;
            int targetY = startY + localY;

            if (targetX < 0 || targetX >= canvasWidth || targetY < 0 || targetY >= canvas->height()) {
                continue;
            }

            int globalPixelIdx = (targetY * canvasWidth) + targetX;
            int byteIdx = globalPixelIdx >> 1;

            if ((globalPixelIdx & 1) == 0) {
                buffer[byteIdx] = (buffer[byteIdx] & 0x0F) | (color << 4);
            } else {
                buffer[byteIdx] = (buffer[byteIdx] & 0xF0) | color;
            }
        }
    }
}

static int cursorX = 0;
static int cursorY = 0;

#ifndef ENABLE_PICOC
typedef struct MicroDosAPI_t {
  void (*print)(const char* text);
  void (*println)(const char* text);
  void (*clear)();
  void (*beep)(int freq, int ms);
  void (*delay)(int ms);
  int  (*inkey)();
  void (*setTextColor)(int colorId);
  int (*getTextColor)();
  void (*setBgColor)(int colorId);
  int (*getBgColor)();
  void (*setKeyboardShift)(int state);
  int (*getKeyboardShift)();
  void (*plot)(int x, int y, int colorId);
  void (*drawLine)(int x1, int y1, int x2, int y2, int colorId);
  void (*drawRect)(int x, int y, int w, int h, int colorId);
  void (*fillRect)(int x, int y, int w, int h, int colorId);
  void (*drawCircle)(int x, int y, int r, int colorId);
  void (*fillCircle)(int x, int y, int r, int colorId);
  int  (*peek)(int address);
  void (*poke)(int address, int value);
  int  (*getRamSize)();
  void (*pinMode)(int pin, int mode);
  void (*digitalWrite)(int pin, int val);
  int  (*digitalRead)(int pin);
  void (*inputStr)(const char* prompt, char* destBuffer, int maxLen);
  int  (*wifiUp)(const char* ssid, const char* pass);
  void (*wifiDown)();
  int  (*ollamaStream)(const char* prompt,
		       const char* serverIp,
		       const char* modelName,
		       const char* sysPrompt,
		       char* outBuf,
		       int outBufSize,
		       int streamToConsole);
  void (*getTouch)(TouchState* state);
  int  termWidth;
  int  termHeight;
  int  charWidth;
  int  charHeight;
  void (*drawJpeg)(const char* filename, int x, int y);
  void (*setFKeys)(const char* l1, const char* l2, const char* l3, const char* l4, const char* l5);
  void (*clearFKeys)();
  void* (*malloc)(unsigned int size);
  void (*free)(void* ptr);
  uint32_t (*createSprite)(const char* filename, int spriteSize);
  void (*drawSprite)(uint32_t spriteHandle, int x, int y, int color, int frame);
  void (*clearSprite)(uint32_t spriteHandle);
  void (*freeSprite)(uint32_t spriteHandle);
  int  (*initGameMatrix)();
  void (*flushGameMatrix)();
  void (*closeGameMatrix)();
  void (*sysDebugDump)(const char* label, const void* memoryAddress, unsigned int byteCount, uint32_t virtualAddr);
  void (*printAt)(int x, int y, const char* text);
  int  (*random)(int min, int max);
  int  (*serialOpen)(uint32_t baud, int txPin, int rxPin);
  void (*serialWrite)(const uint8_t* buffer, unsigned int length);
  int  (*serialRead)(uint8_t* buffer, unsigned int maxLength);
  void (*serialClose)();
  void* (*sdOpen)(const char* filename, const char* mode);
  uint32_t (*sdRead)(void* fileHandle, void* buffer, uint32_t size, uint32_t count);
  uint32_t (*sdWrite)(void* fileHandle, const void* buffer, uint32_t size, uint32_t count);
  void (*sdClose)(void* filehandle);
  uint32_t (*createCollisionMap)(int x, int y, int w, int h, int color, int finalCols, int finalRows, int* map);
} MicroDosAPI;
#endif

MicroDosAPI kernelAPI;

static bool _sdAvailable = false;

bool sdAvailable() {
  if (_sdAvailable) return true;
  initSD();
  if (_sdAvailable) return true;
  return false;
}

struct ProgramLine {
  int lineNumber;
  char code[MAX_LINE_LEN];
};
ProgramLine* programMemory = nullptr;
int programLineCount = 0;
int programLineCapacity = 0;

struct Variable {
  char name[MAX_VAR_NAME_LEN];
  int value;
};

Variable* sysVariables = nullptr;
int variableCount = 0;
int variableCapacity = 0;

struct StringVariable {
    char name[MAX_VAR_NAME_LEN];
    char value[MAX_STR_LEN];
};

StringVariable* stringRegistry = nullptr;
int stringRegistryCount = 0;
int stringRegistryCapacity = 0;

int subroutineCallStack[MAX_STACK_DEPTH];
int stackPointer = 0;

struct ForLoopState {
  char varName;
  int targetValue;
  int stepValue;
  int lineMemoryIdx;
};

ForLoopState forStack[MAX_FOR_NEST];
int forStackPointer = 0;

static bool showThinkingLogs = false;

const char alphaLayout[KEY_ROWS][KEY_COLS] = {
  {'1', '2', '3', '4', '5', '6', '7', '8', '9', '0'},
  {'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P'},
  {'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', '\t'},
  {'Z', 'X', 'C', 'V', 'B', 'N', 'M', ' ', '\r', '\n'}
};

const char symbolLayout[KEY_ROWS][KEY_COLS] = {
  {'+', '-', '*', '/', '=', '(', ')', '[', ']', '%'},
  {'"', '\'', ':', ';', '!', '?', '\\', '|', '&', '^'},
  {'.', ',', '<', '>', '_', '~', '$', '@', '#', '\t'},
  {'{', '}', ' ', ' ', ' ', ' ', ' ', ' ', '\r', '\n'}
};

static int lastTouchY = 0;
static bool touchHeld = false;

void setup() {
#if defined(SERIAL_DEBUG)
  Serial.begin(115200);
  unsigned long startWait = millis();
  while (!Serial && (millis() - startWait < 1000)) { delay(10); }
  Serial.println(F("\nStarting ESP32 MicroDOS"));
#endif

  WiFi.mode(WIFI_STA);
  if (WiFi.mode(WIFI_OFF)) {
#if defined(SERIAL_DEBUG)
    Serial.println(F("- Init WiFi    OK"));
#endif
  } else {
#if defined(SERIAL_DEBUG)
    Serial.println(F("- Init WiFi    FAIL"));
#endif
  }

  tft.init();
  tft.initDMA();
  tft.setRotation(0);
  tft.fillScreen(getPaletteColor(currentActiveBgPaletteId));

  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);

#if defined(SERIAL_DEBUG)
  Serial.println(F("- Init TFT     OK"));

  Serial.println(F("\n\rTouch the screen!\n\r"));
#endif
  uint16_t cD[] = { 0, 0, 0, 0, 0 };
  tft.calibrateTouch(cD, TFT_RED, TFT_BLUE, TFT_WIDTH/40);
#if defined(SERIAL_DEBUG)
  Serial.print("[ ");
  for (int i=0; i<5; i++) {
    Serial.print(cD[i]);
    Serial.print(" ");
  }
  Serial.println(F("]\n\r\n\r- Calibration  OK"));
#endif
  tft.setTouch(cD);

  setupSD();

  initSD();
  if (sdAvailable()) {
#if defined(SERIAL_DEBUG)
    Serial.println(F("- Init SD Card OK"));
#endif
  } else {
#if defined(SERIAL_DEBUG)
    Serial.println(F("- Init SD Card FAIL"));
#endif
  }

  randomSeed(analogRead(RND_SEED_PIN));
  pinMode(HARD_BREAK_PIN, INPUT_PULLUP);
  pinMode(AUDIO_EN_PIN, OUTPUT);
  digitalWrite(AUDIO_EN_PIN, HIGH);
  pinMode(AUDIO_DATA_PIN, OUTPUT);

  api_setup();
#if defined(SERIAL_DEBUG)
  Serial.println(F("- Init API     OK"));
#endif

  drawKeyboard();
  drawStatusBar();

  kernelAPI.clear();
  clearProgram();
  printLogo();
#if defined(SERIAL_DEBUG)
  Serial.println(F("OK\n"));
#endif

  if (sdAvailable() && SD.exists("/AUTOEXEC.BAS")) {
    terminalPrintln("EXECUTING AUTOEXEC.BAS...");
    delay(1000);
    processCommand("RUN /AUTOEXEC.BAS");
  } else {
    terminalPrint(currentPrompt);
    terminalPrint(cursor);
  }
}

void loop() {
  char pressedKey = getKeyPress(true);
  if (pressedKey != 0) {
    handleKeyPress(pressedKey);
    if (pressedKey == '\n') {
      char commandToRun[INPUT_BUF_SIZE];
      strncpy(commandToRun, inputBuffer, INPUT_BUF_SIZE);
      memset(inputBuffer, 0, INPUT_BUF_SIZE);

      processCommand(commandToRun);

      terminalPrint(currentPrompt);
      terminalPrint(cursor);
    }
  }
  delay(10);
}

#pragma pack(push, 1)
typedef struct {
    uint16_t bfType;
    uint32_t bfSize;
    uint16_t bfReserved1;
    uint16_t bfReserved2;
    uint32_t bfOffBits;
    uint32_t biSize;
    int32_t  biWidth;
    int32_t  biHeight;
    uint16_t biPlanes;
    uint16_t biBitCount;
    uint32_t biCompression;
    uint32_t biSizeImage;
    int32_t  biXPelsPerMeter;
    int32_t  biYPelsPerMeter;
    uint32_t biClrUsed;
    uint32_t biClrImportant;
} BMPHeader;
#pragma pack(pop)

String get_next_screenshot_name() {
    char filenameBuffer[32];
    int fileNumber = 1;
    while (fileNumber <= 999) {
        snprintf(filenameBuffer, sizeof(filenameBuffer), "/CAP%03d.BMP", fileNumber);
        if (!SD.exists(filenameBuffer)) {
            return String(filenameBuffer);
        }
        fileNumber++;
    }
    return String("/CAP_OVERFLOW.BMP");
}

bool screenshotCaptureInProgress = false;

#if defined(BOARD_JC3248)
bool captureScreenshot() {
    if (screenshotCaptureInProgress) {
	    return false;
    }
    screenshotCaptureInProgress = true;
    String targetPath = get_next_screenshot_name();
    const char * path = targetPath.c_str();
    int w = TFT_WIDTH;
    int h = TFT_HEIGHT;
    uint16_t* frameBuffer = (uint16_t*)canvas_bridge->getFramebuffer();
    if (!frameBuffer) {
#if defined(SERIAL_DEBUG)
        Serial.println("Error: Sprite framebuffer pointer is null!");
#endif
        screenshotCaptureInProgress = false;
        return false;
    }

    int rowSize = (w * 3 + 3) & ~3;
    int padding = rowSize - (w * 3);
    uint32_t fileSize = 54 + (rowSize * h);

    File screenshotFile = SD.open(path, FILE_WRITE);
    if (!screenshotFile) {
#if defined(SERIAL_DEBUG)
        Serial.println("Failed to open file for writing!");
#endif
        screenshotCaptureInProgress = false;
        return false;
    }

    BMPHeader header = {
        0x4D42, fileSize, 0, 0, 54, 40, w, -h, 1, 24, 0, 0, 0, 0, 0, 0
    };
    screenshotFile.write((uint8_t*)&header, sizeof(BMPHeader));

    uint8_t paddingBytes[3] = {0, 0, 0};

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t pixelIndex = (y * w) + x;
            uint16_t pixel = frameBuffer[pixelIndex];

            uint8_t r = ((pixel >> 11) & 0x1F) << 3;
            uint8_t g = ((pixel >> 5)  & 0x3F) << 2;
            uint8_t b = (pixel        & 0x1F) << 3;

            screenshotFile.write(b);
            screenshotFile.write(g);
            screenshotFile.write(r);
        }
        if (padding > 0) {
            screenshotFile.write(paddingBytes, padding);
        }
    }

    screenshotFile.close();
#if defined(SERIAL_DEBUG)
    Serial.println("Screen capture saved.");
#endif
    screenshotCaptureInProgress = false;
    return true;
}

#else

bool captureScreenshot() {
    if (screenshotCaptureInProgress) {
	    return false;
    }
    screenshotCaptureInProgress = true;
    String targetPath = get_next_screenshot_name();
    const char * path = targetPath.c_str();
    int w = TFT_WIDTH;
    int h = TFT_HEIGHT;
    int rowBytes = w * 3;
    int padding = (4 - (rowBytes % 4)) % 4;
    uint32_t fileSize = 54 + ((rowBytes + padding) * h);

    BMPHeader header = {
        0x4D42, fileSize, 0, 0, 54, 40, w, -h, 1, 24, 0, 0, 0, 0, 0, 0
    };

    File screenshotFile = SD.open(path, FILE_WRITE);
    if (!screenshotFile) {
#if defined(SERIAL_DEBUG)
        Serial.println("Failed to open file for writing!");
#endif
        screenshotCaptureInProgress = false;
        return false;
    }

    screenshotFile.write((uint8_t*)&header, sizeof(BMPHeader));

    uint8_t paddingBytes[3] = {0, 0, 0};

    uint8_t* ptr4Bit = (uint8_t*)bgCanvas.frameBuffer(0);
    if (ptr4Bit == nullptr) {
      screenshotCaptureInProgress = false;
      return false;
    }

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t totalPixelIndex = (y * w) + x;
            uint32_t byteIndex = totalPixelIndex / 2;

            uint8_t packedByte = ptr4Bit[byteIndex];
            uint8_t paletteIndex = 0;

            if (totalPixelIndex % 2 == 0) {
                paletteIndex = (packedByte >> 4) & 0x0F;
            } else {
                paletteIndex = packedByte & 0x0F;
            }

            uint16_t pixel565 = bgCanvas.getPaletteColor(paletteIndex);

            uint8_t r = ((pixel565 >> 11) & 0x1F) << 3;
            uint8_t g = ((pixel565 >> 5)  & 0x3F) << 2;
            uint8_t b = (pixel565         & 0x1F) << 3;

            screenshotFile.write(b);
            screenshotFile.write(g);
            screenshotFile.write(r);
        }

        if (padding > 0) {
            screenshotFile.write(paddingBytes, padding);
        }
    }
    screenshotFile.close();
#if defined(SERIAL_DEBUG)
    Serial.println("Screen capture saved.");
#endif
    screenshotCaptureInProgress = false;
    return true;
}
#endif

void processTerminalTouchScrolling(uint16_t x, uint16_t y) {
  if (y >= 0 && y <= TFT_HEIGHT_DRAW) {
      if (!touchHeld) {
          touchHeld = true;
          lastTouchY = y;
      } else {
          int deltaY = y - lastTouchY;

          if (deltaY >= CHAR_HEIGHT) {
              if (scrollOffset > 0) {
                  scrollOffset--;
                  redrawTerminal();
              }
              lastTouchY = y;
          }
          else if (deltaY <= -CHAR_HEIGHT) {
              int maxPossibleScroll = activeRowIndex - TERM_ROWS + 1;
              if (maxPossibleScroll < 0) maxPossibleScroll = 0;

              if (scrollOffset < maxPossibleScroll) {
                  scrollOffset++;
                  redrawTerminal();
              }
              lastTouchY = y;
          }
      }
  } else {
      touchHeld = false;
  }
}

void drawStatusBar() {
    tft.fillRect(0, STATUS_Y_START, TFT_WIDTH, STATUS_HEIGHT, TFT_BLACK);
    tft.drawFastHLine(0, STATUS_Y_START, TFT_WIDTH, TFT_DARKGREY);

    if (fKeysOverlayActive) {
        for (int i = 0; i < 5; i++) {
            int kX = i * (TFT_WIDTH/5);

            if (i > 0) {
                tft.drawFastVLine(kX, STATUS_Y_START + 3, STATUS_HEIGHT - 6, TFT_DARKGREY);
            }

            int strLenWidth = tft.textWidth(fKeyLabels[i]);
            int textX = kX + ((TFT_WIDTH/5) / 2) - (strLenWidth / 2);
            int textY = STATUS_Y_START + (STATUS_HEIGHT / 2) - (CHAR_HEIGHT / 4);

            tft.setTextColor(TFT_CYAN);
            tft.setCursor(textX, textY);
            tft.print(fKeyLabels[i]);
        }
    } else {
        for (int i = 0; i < 5; i++) {
            int kX = i * (TFT_WIDTH/5);

            if (i > 0) {
                tft.drawFastVLine(kX, STATUS_Y_START + 3, STATUS_HEIGHT - 6, TFT_DARKGREY);
            }

            int strLenWidth = tft.textWidth(fKeyLabelsDefault[i]);
            int textX = kX + ((TFT_WIDTH/5) / 2) - (strLenWidth / 2);
            int textY = STATUS_Y_START + (STATUS_HEIGHT / 2) - (CHAR_HEIGHT / 4);

            tft.setTextColor(TFT_CYAN);
            tft.setCursor(textX, textY);
            tft.print(fKeyLabelsDefault[i]);
	}
    }
#if defined(BOARD_JC3248)
     canvas_bridge->flush();
#endif
}

#if defined(ENABLE_JPEG)
void convert16BitTo4Bit(const uint16_t* input, uint32_t numPixels, uint8_t* output) {
    for (uint32_t i = 0; i < numPixels; i += 2) {
        uint16_t pixel1 = (input[i] << 8) | (input[i] >> 8);
        uint8_t p1 = getClosestPaletteIndex(pixel1);

        uint16_t pixel2 = 0;
        if (i + 1 < numPixels) {
            pixel2 = (input[i + 1] << 8) | (input[i + 1] >> 8);
        }
        uint8_t p2 = getClosestPaletteIndex(pixel2);

        output[i / 2] = (p1 << 4) | (p2 & 0x0F);
    }
}

bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
  if (y >= kernelAPI.termWidth or x >= kernelAPI.termHeight) return false;

  if (MATRIX_ACTIVE) {
    uint8_t *convmap = (uint8_t*)malloc((w*h)/2);
    convert16BitTo4Bit(bitmap, w*h, convmap);
#if defined(BOARD_JC3248)
    bgCanvas.pushPacked4BitImage(x, y, w, h, convmap);
#else
    bgCanvas.pushImage(x, y, w, h, (uint16_t*)convmap);
#endif
    free(convmap);
  } else {
    tft.pushImage(x, y, w, h, bitmap);
  }

  return true;
}

void loadJpegToScreen(const char* filename, int16_t xOut, int16_t yOut) {
  if (!sdAvailable()) { terminalPrintln("ERR: NO DISK"); return; }

  fixedFilename[0] = '\0';
  if (filename[0] != '/') {
    snprintf(fixedFilename, FILENAME_SIZE, "/%s", filename);
  } else {
    strncpy(fixedFilename, filename, FILENAME_SIZE - 1);
    fixedFilename[FILENAME_SIZE - 1] = '\0';
  }

  if (!SD.exists(fixedFilename)) {
    terminalPrintln("ERR: FILE NOT FOUND");
    return;
  }

  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(true);
  TJpgDec.setCallback(tft_output);

  uint32_t startTime = millis();

  TJpgDec.drawSdJpg(xOut, yOut, fixedFilename);
  if (MATRIX_ACTIVE) {
    bgCanvas.pushSprite(0, 0);
  }
#if defined(BOARD_JC3248)
  canvas_bridge->flush();
#endif

  uint32_t duration = millis() - startTime;
}
#endif

void trimCString(char* str) {
  int l = strlen(str);
  while(l > 0 && isspace((unsigned char)str[l-1])) str[--l] = '\0';
  int start = 0;
  while(str[start] && isspace((unsigned char)str[start])) start++;
  if(start > 0) memmove(str, str + start, l - start + 1);
}

int getVariable(const char* name) {
  char upperName[MAX_VAR_NAME_LEN];
  strncpy(upperName, name, MAX_VAR_NAME_LEN);
  upperName[MAX_VAR_NAME_LEN - 1] = '\0';
  for (int i = 0; upperName[i]; i++) upperName[i] = toupper((unsigned char)upperName[i]);

  for (int i = 0; i < variableCount; i++) {
    if (strcmp(sysVariables[i].name, upperName) == 0) return sysVariables[i].value;
  }
  return 0;
}

void setVariable(const char* name, int val) {
  char upperName[MAX_VAR_NAME_LEN];
  strncpy(upperName, name, MAX_VAR_NAME_LEN);
  upperName[MAX_VAR_NAME_LEN - 1] = '\0';
  for (int i = 0; upperName[i]; i++) upperName[i] = toupper((unsigned char)upperName[i]);

  for (int i = 0; i < variableCount; i++) {
    if (strcmp(sysVariables[i].name, upperName) == 0) { sysVariables[i].value = val; return; }
  }

  if (variableCount >= variableCapacity) {
    int newCapacity = (variableCapacity == 0) ? 8 : variableCapacity + 8;
    Variable* newMem = (Variable*)malloc(newCapacity * sizeof(Variable));
    if (!newMem) {
      terminalPrintln("ERR: OUT OF RAM (VARS)");
      return;
    }

    if (sysVariables != nullptr) {
      memcpy(newMem, sysVariables, variableCount * sizeof(Variable));
      free(sysVariables);
    }
    sysVariables = newMem;
    variableCapacity = newCapacity;
  }

  strncpy(sysVariables[variableCount].name, upperName, sizeof(sysVariables[variableCount].name));
  sysVariables[variableCount].value = val;
  variableCount++;
}

void setStringVariable(const char* name, const char* val) {
    char trimmedName[MAX_VAR_NAME_LEN];
    strncpy(trimmedName, name, MAX_VAR_NAME_LEN);
    trimmedName[MAX_VAR_NAME_LEN - 1] = '\0';
    trimCString(trimmedName);

    for (int i = 0; i < stringRegistryCount; i++) {
        if (strcmp(trimmedName, stringRegistry[i].name) == 0) {
            snprintf(stringRegistry[i].value, MAX_STR_LEN, "%s", val);
            return;
        }
    }

    if (stringRegistryCount >= stringRegistryCapacity) {
        int newCapacity = (stringRegistryCapacity == 0) ? 8 : stringRegistryCapacity + 8;
        StringVariable* newMem = (StringVariable*)malloc(newCapacity * sizeof(StringVariable));
        if (!newMem) {
            terminalPrintln("ERR: OUT OF RAM (STRINGS)");
            return;
        }

        if (stringRegistry != nullptr) {
            memcpy(newMem, stringRegistry, stringRegistryCount * sizeof(StringVariable));
            free(stringRegistry);
        }
        stringRegistry = newMem;
        stringRegistryCapacity = newCapacity;
    }

    snprintf(stringRegistry[stringRegistryCount].name, MAX_VAR_NAME_LEN, "%s", trimmedName);
    snprintf(stringRegistry[stringRegistryCount].value, MAX_STR_LEN, "%s", val);
    stringRegistryCount++;
}

const char* getStringVariable(const char* name) {
    char trimmedName[MAX_VAR_NAME_LEN];
    strncpy(trimmedName, name, MAX_VAR_NAME_LEN);
    trimmedName[MAX_VAR_NAME_LEN-1] = '\0';
    trimCString(trimmedName);

    for (int i = 0; i < stringRegistryCount; i++) {
        if (strcmp(trimmedName, stringRegistry[i].name) == 0) {
            return stringRegistry[i].value;
        }
    }
    return "";
}

#if defined(ENABLE_OLLAMA)
void clearConversationContext() {
    if (activeContext != NULL) {
        activeContext[0] = '\0';
    } else {
        memset(chatContext, 0, CONTEXT_BUF_SIZE);
    }
}
#endif

void kernel_getTouchState(TouchState* state) {
  if (state == NULL) return;

  uint16_t rawX = 0;
  uint16_t rawY = 0;

  if (tft.getTouch(&rawX, &rawY)) {

    if (rawX < 1)
	    rawX = 1;
    if (rawX > TFT_WIDTH - 1)
	    rawX = TFT_WIDTH - 1;
    if (rawY < 1)
	    rawY = 1;
    if (rawY > TFT_HEIGHT - 1)
	    rawY = TFT_HEIGHT - 1;

    if (rawY < KEYBOARD_Y_START) {
      state->isPressed = true;
      state->x = rawX;
      state->y = rawY;
      return;
    }
  }

  state->isPressed = false;
  state->x = -1;
  state->y = -1;
}

char getKeyPress(bool blocking) {
  unsigned long startTime = millis();
  uint16_t touchX = 0, touchY = 0;
  char pressedKey = 0;
  int maxDelay = KEY_FRAME_TIME;

  if (digitalRead(HARD_BREAK_PIN) == LOW) {
    unsigned long pressStartTime = millis();
    bool triggeredLongPress = false;

    while (digitalRead(HARD_BREAK_PIN) == LOW) {
      if (!triggeredLongPress && (millis() - pressStartTime >= 2000)) {
        triggeredLongPress = true;
      }
      delay(10);
    }

    if (triggeredLongPress) {
      captureScreenshot();
    }
  }

  if (tft.getTouch(&touchX, &touchY)) {

    if (touchX < 1)
      touchX = 1;
    if (touchX > TFT_WIDTH - 1)
      touchX = TFT_WIDTH - 1;
    if (touchY < 1)
      touchY = 1;
    if (touchY > TFT_HEIGHT - 1)
      touchY = TFT_HEIGHT - 1;

    if (touchY >= STATUS_Y_START && touchY < KEYBOARD_Y_START) {
      int fIndex = touchX / (TFT_WIDTH/5);

      if (fIndex >= 0 && fIndex <= 4) {
        pressedKey = fTable[fIndex];
        if (blocking) delay(KEY_REPEAT_DELAY);
      }
    }
    else if (touchY >= KEYBOARD_Y_START && touchY <= TFT_HEIGHT) {
      int localY = touchY - KEYBOARD_Y_START;
      int row = (localY / KEY_HEIGHT);
      int col = (touchX / KEY_WIDTH);

      if (row >= 0 && row < KEY_ROWS && col >= 0 && col < KEY_COLS) {
        pressedKey = symbolModeActive ? symbolLayout[row][col] : alphaLayout[row][col];
	if (!shiftPressed) {
	    char temp[2] = { pressedKey, '\0' };
	    String lKey = String(temp);
	    lKey.toLowerCase();
	    pressedKey = lKey.c_str()[0];
	}
        if (blocking) delay(KEY_REPEAT_DELAY);
        if (pressedKey == '\r') {
          pressedKey = 0;
          symbolModeActive = !symbolModeActive;
          drawKeyboard();
          drawStatusBar();
          delay(KEY_REPEAT_DELAY);
        }
      }
    }
    else if (touchY >= 0 && touchY <= STATUS_Y_START) {
       processTerminalTouchScrolling(touchX, touchY);
    }
  }

  unsigned long execTime = millis() - startTime;
  if (execTime > 0 && execTime < maxDelay) {
     delay(maxDelay - execTime);
  }
  return pressedKey;
}

void playBeep(int frequency, int durationMs) {
  digitalWrite(AUDIO_EN_PIN, LOW);
  tone(AUDIO_DATA_PIN, frequency);
  delay(durationMs);
  noTone(AUDIO_DATA_PIN);
  digitalWrite(AUDIO_EN_PIN, HIGH);
}

void setupSD() {
#if defined(BOARD_JC3248)
  SD_MMC.setPins(SYS_SD_CLK, SYS_SD_CMD, SYS_SD_D0);
#endif
}

void initSD() {
#if defined(BOARD_CYD)
  sdSPI.begin(SYS_SD_CLK, SYS_SD_D0, SYS_SD_CMD, SYS_SD_CS);
  if (!SD.begin(SYS_SD_CS, sdSPI, SPI_FREQUENCY)) {
    _sdAvailable = false;
  } else {
    _sdAvailable = true;
  }
#elif defined(BOARD_JC3248)
  if (!SD_MMC.begin("/sd", true)) {
    _sdAvailable = false;
  } else {
    _sdAvailable = true;
  }
#endif
}

void loadBuffer(const char* filename) {
  if (!sdAvailable()) { terminalPrintln("ERR: NO DISK"); return; }

  memset(fixedFilename, 0, FILENAME_SIZE);
  if (filename[0] != '/') {
    snprintf(fixedFilename, FILENAME_SIZE, "/%s", filename);
  } else {
    strncpy(fixedFilename, filename, FILENAME_SIZE);
    fixedFilename[FILENAME_SIZE - 1] = '\0';
  }

  File file = SD.open(fixedFilename);
  if (!file) { terminalPrintln("NOT FOUND"); return; }

  char line[MAX_LINE_LEN];
  int lineIdx = 0;

  while (file.available()) {
    char c = file.read();
    if (c == '\n' || lineIdx >= (int)MAX_LINE_LEN - 1) {
      line[lineIdx] = '\0';
      trimCString(line);
      terminalPrintln(line);
      lineIdx = 0;
    } else if (c != '\r') {
      line[lineIdx++] = c;
    }
  }
  file.close();
}

void loadFile(const char* filename) {
  terminalPrintln(filename);
  if (!sdAvailable()) { terminalPrintln("ERR: NO DISK"); return; }

  memset(fixedFilename, 0, FILENAME_SIZE);
  if (filename[0] != '/') {
    snprintf(fixedFilename, FILENAME_SIZE, "/%s", filename);
  } else {
    strncpy(fixedFilename, filename, FILENAME_SIZE);
    fixedFilename[FILENAME_SIZE - 1] = '\0';
  }

  File file = SD.open(fixedFilename);
  if (!file) { terminalPrintln("NOT FOUND"); return; }

  clearProgram();

  char line[MAX_LINE_LEN];
  int lineIdx = 0;

  while (file.available()) {
    char c = file.read();
    if (c == '\n' || lineIdx >= (int)MAX_LINE_LEN - 1) {
      line[lineIdx] = '\0';
      trimCString(line);

      if (strlen(line) > 0) {
        char* spaceIdx = strchr(line, ' ');
        if (spaceIdx != NULL) {
          *spaceIdx = '\0';
          int num = atoi(line);
          char* code = spaceIdx + 1;
          storeLine(num, code);
        }
      }
      lineIdx = 0;
    } else if (c != '\r') {
      line[lineIdx++] = c;
    }
  }
  file.close();
}

void saveBuffer(const char* filename) {
  if (!sdAvailable()) { terminalPrintln("ERR: NO DISK"); return; }

  memset(fixedFilename, 0, FILENAME_SIZE);
  if (filename[0] != '/') {
    snprintf(fixedFilename, FILENAME_SIZE, "/%s", filename);
  } else {
    strncpy(fixedFilename, filename, FILENAME_SIZE);
    fixedFilename[FILENAME_SIZE - 1] = '\0';
  }

  SD.remove(fixedFilename);
  File file = SD.open(fixedFilename, FILE_WRITE);

  if (!file) { terminalPrintln("WRITE FAILED"); return; }

  for (int i = 0; i < activeRowIndex-1; i++) {
    file.println(terminalBuffer[i]);
  }
  file.close();
  memset(logBuf, 0, TERM_COLS);
  snprintf(logBuf, TERM_COLS, "SAVED TO %s... ", fixedFilename);
  terminalPrint(logBuf);

  terminalPrintln("OK.");
}

void clearProgram() {
  if (programMemory != nullptr) { free(programMemory); programMemory = nullptr; }
  programLineCapacity = 0;
  programLineCount = 0;

  if (sysVariables != nullptr) { free(sysVariables); sysVariables = nullptr; }
  variableCapacity = 0;
  variableCount = 0;

  if (stringRegistry != nullptr) { free(stringRegistry); stringRegistry = nullptr; }
  stringRegistryCapacity = 0;
  stringRegistryCount = 0;

  for (int i = 0; i < SYSTEM_RAM_SIZE; i++) {
    systemRAM[i] = 0;
  }
  stackPointer = 0;
  forStackPointer = 0;
}

void saveFile(const char* filename) {
  if (!sdAvailable()) { terminalPrintln("ERR: NO DISK"); return; }

  memset(fixedFilename, 0, FILENAME_SIZE);
  if (filename[0] != '/') {
    snprintf(fixedFilename, FILENAME_SIZE, "/%s", filename);
  } else {
    strncpy(fixedFilename, filename, FILENAME_SIZE);
    fixedFilename[FILENAME_SIZE - 1] = '\0';
  }

  memset(logBuf, 0, TERM_COLS);
  snprintf(logBuf, TERM_COLS, "SAVING TO %s... ", fixedFilename);
  terminalPrint(logBuf);
  SD.remove(fixedFilename);
  File file = SD.open(fixedFilename, FILE_WRITE);

  if (!file) { terminalPrintln("WRITE FAILED"); return; }

  for (int i = 0; i < programLineCount; i++) {
    file.print(programMemory[i].lineNumber);
    file.print(" ");
    file.println(programMemory[i].code);
  }
  file.close();
  terminalPrintln("OK.");
}

void storeLine(int num, const char* codeLine) {
  char cleanLine[MAX_LINE_LEN];
  strncpy(cleanLine, codeLine, MAX_LINE_LEN);
  cleanLine[MAX_LINE_LEN - 1] = '\0';
  trimCString(cleanLine);

  if (strlen(cleanLine) == 0) {
    for (int i = 0; i < programLineCount; i++) {
      if (programMemory[i].lineNumber == num) {
        for (int j = i; j < programLineCount - 1; j++) {
          programMemory[j] = programMemory[j + 1];
        }
        programLineCount--;

        if (programLineCount > 0 && programLineCount <= programLineCapacity - 8) {
          int newCapacity = programLineCapacity - 8;
          ProgramLine* newMem = (ProgramLine*)malloc(newCapacity * sizeof(ProgramLine));
          if (newMem) {
            memcpy(newMem, programMemory, programLineCount * sizeof(ProgramLine));
            free(programMemory);
            programMemory = newMem;
            programLineCapacity = newCapacity;
          }
        } else if (programLineCount == 0) {
          free(programMemory);
          programMemory = nullptr;
          programLineCapacity = 0;
        }
        return;
      }
    }
    return;
  }

  for (int i = 0; i < programLineCount; i++) {
    if (programMemory[i].lineNumber == num) {
      strncpy(programMemory[i].code, cleanLine, MAX_LINE_LEN);
      programMemory[i].code[MAX_LINE_LEN - 1] = '\0';
      return;
    }
  }

  if (programLineCount >= programLineCapacity) {
    int newCapacity = (programLineCapacity == 0) ? 8 : programLineCapacity + 8;
    ProgramLine* newMem = (ProgramLine*)malloc(newCapacity * sizeof(ProgramLine));
    if (!newMem) {
      terminalPrintln("ERR: OUT OF RAM");
      return;
    }

    if (programMemory != nullptr) {
      memcpy(newMem, programMemory, programLineCount * sizeof(ProgramLine));
      free(programMemory);
    }
    programMemory = newMem;
    programLineCapacity = newCapacity;
  }

  int insertPos = programLineCount;
  for (int i = 0; i < programLineCount; i++) {
    if (programMemory[i].lineNumber > num) { insertPos = i; break; }
  }
  for (int i = programLineCount; i > insertPos; i--) {
    programMemory[i] = programMemory[i - 1];
  }

  programMemory[insertPos].lineNumber = num;
  strncpy(programMemory[insertPos].code, cleanLine, MAX_LINE_LEN);
  programMemory[insertPos].code[MAX_LINE_LEN - 1] = '\0';
  programLineCount++;
}

void listProgramRange(int start, int end) {
  if (programLineCount == 0) { terminalPrintln("NO PROG."); return; }
  int printedCount = 0;
  char listBuf[MAX_LINE_LEN];
  for (int i = 0; i < programLineCount; i++) {
    int currentNum = programMemory[i].lineNumber;
    if (currentNum >= start && currentNum <= end) {
      snprintf(listBuf, MAX_LINE_LEN, "%d %s", currentNum, programMemory[i].code);
      terminalPrintln(listBuf);
      printedCount++;
    }
  }
  if (printedCount == 0) terminalPrintln("LINE NOT FOUND.");
}

void listProgram() {
  if (programLineCount == 0) { terminalPrintln("NO PROG."); return; }
  char listBuf[MAX_LINE_LEN];
  for (int i = 0; i < programLineCount; i++) {
    snprintf(listBuf, MAX_LINE_LEN, "%d %s", programMemory[i].lineNumber, programMemory[i].code);
    terminalPrintln(listBuf);
  }
}

void executeProgram() {
  int currentIdx = 0;
  variableCount = 0;
  memset(logBuf, 0, TERM_COLS);

  while (currentIdx < programLineCount) {
    if (digitalRead(HARD_BREAK_PIN) == LOW) {
      unsigned long pressStartTime = millis();
      bool triggeredLongPress = false;

      while (digitalRead(HARD_BREAK_PIN) == LOW) {
        if (!triggeredLongPress && (millis() - pressStartTime >= 2000)) {
          triggeredLongPress = true;
        }
        delay(10);
      }

      if (triggeredLongPress) {
        captureScreenshot();
      } else {
        if (millis() - pressStartTime > 50) {
          snprintf(logBuf,
                   TERM_COLS,
                   "\nBREAK AT LINE %d",
                   programMemory[currentIdx].lineNumber);
          terminalPrintln(logBuf);
          break;
        }
      }
    }

    int trackingIdx = currentIdx;
    if (!runMultiStatementLine(programMemory[currentIdx].code, trackingIdx)) {
      snprintf(logBuf, TERM_COLS, "HALT AT %d", programMemory[currentIdx].lineNumber);
      terminalPrintln(logBuf);
      break;
    }

    if (trackingIdx == currentIdx) {
      currentIdx++;
    } else {
      currentIdx = trackingIdx;
    }
    delay(1);
  }
}

void redrawTerminal() {
  for (int r = 0; r < TERM_ROWS; r++) {
    if (MATRIX_ACTIVE) {
      bgCanvas.setCursor(0, r * CHAR_HEIGHT);
    } else {
      tft.setCursor(0, r * CHAR_HEIGHT);
    }
    int targetMemoryRow = scrollOffset + r;

    if (targetMemoryRow < TOTAL_ROWS && terminalBuffer[targetMemoryRow][0] != '\0') {

      int startX = scrollOffsetX;
      int lineLen = strlen(terminalBuffer[targetMemoryRow]);
      int printedCharsCount = 0;

      if (startX < lineLen) {
        int c = startX;
        while (terminalBuffer[targetMemoryRow][c] != '\0' && (c - startX) < TERM_COLS) {
          int charColorId = colorBuffer[targetMemoryRow][c];
          if (charColorId == 0) {
            if (MATRIX_ACTIVE) {
              bgCanvas.setTextColor(currentActivePaletteId, currentActiveBgPaletteId);
            } else {
              tft.setTextColor(getPaletteColor(currentActivePaletteId), getPaletteColor(currentActiveBgPaletteId));
            }
          } else {
            if (MATRIX_ACTIVE) {
              bgCanvas.setTextColor(charColorId, currentActiveBgPaletteId);
            } else {
              tft.setTextColor(getPaletteColor(charColorId), getPaletteColor(currentActiveBgPaletteId));
            }
          }

          if (MATRIX_ACTIVE) {
            bgCanvas.print(terminalBuffer[targetMemoryRow][c]);
          } else {
            tft.print(terminalBuffer[targetMemoryRow][c]);
          }
          c++;
          printedCharsCount++;
        }
      }

      int textPixelWidth = printedCharsCount * CHAR_WIDTH;
      if (textPixelWidth < TFT_WIDTH_DRAW) {
        if (MATRIX_ACTIVE) {
          bgCanvas.fillRect(textPixelWidth, r * CHAR_HEIGHT, TFT_WIDTH_DRAW - textPixelWidth, CHAR_HEIGHT, currentActiveBgPaletteId);
        } else {
          tft.fillRect(textPixelWidth, r * CHAR_HEIGHT, TFT_WIDTH_DRAW - textPixelWidth, CHAR_HEIGHT, getPaletteColor(currentActiveBgPaletteId));
        }
      }
    } else {
      if (MATRIX_ACTIVE) {
        bgCanvas.fillRect(0, r * CHAR_HEIGHT, TFT_WIDTH_DRAW, CHAR_HEIGHT, currentActiveBgPaletteId);
      } else {
        tft.fillRect(0, r * CHAR_HEIGHT, TFT_WIDTH_DRAW, CHAR_HEIGHT, getPaletteColor(currentActiveBgPaletteId));
      }
    }
  }
  if (MATRIX_ACTIVE) {
     bgCanvas.pushSprite(0, 0);
  } else {
#if defined(BOARD_JC3248)
     canvas_bridge->flush();
#endif
  }
}

void terminalPrintln(const char* text) {
  if (text != NULL && strlen(text) > 0) {
    terminalPrint(text);
  }

  activeRowIndex++;
  cursorX = 0;

  if (activeRowIndex >= TOTAL_ROWS) {
    for (int i = 0; i < TOTAL_ROWS - 1; i++) {
      strcpy(terminalBuffer[i], terminalBuffer[i + 1]);
      memmove(colorBuffer[i], colorBuffer[i + 1], TERM_COLS);
    }
    memset(terminalBuffer[TOTAL_ROWS-1], 0, TERM_COLS + 1);
    memset(colorBuffer[TOTAL_ROWS-1], 0, TERM_COLS);
    activeRowIndex = TOTAL_ROWS - 1;
  }

  if (activeRowIndex >= TERM_ROWS) {
      scrollOffset = activeRowIndex - TERM_ROWS + 1;
  } else {
      scrollOffset = 0;
  }

  redrawTerminal();
  cursorY = (activeRowIndex - scrollOffset) * CHAR_HEIGHT;
}

void terminalPrint(const char* text) {
  int textLen = strlen(text);
  for (int i = 0; i < textLen; i++) {
    int currentLen = strlen(terminalBuffer[activeRowIndex]);
    if (currentLen >= TERM_COLS or text[i] == '\n') {
      activeRowIndex++;

      if (activeRowIndex >= TOTAL_ROWS) {
        for (int r = 0; r < TOTAL_ROWS - 1; r++) {
          strcpy(terminalBuffer[r], terminalBuffer[r + 1]);
          memmove(colorBuffer[r], colorBuffer[r + 1], TERM_COLS);
        }
        memset(terminalBuffer[TOTAL_ROWS-1], 0, TERM_COLS + 1);
        memset(colorBuffer[TOTAL_ROWS-1], 0, TERM_COLS);
        activeRowIndex = TOTAL_ROWS - 1;
      }
      currentLen = 0;
    }

    if (text[i] != '\n') {
      terminalBuffer[activeRowIndex][currentLen] = text[i];
      terminalBuffer[activeRowIndex][currentLen + 1] = '\0';

      colorBuffer[activeRowIndex][currentLen] = (uint8_t)currentActivePaletteId;
    }
  }

  if (activeRowIndex >= TERM_ROWS) {
      scrollOffset = activeRowIndex - TERM_ROWS + 1;
  } else {
      scrollOffset = 0;
  }

  redrawTerminal();

  if (MATRIX_ACTIVE) {
    cursorX = bgCanvas.textWidth(terminalBuffer[activeRowIndex]);
  } else {
    cursorX = tft.textWidth(terminalBuffer[activeRowIndex]);
  }
  cursorY = (activeRowIndex - scrollOffset) * CHAR_HEIGHT;
}

void terminalPrintAt(int x, int y, const char* text) {
  if (text == NULL || x < 0 || y < 0) {
    return;
  }

  int pixelX = x * CHAR_WIDTH;
  int pixelY = y * CHAR_HEIGHT;

  if (pixelX >= TFT_WIDTH_DRAW || pixelY >= TERM_ROWS * CHAR_HEIGHT) {
    return;
  }

  if (MATRIX_ACTIVE) {
    bgCanvas.setTextColor(currentActivePaletteId, currentActiveBgPaletteId);
    bgCanvas.setCursor(pixelX, pixelY);
    bgCanvas.print(text);

    bgCanvas.pushSprite(0, 0);
  }
  else {
    tft.setTextColor(getPaletteColor(currentActivePaletteId), getPaletteColor(currentActiveBgPaletteId));
    tft.setCursor(pixelX, pixelY);
    tft.print(text);

#if defined(BOARD_JC3248)
    canvas_bridge->flush();
#endif
  }
}

void drawKeyboard() {
  tft.setTextColor(TFT_WHITE, TFT_BLUE);

  for (int r = 0; r < KEY_ROWS; r++) {
    for (int c = 0; c < KEY_COLS; c++) {
      int x = c * KEY_WIDTH;
      int y = KEYBOARD_Y_START + (r * KEY_HEIGHT);

      if (symbolModeActive && r == 3 && c >= 2 && c <= 7) {
        if (c == 2) {
          tft.drawRect(x, y, KEY_WIDTH * 6, KEY_HEIGHT, TFT_DARKGREY);
          tft.fillRect(x + 1, y + 1, (KEY_WIDTH * 6) - 2, KEY_HEIGHT - 2, TFT_BLUE);
          tft.drawString("  SPACE ", x + (KEY_WIDTH * 2), y + KEY_Y_OFFSET);
        }
        continue;
      }

      tft.drawRect(x, y, KEY_WIDTH, KEY_HEIGHT, TFT_DARKGREY);
      tft.fillRect(x + 1, y + 1, KEY_WIDTH - 2, KEY_HEIGHT - 2, TFT_BLUE);
      char key = symbolModeActive ? symbolLayout[r][c] : alphaLayout[r][c];
      if (key == '\n') {
        tft.drawString("RET", x + (KEY_X_OFFSET/2), y + KEY_Y_OFFSET);
      } else if (key == '\t') {
        tft.drawString("SHF", x + (KEY_X_OFFSET/2), y + KEY_Y_OFFSET);
      } else if (key == '\r') {
        if (symbolModeActive) tft.drawString("ALP", x + (KEY_X_OFFSET/2), y + KEY_Y_OFFSET);
        else tft.drawString("SYM", x + (KEY_X_OFFSET/2), y + KEY_Y_OFFSET);
      } else if (key == ' ') {
        if (!symbolModeActive && c == 7) tft.drawString("SPC", x + (KEY_X_OFFSET/2), y + KEY_Y_OFFSET);
      } else {
	char temp[2];
	temp[0] = key;
	temp[1] = '\0';
	if (!shiftPressed) {
	    String lKey = String(temp);
	    lKey.toLowerCase();
            tft.drawString((char*)lKey.c_str(), x + KEY_X_OFFSET, y + KEY_Y_OFFSET);
	} else {
            tft.drawString((char*)temp, x + KEY_X_OFFSET, y + KEY_Y_OFFSET);
	}
      }
    }
  }
#if defined(BOARD_JC3248)
     canvas_bridge->flush();
#endif
  tft.setTextColor(currentActivePaletteId, currentActiveBgPaletteId);
}

void renderFullWrappedInputLine() {
    char fullLineText[INPUT_BUF_SIZE + PROMPT_SIZE + CURSOR_SIZE + 4];
    snprintf(fullLineText, sizeof(fullLineText), "%s", currentPrompt);

    strncat(fullLineText, inputBuffer, inputCursorPos);
    strcat(fullLineText, cursor);
    strcat(fullLineText, inputBuffer + inputCursorPos);

    int totalChars = strlen(fullLineText);

    int startRow = activeRowIndex;
    memset(terminalBuffer[startRow], 0, TERM_COLS + 1);
    memset(colorBuffer[startRow], 0, TERM_COLS);

    int charIdx = 0;
    int currentRow = startRow;

    while (charIdx < totalChars && currentRow < TOTAL_ROWS) {
        int chunkLen = min((int)TERM_COLS, totalChars - charIdx);
        strncpy(terminalBuffer[currentRow], fullLineText + charIdx, chunkLen);
        terminalBuffer[currentRow][chunkLen] = '\0';

        for (int i = 0; i < chunkLen; i++) {
            colorBuffer[currentRow][i] = (uint8_t)currentActivePaletteId;
        }

        charIdx += TERM_COLS;
        if (charIdx < totalChars) {
            currentRow++;
            if (currentRow < TOTAL_ROWS) {
                memset(terminalBuffer[currentRow], 0, TERM_COLS + 1);
                memset(colorBuffer[currentRow], 0, TERM_COLS);
            }
        }
    }

    if (currentRow >= TERM_ROWS) {
        scrollOffset = currentRow - TERM_ROWS + 1;
    } else {
        scrollOffset = 0;
    }
    if (cursorX < tft.textWidth(terminalBuffer[currentRow]) and cursorY > (currentRow - scrollOffset) * CHAR_HEIGHT) {
        terminalBuffer[activeRowIndex+1][0] = '\0';
    }

    redrawTerminal();

    if (MATRIX_ACTIVE) {
      cursorX = bgCanvas.textWidth(terminalBuffer[currentRow]);
    } else {
      cursorX = tft.textWidth(terminalBuffer[currentRow]);
    }
    cursorY = (currentRow - scrollOffset) * CHAR_HEIGHT;
}

void handleKeyPress(char key) {
    int inputLen = strlen(inputBuffer);

    // Return
    if (key == '\n') {
      inputCursorPos = strlen(inputBuffer);
      renderFullWrappedInputLine();
      if (inputCursorPos >= (TERM_COLS - strlen(currentPrompt))) {
	 activeRowIndex++;
      }
      int len = strlen(terminalBuffer[activeRowIndex]);
      if (len > 0) {
        terminalBuffer[activeRowIndex][len - 1] = '\0';
      }
      terminalPrintln("");
      inputCursorPos = 0;
      return;
    }

    // Left
    else if (key == TKN_F1) {
        if (inputCursorPos > 0) {
            inputCursorPos--;
            renderFullWrappedInputLine();
        }
        return;
    }

    // Right
    else if (key == TKN_F2) {
        if (inputCursorPos < inputLen) {
            inputCursorPos++;
            renderFullWrappedInputLine();
        }
        return;
    }

    // Escape
    else if (key == TKN_F3) {
      inputCursorPos = strlen(inputBuffer);
      renderFullWrappedInputLine();
      if (inputCursorPos >= (TERM_COLS - strlen(currentPrompt))) {
	 activeRowIndex++;
      }
      memset(inputBuffer, 0, INPUT_BUF_SIZE);
      int len = strlen(terminalBuffer[activeRowIndex]);
      if (len > 0) {
        terminalBuffer[activeRowIndex][len - 1] = '\0';
      }
      terminalPrintln("");
      inputCursorPos = 0;
      terminalPrint(currentPrompt);
      terminalPrint(cursor);
      return;
    }

    // Delete
    else if (key == TKN_F4) {
      if (inputCursorPos < inputLen) {
        int elementsToShift = inputLen - inputCursorPos;
        memmove(&inputBuffer[inputCursorPos], &inputBuffer[inputCursorPos + 1], elementsToShift);
        renderFullWrappedInputLine();
      }
      return;
    }

    // Backspace
    else if (key == TKN_F5) {
        if (inputCursorPos > 0) {
            int elementsToShift = inputLen - inputCursorPos + 1;
            memmove(&inputBuffer[inputCursorPos - 1], &inputBuffer[inputCursorPos], elementsToShift);
            inputCursorPos--;
            renderFullWrappedInputLine();
        }
        return;
    }

    // Shift
    else if (key == '\t') {
	shiftPressed = !shiftPressed;
	drawKeyboard();
	delay(300);
        return;
    }

    // Alphanumeric or symbol
    else if (key >= 32 && key <= 126) {
        if (inputLen < (INPUT_BUF_SIZE - strlen(currentPrompt) - strlen(cursor))) {
            int elementsToShift = inputLen - inputCursorPos + 1;
            memmove(&inputBuffer[inputCursorPos + 1], &inputBuffer[inputCursorPos], elementsToShift);
            inputBuffer[inputCursorPos] = key;
            colorBuffer[activeRowIndex][inputCursorPos] = currentActivePaletteId;
            inputCursorPos++;
            renderFullWrappedInputLine();
        }
    }
}

struct ExecTaskParams {
  uint8_t* codeBuffer;
  uint8_t* dataBuffer;
  MicroDosAPI* api;
  volatile bool* isRunning;
  int argc;
  char** argv;
  int* exitCode;
  uint32_t entryOffset;
  uint32_t dramSize;
  TaskHandle_t hostTaskHandle;
};

struct MDBHeader {
    uint32_t dramSize;
    uint32_t iramSize;
    uint32_t entryOffset;
    uint32_t gotFileOffset;
};

void nativeBinaryTaskWorker(void* pvParameters) {
  delay(100);
  ExecTaskParams* params = (ExecTaskParams*)pvParameters;

  uint32_t trueEntryAddress = (uint32_t)params->codeBuffer + (params->entryOffset - sizeof(MDBHeader));

  typedef int (*AppEntryPoint)(int argc, char** argv, MicroDosAPI* api);
  AppEntryPoint run_app = (AppEntryPoint)trueEntryAddress;

  int runtimeExitStatus = run_app(params->argc, params->argv, params->api);

  if (params->exitCode)   *(params->exitCode) = runtimeExitStatus;

  volatile bool* syncFlag = params->isRunning;

  if (syncFlag) {
      *syncFlag = false;
  }

  vTaskDelete(NULL);
}

void printLogo() {
  kernelAPI.clear();
  uint32_t freeRam = ESP.getFreeHeap();
  memset(logBuf, 0, TERM_COLS);
  snprintf(logBuf, TERM_COLS, "ESP32 MICRO-DOS %u BYTES FREE", freeRam);
  terminalPrintln(logBuf);
  terminalPrintln("READY.");
}

bool matchFuncBounds(const char* str, const char* prefix, int prefixLen, int &innerLen) {
  int totalLen = strlen(str);
  if (totalLen >= prefixLen + 1 && strncmp(str, prefix, prefixLen) == 0 && str[totalLen - 1] == ')') {
    innerLen = totalLen - prefixLen - 1;
    return true;
  }
  return false;
}

int evaluateExpression(const char* rawExpr) {
  char expr[MAX_LINE_LEN];
  strncpy(expr, rawExpr, MAX_LINE_LEN);
  expr[MAX_LINE_LEN - 1] = '\0';
  trimCString(expr);

  int len = strlen(expr);
  if (len == 0) return 0;

  int opIdx = -1; char foundOp = ' '; int parenDepth = 0;
  for (int i = len - 1; i >= 0; i--) {
    char c = expr[i];
    if (c == ')') parenDepth++;
    else if (c == '(') parenDepth--;
    else if (parenDepth == 0 && (c == '+' || c == '-')) {
      opIdx = i; foundOp = c; break;
    }
  }

  if (opIdx == -1) {
    parenDepth = 0;
    for (int i = len - 1; i >= 0; i--) {
      char c = expr[i];
      if (c == ')') parenDepth++;
      else if (c == '(') parenDepth--;
      else if (parenDepth == 0 && (c == '*' || c == '/' || c == '%')) {
        opIdx = i; foundOp = c; break;
      }
    }
  }

  if (opIdx != -1) {
    expr[opIdx] = '\0';
    int leftVal = evaluateExpression(expr);
    int rightVal = evaluateExpression(expr + opIdx + 1);
    switch (foundOp) {
      case '+': return leftVal + rightVal;
      case '-': return leftVal - rightVal;
      case '*': return leftVal * rightVal;
      case '/': return (rightVal != 0) ? leftVal / rightVal : 0;
      case '%': return (rightVal != 0) ? leftVal % rightVal : 0;
    }
  }

  if (strcasecmp(expr, "TRUE") == 0)  return 1;
  if (strcasecmp(expr, "FALSE") == 0) return 0;

  if (strcasecmp(expr, "TERMWIDTH") == 0)  return TFT_WIDTH_DRAW;
  if (strcasecmp(expr, "TERMHEIGHT") == 0) return TFT_HEIGHT_DRAW;

  if (strcmp(expr, "RND") == 0) {
    return random(0, 100);
  }

  int innerLen = 0;
  if (matchFuncBounds(expr, "RND(", 4, innerLen)) {
    expr[4 + innerLen] = '\0';
    int limit = evaluateExpression(expr + 4);
    return (limit > 0) ? random(0, limit) : 0;
  }

  if (matchFuncBounds(expr, "INT(", 4, innerLen)) {
    expr[4 + innerLen] = '\0';
    return evaluateExpression(expr + 4);
  }

  if (matchFuncBounds(expr, "SQR(", 4, innerLen)) {
    expr[4 + innerLen] = '\0';
    int val = evaluateExpression(expr + 4);
    return (val > 0) ? (int)sqrt(val) : 0;
  }

  if (matchFuncBounds(expr, "SIN(", 4, innerLen)) {
    expr[4 + innerLen] = '\0';
    return (int)(sin(evaluateExpression(expr + 4) * DEG_TO_RAD) * 100.0);
  }

  if (matchFuncBounds(expr, "COS(", 4, innerLen)) {
    expr[4 + innerLen] = '\0';
    return (int)(cos(evaluateExpression(expr + 4) * DEG_TO_RAD) * 100.0);
  }

  if (matchFuncBounds(expr, "LN(", 3, innerLen)) {
    expr[3 + innerLen] = '\0';
    int val = evaluateExpression(expr + 3);
    return (val > 0) ? (int)(log(val) * 100.0) : 0;
  }

  if (matchFuncBounds(expr, "PEEK(", 5, innerLen)) {
    expr[5 + innerLen] = '\0';
    int address = evaluateExpression(expr + 5);
    if (address >= 0 && address < SYSTEM_RAM_SIZE) return systemRAM[address];
    terminalPrintln("ERR: RAM OUT OF BOUNDS"); return 0;
  }

  if (matchFuncBounds(expr, "INREAD(", 7, innerLen)) {
    expr[7 + innerLen] = '\0';
    int pin = evaluateExpression(expr + 7);
    if (pin != 5 && pin != 12 && pin != 13 && pin != 14 && pin != 15 && pin != 18 && pin != 19 && pin != 23) {
      if (pin == 34 || pin == 35 || pin == 36 || pin == 39) {
        return analogRead(pin);
      } else {
        return digitalRead(pin);
      }
    }
    terminalPrintln("ERR: RESERVED CORE BUS PIN");
    return 0;
  }

  if (matchFuncBounds(expr, "VAL(", 4, innerLen)) {
    expr[4 + innerLen] = '\0';
    char* inner = expr + 4;
    trimCString(inner);
    int ilen = strlen(inner);
    if (ilen > 0 && inner[ilen - 1] == '$') {
      return atoi(getStringVariable(inner));
    }
    if (ilen >= 2 && inner[0] == '"' && inner[ilen - 1] == '"') {
      inner[ilen - 1] = '\0';
      return atoi(inner + 1);
    }
  }

  if (len >= 2 && expr[0] == '(' && expr[len - 1] == ')') {
    expr[len - 1] = '\0';
    return evaluateExpression(expr + 1);
  }

  if (len > 0 && isAlpha((unsigned char)expr[0])) {
    bool validVar = true;
    for (int i = 1; i < len; i++) {
      if (!isAlphaNumeric((unsigned char)expr[i])) { validVar = false; break; }
    }
    if (validVar) return getVariable(expr);
  }

  return atoi(expr);
}

bool runMultiStatementLine(const char* fullLine, int &nextIdx) {
  char cleanLine[MAX_LINE_LEN + PROMPT_SIZE + CURSOR_SIZE];
  strncpy(cleanLine, fullLine, (MAX_LINE_LEN + PROMPT_SIZE + CURSOR_SIZE));
  cleanLine[(MAX_LINE_LEN + PROMPT_SIZE + CURSOR_SIZE) - 1] = '\0';
  trimCString(cleanLine);

  bool res = true;
  int totalLen = (MAX_LINE_LEN + PROMPT_SIZE + CURSOR_SIZE);
  if (totalLen == 0) return res;

  bool inQuotes = false;
  int startIdx = 0;

  for (int i = 0; i < totalLen; i++) {
    char c = cleanLine[i];
    if (c == '"') inQuotes = !inQuotes;

    if ((c == ':' && !inQuotes) || i == totalLen - 1) {
      int endIdx = (c == ':' && !inQuotes) ? i : i + 1;

      char statement[MAX_LINE_LEN];
      int chunkLen = endIdx - startIdx;
      if (chunkLen >= (int)MAX_LINE_LEN) chunkLen = MAX_LINE_LEN - 1;

      strncpy(statement, cleanLine + startIdx, chunkLen);
      statement[chunkLen] = '\0';
      trimCString(statement);

      if (strlen(statement) > 0) {
        int dummyIdx = nextIdx;
        res = runSingleLine(statement, dummyIdx);
        if (!res) return res;

        if (dummyIdx != nextIdx) {
          nextIdx = dummyIdx;
          return res;
        }
      }
      startIdx = i + 1;
    }
  }
  return res;
}

void stripQuotes(char* str) {
  int i = 0, j = 0;
  while (str[i]) {
    if (str[i] != '"') {
      str[j++] = str[i];
    }
    i++;
  }
  str[j] = '\0';
}

void printMemoryMap(bool showVars) {
  uint32_t totalFree = ESP.getFreeHeap();

  uint32_t largestBlock = 0;
#if defined(ESP32) || defined(ARDUINO_ARCH_ESP32)
  largestBlock = ESP.getMaxAllocHeap();
#else
  largestBlock = totalFree;
#endif

  uint32_t progSize   = programLineCapacity * sizeof(ProgramLine);
  uint32_t numVarSize = variableCapacity * sizeof(Variable);
  uint32_t strRegSize = stringRegistryCapacity * sizeof(StringVariable);
  uint32_t totalAllocatedEngineBytes = progSize + numVarSize + strRegSize;

  char outBuf[MAX_LINE_LEN];
  terminalPrintln("");
  terminalPrintln("========= MICRODOS CORE HEAP ==========");

  snprintf(outBuf, sizeof(outBuf), "TOTAL LIVE FREE RAM : %u BYTES", totalFree);
  terminalPrintln(outBuf);
  snprintf(outBuf, sizeof(outBuf), "LARGEST BLOCK FREE  : %u BYTES", largestBlock);
  terminalPrintln(outBuf);

  if (totalFree > 0 && largestBlock < (totalFree / 2)) {
    terminalPrintln("WARNING: HEAP FRAGMENTATION IS HIGH");
  } else {
    terminalPrintln("HEAP STATUS         : HEALTHY\n");
  }

  terminalPrintln("------ ENGINE DYNAMIC ALLOCATIONS ------");
  terminalPrintln("TARGET   SLOTS   CAPACITY   HEAP SIZE");

  snprintf(outBuf, sizeof(outBuf), "PROG_MEM : %-6d %-9d %u Bytes", programLineCount, programLineCapacity, progSize);
  terminalPrintln(outBuf);

  snprintf(outBuf, sizeof(outBuf), "NUM_VARS : %-6d %-9d %u Bytes", variableCount, variableCapacity, numVarSize);
  terminalPrintln(outBuf);

  snprintf(outBuf, sizeof(outBuf), "STR_REG  : %-6d %-9d %u Bytes", stringRegistryCount, stringRegistryCapacity, strRegSize);
  terminalPrintln(outBuf);

  if (showVars) {
    terminalPrintln("");
    terminalPrintln("- ACTIVE INTERPRETER VARIABLE REGISTRY -");
    if (variableCount == 0 && stringRegistryCount == 0) {
      terminalPrintln("(NO VARIABLES INITIALIZED YET)");
    } else {
      if (variableCount > 0) {
        terminalPrintln("[ NUMERIC VARS ]");
        for (int i = 0; i < variableCount; i++) {
          snprintf(outBuf, sizeof(outBuf), "  %s = %d", sysVariables[i].name, sysVariables[i].value);
          terminalPrintln(outBuf);
        }
      }
      if (stringRegistryCount > 0) {
        terminalPrintln("[ STRING VARS ]");
        for (int i = 0; i < stringRegistryCount; i++) {
          snprintf(outBuf, sizeof(outBuf), "  %s$ = \"%s\"", stringRegistry[i].name, stringRegistry[i].value);
          terminalPrintln(outBuf);
        }
      }
    }
  }
  terminalPrintln("=======================================");
}

#if defined(ENABLE_PICOC)

void verifyCBuffer(const char* c_source, char* errorBuf, int errorBufSize) {

    PicocInitialize(&pc, 16 * 1024);
    PicocIncludeAllSystemHeaders(&pc);

    if (setjmp(pc.PicocExitBuf) == 0) {
        PicocParseForErrors(&pc, "ollama_live.c", c_source, strlen(c_source), TRUE, TRUE, TRUE, FALSE, errorBuf, errorBufSize);
    }

    PicocCleanup(&pc);
    return;
}

int executeCBuffer(const char* c_source) {
    int runStatus = 0;

    PicocInitialize(&pc, 16 * 1024);
    PicocIncludeAllSystemHeaders(&pc);

    if (setjmp(pc.HostExitBuf) == 0) {
        PicocParse(&pc, "ollama_live.c", c_source, strlen(c_source), TRUE, TRUE, TRUE, FALSE);
	if (strstr(c_source, "main(") != NULL)
            PicocCallMain(&pc, 0, NULL);
        runStatus = 1;
    } else {
        runStatus = 0;
    }

    PicocCleanup(&pc);
    return runStatus;
}

void executeCProgram(const char* filename) {
    if (filename[0] == '\0') {
        PicocInitialize(&pc, 16 * 1024);
        PicocIncludeAllSystemHeaders(&pc);
	if (setjmp(pc.HostExitBuf) == 0) {
            PicocParseInteractive(&pc);
	}
        PicocCleanup(&pc);
        return;
    }

    if (!sdAvailable()) {
        terminalPrintln("ERR: NO DISK");
        return;
    }

    char pathBuf[FILENAME_SIZE];
    if (filename[0] != '/') {
        snprintf(pathBuf, FILENAME_SIZE, "/%s", filename);
    } else {
        strncpy(pathBuf, filename, FILENAME_SIZE);
        pathBuf[FILENAME_SIZE - 1] = '\0';
    }

    if (!SD.exists(pathBuf)) {
        terminalPrintln("ERR: FILE NOT FOUND");
        return;
    }

    File f = SD.open(pathBuf, FILE_READ);
    if (!f) {
        terminalPrintln("ERR: OPEN FAILED");
        return;
    }

    size_t fileSize = f.size();
    char* srcCode = (char*)malloc(fileSize + 1);
    if (srcCode == NULL) {
        f.close();
        terminalPrintln("ERR: OUT OF RAM (CODE)");
        return;
    }

    f.readBytes(srcCode, fileSize);
    srcCode[fileSize] = '\0';
    f.close();

    int allocSize = (int)(fileSize/1024) * 8;
    if (allocSize < 16)
	    allocSize = 16;
    if (allocSize > 64)
	    allocSize = 64;
    PicocInitialize(&pc, allocSize * 1024);

    if (setjmp(pc.PicocExitBuf) == 0) {
        PicocParse(&pc, pathBuf, srcCode, fileSize, TRUE, TRUE, TRUE, FALSE);
	if (strstr(srcCode, "main(") != NULL)
            PicocCallMain(&pc, 0, NULL);
    }

    delay(100);

    PicocCleanup(&pc);
    free(srcCode);
}
#endif


#if defined(ENABLE_VI)

#define MAX_INDEX_LINES 1000

unsigned long lineOffsets[MAX_INDEX_LINES] = {0};

long virtualFileTotalLines = 0;
long windowStartLineFileIdx = 0;
char openFilename[64] = "";
char yankBuffer[TERM_COLS + 1] = {0};

bool process_swap_line(long targetLine, char* buffer, bool writeMode) {
    if (!sdAvailable() || targetLine >= virtualFileTotalLines) return false;

    if (!writeMode) {
        File src = SD.open("/.swap.tmp", FILE_READ);
        if (!src) return false;
        src.seek(lineOffsets[targetLine]);

        int idx = 0;
        while (src.available() && idx < MAX_LINE_LEN) {
            char c = src.read();
            if (c == '\r') continue;
            if (c == '\n') break;
            buffer[idx++] = c;
        }
        buffer[idx] = '\0';
        src.close();
        return true;
    }
    else {
        File dest = SD.open("/.swap2.tmp", FILE_WRITE);
        File src = SD.open("/.swap.tmp", FILE_READ);
        if (!src || !dest) { if(src) src.close(); if(dest) dest.close(); return false; }

        unsigned long editPos = lineOffsets[targetLine];

        uint8_t copyBuf[256];
        unsigned long bytesToCopy = editPos;
        while (bytesToCopy > 0) {
            size_t chunk = (bytesToCopy > sizeof(copyBuf)) ? sizeof(copyBuf) : bytesToCopy;
            src.read(copyBuf, chunk);
            dest.write(copyBuf, chunk);
            bytesToCopy -= chunk;
        }

        src.seek(editPos);
        while (src.available()) {
            if (src.read() == '\n') break;
        }

        dest.println(buffer);

        while (src.available()) {
            size_t chunk = src.read(copyBuf, sizeof(copyBuf));
            dest.write(copyBuf, chunk);
        }

        src.close();
        dest.close();

        SD.remove("/.swap.tmp");
        SD.rename("/.swap2.tmp", "/.swap.tmp");

        File reindex = SD.open("/.swap.tmp", FILE_READ);
        if (reindex) {
            unsigned long currentBytePos = editPos;
            reindex.seek(editPos);
            long currentLine = targetLine;

            while (reindex.available() && currentLine < MAX_INDEX_LINES) {
                char c = reindex.read();
                currentBytePos++;
                if (c == '\n') {
                    currentLine++;
                    if (currentLine < MAX_INDEX_LINES) {
                        lineOffsets[currentLine] = currentBytePos;
                    }
                }
            }
            reindex.close();
        }
        return true;
    }
}

void virtual_flush_row_to_temp(int bufferIdx, long absoluteFileLine) {
    process_swap_line(absoluteFileLine, terminalBuffer[bufferIdx], true);
}

bool virtual_delete_line(long targetFileLine) {
    if (!sdAvailable() || virtualFileTotalLines <= 1) {
        if (virtualFileTotalLines <= 1) {
            terminalBuffer[0][0] = '\0';
            virtual_flush_row_to_temp(0, 0);
            redrawTerminal();
        }
        return false;
    }

    File src = SD.open("/.swap.tmp", FILE_READ);
    File dest = SD.open("/.swap2.tmp", FILE_WRITE);
    if (!src || !dest) {
        if (src) src.close();
        if (dest) dest.close();
        return false;
    }

    long currentLine = 0;

    while (currentLine < targetFileLine && src.available()) {
        char c = src.read();
        dest.write(c);
        if (c == '\n') currentLine++;
    }

    while (src.available()) {
        char c = src.read();
        if (c == '\n') {
            currentLine++;
            break;
        }
    }

    while (src.available()) {
        dest.write(src.read());
    }

    src.close();
    dest.close();

    SD.remove("/.swap.tmp");
    SD.rename("/.swap2.tmp", "/.swap.tmp");

    virtualFileTotalLines--;
    return true;
}

void handleVirtualVerticalScroll(bool scrollDown) {
    if (scrollDown) {
        virtual_flush_row_to_temp(0, windowStartLineFileIdx);

        for (int r = 0; r < TOTAL_ROWS - 1; r++) {
            strcpy(terminalBuffer[r], terminalBuffer[r + 1]);
        }

        windowStartLineFileIdx++;
        long targetNextLine = windowStartLineFileIdx + (TOTAL_ROWS - 1);

        process_swap_line(targetNextLine, terminalBuffer[TOTAL_ROWS - 1], false);
    }
    else {
        if (windowStartLineFileIdx > 0) {
            virtual_flush_row_to_temp(TOTAL_ROWS - 1, windowStartLineFileIdx + (TOTAL_ROWS - 1));

            for (int r = TOTAL_ROWS - 1; r > 0; r--) {
                strcpy(terminalBuffer[r], terminalBuffer[r - 1]);
            }

            windowStartLineFileIdx--;
            process_swap_line(windowStartLineFileIdx, terminalBuffer[0], false);
        }
    }
}

bool virtual_insert_blank_line(long targetFileLine) {
    if (!sdAvailable()) return false;

    File src = SD.open("/.swap.tmp", FILE_READ);
    File dest = SD.open("/.swap2.tmp", FILE_WRITE);
    if (!src || !dest) {
        if (src) src.close();
        if (dest) dest.close();
        return false;
    }

    long currentLine = 0;
    unsigned long splitPos = 0;

    while (currentLine < targetFileLine && src.available()) {
        char c = src.read();
        dest.write(c);
        if (c == '\n') currentLine++;
    }
    splitPos = src.position();

    dest.println("");
    virtualFileTotalLines++;

    while (src.available()) {
        dest.write(src.read());
    }

    src.close();
    dest.close();

    SD.remove("/.swap.tmp");
    SD.rename("/.swap2.tmp", "/.swap.tmp");
    return true;
}

void cleanupEditorWorkspace() {
    if (sdAvailable()) {
        if (SD.exists("/.swap.tmp")) {
            SD.remove("/.swap.tmp");
        }
        if (SD.exists("/.swap2.tmp")) {
            SD.remove("/.swap2.tmp");
        }
    }
}

void drawEditorCursor() {
    int screenRow = activeRowIndex - scrollOffset;
    int screenCol = cursorX - scrollOffsetX;

    if (screenRow >= 0 && screenRow < TERM_ROWS && screenCol >= 0 && screenCol < TERM_COLS) {
        int pixelX = screenCol * CHAR_WIDTH;
        int pixelY = (screenRow * CHAR_HEIGHT) + CHAR_HEIGHT - 4;

        kernelAPI.drawRect(pixelX, pixelY, CHAR_WIDTH, 2, 1);
    }
}

void clearEditorCursor() {
    int screenRow = activeRowIndex - scrollOffset;
    int screenCol = cursorX - scrollOffsetX;

    if (screenRow >= 0 && screenRow < TERM_ROWS && screenCol >= 0 && screenCol < TERM_COLS) {
        int pixelX = screenCol * CHAR_WIDTH;
        int pixelY = (screenRow * CHAR_HEIGHT) + CHAR_HEIGHT - 4;
        kernelAPI.drawRect(pixelX, pixelY, CHAR_WIDTH, 2, 0);
    }
}

void handleViKeys(char key, bool isInsertMode) {
    int lineLen = strlen(terminalBuffer[activeRowIndex]);

    switch (key) {
      // Shift modifier key layout toggle
      case '\t':
        shiftPressed = !shiftPressed;
        drawKeyboard();
        delay(300);
        break;

      // Left Navigation F-Key
      case TKN_F1:
        if (cursorX > 0) {
            clearEditorCursor();
            cursorX--;

            if (cursorX < scrollOffsetX) {
                scrollOffsetX--;
                redrawTerminal();
            }
        }
        break;

      // Right Navigation F-Key
      case TKN_F2:
        if (cursorX < lineLen) {
            clearEditorCursor();
            cursorX++;

            if ((cursorX - scrollOffsetX) >= TERM_COLS) {
                scrollOffsetX++;
                redrawTerminal();
            }
        }
        break;

      // Up Navigation F-Key (Nav Mode only)
      case TKN_F3:
        if (!isInsertMode) {
            if (activeRowIndex > 0) {
                clearEditorCursor();
                activeRowIndex--;

                if ((activeRowIndex - scrollOffset) < 0) {
                    scrollOffset--;
                    redrawTerminal();
                }

                int prevLineLen = strlen(terminalBuffer[activeRowIndex]);
                if (cursorX > prevLineLen) cursorX = prevLineLen;
            }
            else if (windowStartLineFileIdx > 0) {
                clearEditorCursor();
                handleVirtualVerticalScroll(false);
                redrawTerminal();
            }
        }
        break;

      // Delete F-Key (Insert Mode) OR Down F-Key (Nav Mode)
      case TKN_F4:
        if (isInsertMode) {
            if (cursorX < lineLen) {
                int elementsToShift = lineLen - cursorX;
                memmove(&terminalBuffer[activeRowIndex][cursorX], &terminalBuffer[activeRowIndex][cursorX + 1], elementsToShift);
                redrawTerminal();
            }
        } else {
            // DOWN Line Selection Mode Router
            if (activeRowIndex < TOTAL_ROWS - 1) {
                clearEditorCursor();
                activeRowIndex++;

                if ((activeRowIndex - scrollOffset) >= TERM_ROWS) {
                    scrollOffset++;
                    redrawTerminal();
                }
            }
            else if (windowStartLineFileIdx + TOTAL_ROWS < virtualFileTotalLines) {
                clearEditorCursor();
                handleVirtualVerticalScroll(true);
                redrawTerminal();
            }

            int currentLineLen = strlen(terminalBuffer[activeRowIndex]);
            if (cursorX > currentLineLen) cursorX = currentLineLen;
        }
        break;

      // Backspace F-Key (Destructive Backspace)
      case TKN_F5:
        if (cursorX > 0) {
            clearEditorCursor();
            int elementsToShift = lineLen - cursorX + 1;
            memmove(&terminalBuffer[activeRowIndex][cursorX - 1], &terminalBuffer[activeRowIndex][cursorX], elementsToShift);
            cursorX--;
            redrawTerminal();
        }
        break;

      default:
        break;
    }

    int targetLineLen = strlen(terminalBuffer[activeRowIndex]);
    if (cursorX > targetLineLen) cursorX = targetLineLen;

    if (cursorX < scrollOffsetX) {
        scrollOffsetX = cursorX;
        redrawTerminal();
    } else if ((cursorX - scrollOffsetX) >= TERM_COLS) {
        scrollOffsetX = cursorX - TERM_COLS + 1;
        redrawTerminal();
    }
}

void visual_editor(const char* filename) {
    int editLineCount = 1;
    bool editorModeNav = true;
    bool insertMode = false;

    if (filename[0] != '\0' && sdAvailable()) {
        strncpy(openFilename, filename, 63);

        File srcFile = SD.open(filename, FILE_READ);
        File swapFile = SD.open("/.swap.tmp", FILE_WRITE);

        virtualFileTotalLines = 0;
        unsigned long currentBytePos = 0;

        if (srcFile && swapFile) {
            lineOffsets[0] = 0;
            virtualFileTotalLines = 1;

            while (srcFile.available()) {
                char c = srcFile.read();
                swapFile.write(c);
                currentBytePos++;

                if (c == '\n') {
                    if (virtualFileTotalLines < MAX_INDEX_LINES) {
                        lineOffsets[virtualFileTotalLines] = currentBytePos;
                    }
                    virtualFileTotalLines++;
                }
            }
            srcFile.close();
            swapFile.close();
        }

        kernelAPI.clear();
        windowStartLineFileIdx = 0;
        for (int r = 0; r < TOTAL_ROWS; r++) {
            process_swap_line(r, terminalBuffer[r], false);
        }
    } else {
        kernelAPI.clear();
    }


    activeRowIndex = 0;
    scrollOffset = 0;
    scrollOffsetX = 0;
    cursorX = 0;
    bool editing = true;
    bool dPressed = false;
    bool yPressed = false;

    redrawTerminal();
    kernelAPI.setFKeys("  <", "  >", "  ^", "  v", " <X");
    drawEditorCursor();

    while (editing) {
        char key = getKeyPress(true);
        if (key == 0) continue;

        int lineLen = strlen(terminalBuffer[activeRowIndex]);

        // ==========================================
        // ROUTER 1: INSERT / APPEND WORKING MODE
        // ==========================================
        if (insertMode) {
            if (key == TKN_F3) { // "ESC" F-Key shortcut
                insertMode = false;
                clearEditorCursor();
                if (cursorX > 0) { cursorX--; }

                kernelAPI.setFKeys("  <", "  >", "  ^", "  v", " <X");
                redrawTerminal();
                drawEditorCursor();
                delay(KEY_REPEAT_DELAY);
                continue;
            }

            handleViKeys(key, true);
            lineLen = strlen(terminalBuffer[activeRowIndex]);

            if (key == '\n') {
                clearEditorCursor();
                long currentFileIndex = windowStartLineFileIdx + activeRowIndex;

                virtual_flush_row_to_temp(activeRowIndex, currentFileIndex);

                if (virtual_insert_blank_line(currentFileIndex + 1)) {
                    if (activeRowIndex < TOTAL_ROWS - 1) {
                        for (int r = TOTAL_ROWS - 1; r > activeRowIndex + 1; r--) {
                            strcpy(terminalBuffer[r], terminalBuffer[r - 1]);
                        }
                        activeRowIndex++;
                        terminalBuffer[activeRowIndex][0] = '\0';

                        if ((activeRowIndex - scrollOffset) >= TERM_ROWS) {
                            scrollOffset++;
                        }
                    } else {
                        windowStartLineFileIdx++;
                        for (int r = 0; r < TOTAL_ROWS - 1; r++) {
                            strcpy(terminalBuffer[r], terminalBuffer[r + 1]);
                        }
                        terminalBuffer[TOTAL_ROWS - 1][0] = '\0';
                    }
                    cursorX = 0;
                    redrawTerminal();
                }
            }
            else if (key >= 32 && key <= 126) {
                if (lineLen >= MAX_LINE_LEN) {
                    clearEditorCursor();
                    long currentFileIndex = windowStartLineFileIdx + activeRowIndex;
                    virtual_flush_row_to_temp(activeRowIndex, currentFileIndex);

                    if (virtual_insert_blank_line(currentFileIndex + 1)) {
                        if (activeRowIndex < TOTAL_ROWS - 1) {
                            for (int r = TOTAL_ROWS - 1; r > activeRowIndex + 1; r--) {
                                strcpy(terminalBuffer[r], terminalBuffer[r - 1]);
                            }
                            activeRowIndex++;

                            terminalBuffer[activeRowIndex][0] = key;
                            terminalBuffer[activeRowIndex][1] = '\0';

                            if ((activeRowIndex - scrollOffset) >= TERM_ROWS) {
                                scrollOffset++;
                            }
                        } else {
                            windowStartLineFileIdx++;
                            for (int r = 0; r < TOTAL_ROWS - 1; r++) {
                                strcpy(terminalBuffer[r], terminalBuffer[r + 1]);
                            }
                            terminalBuffer[TOTAL_ROWS - 1][0] = key;
                            terminalBuffer[TOTAL_ROWS - 1][1] = '\0';
                        }
                        cursorX = 1;
                        redrawTerminal();
                    }
                } else {
                    clearEditorCursor();
                    memmove(&terminalBuffer[activeRowIndex][cursorX + 1], &terminalBuffer[activeRowIndex][cursorX], lineLen - cursorX + 1);
                    terminalBuffer[activeRowIndex][cursorX] = key;
                    cursorX++;
	            if ((cursorX - scrollOffsetX) >= TERM_COLS) {
                        scrollOffsetX++;
                    }
                    redrawTerminal();
                }
            }
        }
        // ==========================================
        // ROUTER 2: VISUAL COMMAND NAVIGATION MODE
        // ==========================================
        else if (editorModeNav) {
            long absoluteLineNum = windowStartLineFileIdx + activeRowIndex;

            // ----------------------------------------------------
            // SECTION A: DOUBLE-KEY SEQUENCE MATCHER TRACKERS
            // ----------------------------------------------------
            if (dPressed) {
                dPressed = false;
                clearEditorCursor();
                if (key == 'd' || key == 'D') {
                    strcpy(yankBuffer, terminalBuffer[activeRowIndex]);

                    if (virtual_delete_line(absoluteLineNum)) {
                        for (int r = activeRowIndex; r < TOTAL_ROWS - 1; r++) {
                            strcpy(terminalBuffer[r], terminalBuffer[r + 1]);
                        }
                        long tailFileIdx = windowStartLineFileIdx + TOTAL_ROWS - 1;
                        if (tailFileIdx < virtualFileTotalLines) {
                            process_swap_line(tailFileIdx, terminalBuffer[TOTAL_ROWS - 1], false);
                        } else {
                            terminalBuffer[TOTAL_ROWS - 1][0] = '\0';
                        }
                        if (activeRowIndex >= virtualFileTotalLines && activeRowIndex > 0) {
                            activeRowIndex--;
                            if (scrollOffset > 0 && (activeRowIndex - scrollOffset) < 0) scrollOffset--;
                        }
                        lineLen = strlen(terminalBuffer[activeRowIndex]);
                        if (cursorX > lineLen) cursorX = lineLen;

                        redrawTerminal();
                    }
                    continue;
                }
            }

            if (yPressed) {
                yPressed = false;
                if (key == 'y' || key == 'Y') {
                    strcpy(yankBuffer, terminalBuffer[activeRowIndex]);
                    continue;
                }
            }

            // ----------------------------------------------------
            // SECTION B: STANDARD COMMAND SELECT ROUTERS
            // ----------------------------------------------------
            switch (key) {
                case 'I': case 'i':
                    insertMode = true;
                    break;
                case 'A': case 'a':
                    clearEditorCursor();
                    cursorX = lineLen;
                    insertMode = true;
                    break;
		case 'd': case 'D': // Arm deletion sequence tracker
                    dPressed = true;
                    continue;
		case 'y': case 'Y': // Arm yank/copy sequence tracker
                    yPressed = true;
                    continue;

                case 'p': case 'P': // Vim Paste Operator (Inserts yanked row BELOW current row)
                    if (yankBuffer[0] != '\0' || strlen(yankBuffer) == 0) {
                        clearEditorCursor();
                        virtual_flush_row_to_temp(activeRowIndex, absoluteLineNum);

                        if (virtual_insert_blank_line(absoluteLineNum + 1)) {
                            if (activeRowIndex < TOTAL_ROWS - 1) {
                                for (int r = TOTAL_ROWS - 1; r > activeRowIndex + 1; r--) {
                                    strcpy(terminalBuffer[r], terminalBuffer[r - 1]);
                                }
                                activeRowIndex++;
                                strcpy(terminalBuffer[activeRowIndex], yankBuffer);
                                if ((activeRowIndex - scrollOffset) >= TERM_ROWS) scrollOffset++;
                            } else {
                                windowStartLineFileIdx++;
                                for (int r = 0; r < TOTAL_ROWS - 1; r++) {
                                    strcpy(terminalBuffer[r], terminalBuffer[r + 1]);
                                }
                                strcpy(terminalBuffer[TOTAL_ROWS - 1], yankBuffer);
                            }

                            virtual_flush_row_to_temp(activeRowIndex, absoluteLineNum + 1);

                            cursorX = 0;
                            redrawTerminal();
                        }
                    }
                    break;

		case 'o': case 'O': // Open fresh line below
                    clearEditorCursor();
                    virtual_flush_row_to_temp(activeRowIndex, absoluteLineNum);
                    if (virtual_insert_blank_line(absoluteLineNum + 1)) {
                        if (activeRowIndex < TOTAL_ROWS - 1) {
                            for (int r = TOTAL_ROWS - 1; r > activeRowIndex + 1; r--) {
                                strcpy(terminalBuffer[r], terminalBuffer[r - 1]);
                            }
                            activeRowIndex++;
                            terminalBuffer[activeRowIndex][0] = '\0';
                            if ((activeRowIndex - scrollOffset) >= TERM_ROWS) scrollOffset++;
                        } else {
                            windowStartLineFileIdx++;
                            for (int r = 0; r < TOTAL_ROWS - 1; r++) {
                                strcpy(terminalBuffer[r], terminalBuffer[r + 1]);
                            }
                            terminalBuffer[TOTAL_ROWS - 1][0] = '\0';
                        }
                        cursorX = 0;
                        insertMode = true;
                        redrawTerminal();
                    }
                    break;
                // ==========================================
                // VIM SINGLE CHAR DELETE ('x') OPERATOR
                // ==========================================
                case 'x': case 'X':
                    clearEditorCursor();
                    if (cursorX < lineLen) {
                        handleViKeys(TKN_F5, true);
                    }
                    break;

                // ==========================================
                // VIM PAGE DOWN OPERATOR ('f' / 'F')
                // ==========================================
                case 'f': case 'F':
                    if (windowStartLineFileIdx + TERM_ROWS < virtualFileTotalLines) {
                        clearEditorCursor();

                        windowStartLineFileIdx += TERM_ROWS;

                        for (int r = 0; r < TOTAL_ROWS; r++) {
                            long targetLine = windowStartLineFileIdx + r;

                            if (targetLine < virtualFileTotalLines) {
                                process_swap_line(targetLine, terminalBuffer[r], false);
                            } else {
                                terminalBuffer[r][0] = '\0';
                            }
                        }

                        activeRowIndex = 0;
                        scrollOffset = 0;
                        cursorX = 0;
                        scrollOffsetX = 0;
                        redrawTerminal();
                    }
                    break;

                // ==========================================
                // VIM PAGE UP OPERATOR ('b' / 'B')
                // ==========================================
                case 'b': case 'B':
                    if (windowStartLineFileIdx > 0) {
                        clearEditorCursor();

                        windowStartLineFileIdx -= TERM_ROWS;
                        if (windowStartLineFileIdx < 0) windowStartLineFileIdx = 0;

                        for (int r = 0; r < TOTAL_ROWS; r++) {
                            long targetLine = windowStartLineFileIdx + r;

                            if (targetLine < virtualFileTotalLines) {
                                process_swap_line(targetLine, terminalBuffer[r], false);
                            } else {
                                terminalBuffer[r][0] = '\0';
                            }
                        }

                        activeRowIndex = 0;
                        scrollOffset = 0;
                        cursorX = 0;
                        scrollOffsetX = 0;
                        redrawTerminal();
                    }
                    break;

                case ':':
                case 'W': case 'w':
                case 'Q': case 'q':
                    clearEditorCursor();
                    editorModeNav = false;
                    break;
                default:
                    break;
            }
            handleViKeys(key, false);
        }

        // ==========================================
        // ROUTER 3: DISK MANAGEMENT / SAVE OPERATIONS
        // ==========================================
        else {
            switch (key) {
                case TKN_F1: // " SAVE"
                    if (openFilename[0] != '\0' && sdAvailable()) {
                        for (int r = 0; r < TOTAL_ROWS; r++) {
                            process_swap_line(windowStartLineFileIdx + r, terminalBuffer[r], true);
                        }

                        SD.remove(openFilename);
                        File src = SD.open("/.swap.tmp", FILE_READ);
                        File dest = SD.open(openFilename, FILE_WRITE);
                        if (src && dest) {
                            uint8_t ioBuf[256];
                            while (src.available()) {
                                size_t len = src.read(ioBuf, sizeof(ioBuf));
                                dest.write(ioBuf, len);
                            }
                            src.close(); dest.close();
                            playBeep(1000, 40);
                        }
                    }
                    editorModeNav = true;
                    break;

                case TKN_F2: // " LOAD"
                    clearEditorCursor();
                    insertMode = false;
                    editorModeNav = true;
		    cleanupEditorWorkspace();
                    scrollOffsetX = 0;
                    visual_editor(filename);
                    kernelAPI.clearFKeys();
                    kernelAPI.clear();
                    return;

                case TKN_F3: // "ESC" (returns to Nav)
                    editorModeNav = true;
                    redrawTerminal();
                    break;

                case TKN_F4: // "QUIT"
                    editing = false;
                    clearEditorCursor();
                    break;

                default:
                    break;
            }
        }

        if (insertMode) {
            kernelAPI.setFKeys("  <", "  >", " ESC", " DEL", " <X");
        } else if (editorModeNav) {
            kernelAPI.setFKeys("  <", "  >", "  ^", "  v", " <X");
        } else {
            kernelAPI.setFKeys(" SAVE", " LOAD", " ESC", " QUIT", " <X");
        }

        drawEditorCursor();
    }
    cleanupEditorWorkspace();
    scrollOffsetX = 0;
    kernelAPI.clearFKeys();
    kernelAPI.clear();
}
#endif

void processCommand(const char* rawCmd) {
 char cmd[MAX_LINE_LEN];
 strncpy(cmd, rawCmd, MAX_LINE_LEN);
 cmd[MAX_LINE_LEN - 1] = '\0';
 trimCString(cmd);

 if (strlen(cmd) == 0) return;

 bool evaluationPending = true;
 while (evaluationPending) {

  char firstToken[16];
  char* firstSpace = strchr(cmd, ' ');

  if (firstSpace != NULL) {
    int tokenLen = firstSpace - cmd;
    if (tokenLen >= (int)16) tokenLen = 16 - 1;
    strncpy(firstToken, cmd, tokenLen);
    firstToken[tokenLen] = '\0';
  } else {
    strncpy(firstToken, cmd, 16);
    firstToken[16 - 1] = '\0';
  }

  for (int i = 0; firstToken[i]; i++) {
    firstToken[i] = toupper((unsigned char)firstToken[i]);
  }

  bool isLineNumber = true;
  for (int i = 0; firstToken[i]; i++) {
    if (!isdigit((unsigned char)firstToken[i])) { isLineNumber = false; break; }
  }

  if (isLineNumber) {
    int lineNum = atoi(firstToken);
    const char* codeBody = (firstSpace != NULL) ? (firstSpace + 1) : "";
    storeLine(lineNum, codeBody);
    return;
  }

  if (strcmp(firstToken, "DIR") == 0) {
    if (!sdAvailable()) { terminalPrintln("ERR: NO DISK"); return; }

    File root = SD.open("/");
    if (!root) { terminalPrintln("ERR: OPEN FAILED"); return; }
    if (!root.isDirectory()) { root.close(); terminalPrintln("NOT A DIR"); return; }

    File file = root.openNextFile();
    int count = 0;

    char localDirBuf[TERM_COLS];

    while (file) {
      if (!file.isDirectory()) {
        snprintf(localDirBuf, TERM_COLS, " %s (%d B)", file.name(), (int)file.size());
        terminalPrintln(localDirBuf);
        count++;
      }
      file.close();
      file = root.openNextFile();
    }
    root.close();

    snprintf(localDirBuf, TERM_COLS, "%d FILES FOUND.", count);
    terminalPrintln(localDirBuf);
    return;
  }
  else if (strcmp(firstToken, "DELETE") == 0) {
    if (firstSpace != NULL) {
      memset(baseFilename, 0, FILENAME_SIZE);
      strncpy(baseFilename, firstSpace + 1, FILENAME_SIZE);
      baseFilename[FILENAME_SIZE - 1] = '\0';
      stripQuotes(baseFilename);
      trimCString(baseFilename);

      memset(fixedFilename, 0, FILENAME_SIZE);
      if (baseFilename[0] != '/') {
        snprintf(fixedFilename, FILENAME_SIZE, "/%s", baseFilename);
      } else {
        strncpy(fixedFilename, baseFilename, FILENAME_SIZE);
        fixedFilename[FILENAME_SIZE - 1] = '\0';
      }

      if (!sdAvailable()) { terminalPrintln("ERR: NO DISK"); return; }

      if (SD.exists(fixedFilename)) {
        if (SD.remove(fixedFilename)) {
          terminalPrintln("FILE ERASED CLEANLY.");
        } else {
          terminalPrintln("ERR: WRITE PROTECTED OR LOCKED");
        }
      } else {
        terminalPrintln("ERR: FILE NOT FOUND");
      }
    } else {
      terminalPrintln("ERR: SPECIFY FILENAME");
    }
    return;
  }
  else if (strcmp(firstToken, "LIST") == 0) {
    int startLine = 0;
    int endLine = 999999;
    if (firstSpace != NULL) {
      char args[32];
      strncpy(args, firstSpace + 1, 32);
      args[32 - 1] = '\0';
      trimCString(args);

      char* commaIdx = strchr(args, ',');
      if (commaIdx != NULL) {
        *commaIdx = '\0';
        startLine = atoi(args);
        endLine = atoi(commaIdx + 1);
      } else {
        startLine = atoi(args);
        endLine = startLine;
      }
    }
    listProgramRange(startLine, endLine);
    return;
  }
  else if (strcmp(firstToken, "SAVE$") == 0) {
    if (firstSpace != NULL) {
      memset(baseFilename, 0, FILENAME_SIZE);
      strncpy(baseFilename, firstSpace + 1, FILENAME_SIZE);
      baseFilename[FILENAME_SIZE - 1] = '\0';
      stripQuotes(baseFilename);
      trimCString(baseFilename);
      saveBuffer(baseFilename);
    } else { terminalPrintln("ERR: SPECIFY FILE"); }
    return;
  }
  else if (strcmp(firstToken, "LOAD$") == 0) {
    if (firstSpace != NULL) {
      memset(baseFilename, 0, FILENAME_SIZE);
      strncpy(baseFilename, firstSpace + 1, FILENAME_SIZE);
      baseFilename[FILENAME_SIZE - 1] = '\0';
      stripQuotes(baseFilename);
      trimCString(baseFilename);
      loadBuffer(baseFilename);
    } else { terminalPrintln("ERR: SPECIFY FILE"); }
    return;
  }
  else if (strcmp(firstToken, "LOAD") == 0) {
    if (firstSpace != NULL) {
      memset(baseFilename, 0, FILENAME_SIZE);
      strncpy(baseFilename, firstSpace + 1, FILENAME_SIZE);
      baseFilename[FILENAME_SIZE - 1] = '\0';
      stripQuotes(baseFilename);
      trimCString(baseFilename);
      loadFile(baseFilename);
    } else { terminalPrintln("ERR: SPECIFY FILE"); }
    return;
  }
  else if (strcmp(firstToken, "SAVE") == 0) {
    if (firstSpace != NULL) {
      memset(baseFilename, 0, FILENAME_SIZE);
      strncpy(baseFilename, firstSpace + 1, FILENAME_SIZE);
      baseFilename[FILENAME_SIZE - 1] = '\0';
      stripQuotes(baseFilename);
      trimCString(baseFilename);
      saveFile(baseFilename);
    } else { terminalPrintln("ERR: SPECIFY FILE"); }
    return;
  }
  else if (strcmp(firstToken, "RUN") == 0) {
    if (firstSpace != NULL) {
      memset(baseFilename, 0, FILENAME_SIZE);
      strncpy(baseFilename, firstSpace + 1, FILENAME_SIZE);
      baseFilename[FILENAME_SIZE - 1] = '\0';
      stripQuotes(baseFilename);
      trimCString(baseFilename);
      loadFile(baseFilename);
    }
    executeProgram();
    return;
  }
#if defined(ENABLE_PICOC)
  else if (strcmp(firstToken, "CRUN") == 0) {
    if (firstSpace != NULL) {
      memset(baseFilename, 0, FILENAME_SIZE);
      strncpy(baseFilename, firstSpace + 1, FILENAME_SIZE);
      baseFilename[FILENAME_SIZE - 1] = '\0';
      stripQuotes(baseFilename);
      trimCString(baseFilename);
      executeCProgram(baseFilename);
    } else {
      shiftPressed = false;
      drawKeyboard();
      executeCProgram("\0");
      shiftPressed = true;
      drawKeyboard();
    }
    return;
  }
#endif
  else if (strcmp(firstToken, "DUMP") == 0) {
    if (firstSpace != NULL) {
      memset(baseFilename, 0, FILENAME_SIZE);
      strncpy(baseFilename, firstSpace + 1, FILENAME_SIZE);
      baseFilename[FILENAME_SIZE - 1] = '\0';
      stripQuotes(baseFilename);
      trimCString(baseFilename);

      memset(fixedFilename, 0, FILENAME_SIZE);
      if (baseFilename[0] != '/') {
        snprintf(fixedFilename, FILENAME_SIZE, "/%s", baseFilename);
      } else {
        strncpy(fixedFilename, baseFilename, FILENAME_SIZE);
        fixedFilename[FILENAME_SIZE - 1] = '\0';
      }

      if (!sdAvailable()) { terminalPrintln("ERR: NO DISK"); return; }
      File file = SD.open(fixedFilename, FILE_READ);
      if (!file) { terminalPrintln("NOT FOUND"); return; }

      uint32_t address = 0;
      uint8_t lineBuffer[16];

      while (file.available()) {
        if (address % 256 == 0) {
          delay(2);
          if (digitalRead(HARD_BREAK_PIN) == LOW) { terminalPrintln("\nDUMP ABORTED."); break; }
        }

        int bytesRead = file.read(lineBuffer, 16);
        if (bytesRead <= 0) break;

        char addrStr[12];
        snprintf(addrStr, 12, "%07x ", (unsigned int)address);
        terminalPrint(addrStr);

        for (int i = 0; i < 16; i += 2) {
          char hexStr[8];
          if (i < bytesRead) {
            uint8_t lowByte = lineBuffer[i];
            uint8_t highByte = (i + 1 < bytesRead) ? lineBuffer[i + 1] : 0x00;
            if (i + 1 < bytesRead) {
              snprintf(hexStr, 8, "%02x%02x ", lowByte, highByte);
            } else {
              snprintf(hexStr, 8, "%02x   ", lowByte);
            }
            terminalPrint(hexStr);
          }
        }
        terminalPrintln("");
        address += bytesRead;
      }
      file.close();
    } else { terminalPrintln("ERR: SPECIFY FILENAME"); }
    return;
  }
  else if (strcmp(firstToken, "DUMPS") == 0) {
    if (firstSpace != NULL) {
      memset(baseFilename, 0, FILENAME_SIZE);
      strncpy(baseFilename, firstSpace + 1, FILENAME_SIZE);
      baseFilename[FILENAME_SIZE - 1] = '\0';
      stripQuotes(baseFilename);
      trimCString(baseFilename);

      memset(fixedFilename, 0, FILENAME_SIZE);
      if (baseFilename[0] != '/') {
        snprintf(fixedFilename, FILENAME_SIZE, "/%s", baseFilename);
      } else {
        strncpy(fixedFilename, baseFilename, FILENAME_SIZE);
        fixedFilename[FILENAME_SIZE - 1] = '\0';
      }

      if (!sdAvailable()) { terminalPrintln("ERR: NO DISK"); return; }
      File file = SD.open(fixedFilename, FILE_READ);
      if (!file) { terminalPrintln("NOT FOUND"); return; }

      uint32_t address = 0;
      uint8_t stringBuffer[32];

      while (file.available()) {
        if (address % 256 == 0) {
          delay(2);
          if (digitalRead(HARD_BREAK_PIN) == LOW) { terminalPrintln("\nDUMP ABORTED."); break; }
        }

        int bytesRead = file.read(stringBuffer, 32);
        if (bytesRead <= 0) break;

        char addrStr[14];
        snprintf(addrStr, 14, "%07x | ", (unsigned int)address);
        terminalPrint(addrStr);

        char asciiBuf[2] = {0, 0};
        for (int i = 0; i < bytesRead; i++) {
          char c = stringBuffer[i];
          if (c >= 32 && c <= 126) {
            asciiBuf[0] = c;
            terminalPrint(asciiBuf);
          } else {
            terminalPrint(".");
          }
        }
        terminalPrintln("");
        address += bytesRead;
      }
      file.close();
    }
    return;
  }
  if (strncmp(cmd, "SPREDIT", 7) == 0) {
    char filename[FILENAME_SIZE];
    memset(filename, 0, sizeof(filename));

    if (strlen(cmd) > 8 && cmd[7] == ' ') {
        strncpy(filename, cmd + 8, FILENAME_SIZE - 1);
        trimCString(filename);
        memset(fixedFilename, 0, FILENAME_SIZE);
        if (filename[0] != '/') {
          snprintf(fixedFilename, FILENAME_SIZE, "/%s", filename);
        } else {
          strncpy(fixedFilename, filename, FILENAME_SIZE);
          fixedFilename[FILENAME_SIZE - 1] = '\0';
      }
    }

    uint16_t savedFgColor = currentActivePaletteId;

    int currentW = 8;
    int currentH = 8;
    const int maxDim = 40;
    const int maxFrames = 12;

    int cursorX = 0, cursorY = 0;
    int prevCursorX = 0, prevCursorY = 0;
    bool forceFullRedraw = true;

    int menuTogglePage = 0;
    kernelAPI.setFKeys(" <", " >", " ^", " v", " MENU");

    int currentFrame = 1;
    int totalFrames = 1;

    uint8_t* memoryStripBuffer = (uint8_t*)malloc(maxFrames * (maxDim * maxDim / 2));
    memset(memoryStripBuffer, 0, (maxFrames * (maxDim * maxDim / 2)));

    auto getPixel = [&](int fIdx, int x, int y) -> uint8_t {
        int frameOffset = (fIdx - 1) * (maxDim * maxDim / 2);
        int pixelIdx = (y * maxDim) + x;
        int byteIdx = frameOffset + (pixelIdx >> 1);
        if ((pixelIdx & 1) == 0) return (memoryStripBuffer[byteIdx] >> 4) & 0x0F;
        else return memoryStripBuffer[byteIdx] & 0x0F;
    };

    auto setPixel = [&](int fIdx, int x, int y, uint8_t color) {
        int frameOffset = (fIdx - 1) * (maxDim * maxDim / 2);
        int pixelIdx = (y * maxDim) + x;
        int byteIdx = frameOffset + (pixelIdx >> 1);
        if ((pixelIdx & 1) == 0) {
            memoryStripBuffer[byteIdx] = (memoryStripBuffer[byteIdx] & 0x0F) | ((color & 0x0F) << 4);
        } else {
            memoryStripBuffer[byteIdx] = (memoryStripBuffer[byteIdx] & 0xF0) | (color & 0x0F);
        }
    };

    if (strlen(fixedFilename) > 0 && sdAvailable() && SD.exists(fixedFilename)) {
        File f = SD.open(fixedFilename, FILE_READ);
        if (f) {
            size_t fileSize = f.size();
            bool dimensionsFound = false;

            if (fileSize > 0) {
                for (int testDim = maxDim; testDim >= 2; testDim -= 2) {
                    int bytesPerFrame = testDim * (testDim / 2);

                    if (fileSize % bytesPerFrame == 0) {
                        int deducedFrames = fileSize / bytesPerFrame;

                        if (deducedFrames <= maxFrames) {
                            currentW = testDim;
                            currentH = testDim;
                            totalFrames = deducedFrames;
                            dimensionsFound = true;
                            break;
                        }
                    }
                }
            }

            if (dimensionsFound) {
                for (int frm = 1; frm <= totalFrames; frm++) {
                    for (int y = 0; y < currentH; y++) {
                        for (int x = 0; x < currentW; x += 2) {
                            if (f.available()) {
                                uint8_t b = f.read();
                                setPixel(frm, x, y, (b >> 4) & 0x0F);
                                if (x + 1 < currentW) {
                                    setPixel(frm, x + 1, y, b & 0x0F);
                                }
                            }
                        }
                    }
                }
            }
            f.close();
        }
    }

    uint8_t activeColorIdx = 1;

    auto drawGraphicCellAt = [&](int cx, int cy, bool hasCursor) {
        uint8_t colorIdx = getPixel(currentFrame, cx, cy);
        uint16_t hwColor = colorIdx;

        int cellSize = 240 / currentW;
        int startScreenX = 74 + (cx * cellSize);
        int startScreenY = 50 + (cy * cellSize);

        if (TFT_WIDTH < 320) {
            cellSize = 160 / currentW;
            startScreenX = 54 + (cx * cellSize);
            startScreenY = 50 + (cy * cellSize);
        }

        kernelAPI.fillRect(startScreenX, startScreenY, cellSize, cellSize, hwColor);
        if (hasCursor) {
            uint16_t borderCol = (hwColor == 1) ? 3 : 1;
            kernelAPI.drawRect(startScreenX, startScreenY, cellSize, cellSize, borderCol);
        }
    };

    auto drawSidePalette = [&]() {
	int pSize = 30;

        if (TFT_WIDTH < 320) {
	    pSize = 20;
	}

        for (int i = 0; i < 16; i++) {
            int col = i % 2;
            int row = i / 2;

            int bx = 1 + (col * pSize);
            int by = 50 + (row * pSize);

            kernelAPI.fillRect(bx, by, pSize, pSize, i);
            kernelAPI.drawRect(bx, by, pSize, pSize, 15);

            if (i == activeColorIdx) {
                uint16_t cursorBorder = (i == 1) ? 3 : 1;
                kernelAPI.drawRect(bx+1, by+1, pSize-2, pSize-2, cursorBorder);
                kernelAPI.drawRect(bx+2, by+2, pSize-4, pSize-4, cursorBorder);
            }
        }
    };

    bool editing = true;
    bool shouldSave = false;
    TouchState touchState;

    while(editing) {
        if (forceFullRedraw) {
            kernelAPI.clear();
            kernelAPI.setTextColor(1);

            char headerMsg[128];
            snprintf(headerMsg, sizeof(headerMsg), "FILE:  %s\nDIM:   %dx%d px\nFRAME: %d/%d",
                     (strlen(fixedFilename) > 0 ? fixedFilename : "UNNAMED.SPR"), currentW, currentH, currentFrame, totalFrames);
            kernelAPI.println(headerMsg);

            int cellSize = 240 / currentW;
            if (TFT_WIDTH < 320) {
                cellSize = 160 / currentW;
                kernelAPI.drawRect(53, 49, cellSize * currentW + 2, cellSize * currentH + 2, 15);
	    } else {
                kernelAPI.drawRect(73, 49, cellSize * currentW + 2, cellSize * currentH + 2, 15);
	    }
	    drawSidePalette();
            for (int y = 0; y < currentH; y++) {
                for (int x = 0; x < currentW; x++) {
                    drawGraphicCellAt(x, y, (x == cursorX && y == cursorY));
                }
            }
            forceFullRedraw = false;
        }

        char key = kernelAPI.inkey();
        kernelAPI.getTouch(&touchState);
        if (touchState.isPressed) {
            int tx = touchState.x;
            int ty = touchState.y;

	    int tX = 1;
	    int TX = 60;
	    int tY = 50;
	    int TY = 300;

            if (TFT_WIDTH < 320) {
	        tX = 1;
	        TX = 40;
	        tY = 50;
	        TY = 220;
	    }
            if (tx >= tX && tx <= TX && ty >= tY && ty <= TY) {
                int col = (tx - 1) / 30;
                int row = (ty - 50) / 30;
                int selectedColor = (row * 2) + col;

                if (TFT_WIDTH < 320) {
                    col = (tx - 1) / 20;
                    row = (ty - 50) / 20;
                    selectedColor = (row * 2) + col;
		}

                if (selectedColor >= 0 && selectedColor < 16 && selectedColor != activeColorIdx) {
                    activeColorIdx = selectedColor;
                    drawSidePalette();
                }
            }
            else {
              if (TFT_WIDTH < 320) {
	        tX = 50;
	        TX = 220;
	        tY = 50;
	        TY = 220;
	      } else {
	        tX = 70;
	        TX = 320;
	        tY = 50;
	        TY = 300;
	      }
	      if (tx >= tX && tx <= TX && ty >= tY && ty <= TY) {
                int cellSize = 240 / currentW;
                int cellX = (tx - 70) / cellSize;
                int cellY = (ty - 50) / cellSize;

                if (TFT_WIDTH < 320) {
                    cellSize = 160 / currentW;
                    cellX = (tx - 50) / cellSize;
                    cellY = (ty - 50) / cellSize;
		}
                if (cellX >= 0 && cellX < currentW && cellY >= 0 && cellY < currentH) {
                    uint8_t oldColor = getPixel(currentFrame, cellX, cellY);
                    if (oldColor != activeColorIdx) {
                        setPixel(currentFrame, cellX, cellY, activeColorIdx);

                        bool isCursor = (cellX == cursorX && cellY == cursorY);
                        drawGraphicCellAt(cellX, cellY, isCursor);
                    }
                }
	      }
            }
        }

        if (key != 0) {
            prevCursorX = cursorX;
            prevCursorY = cursorY;
            bool valueUpdated = false;

            if (key >= '0' && key <= '9') {
                setPixel(currentFrame, cursorX, cursorY, key - '0');
                valueUpdated = true;
            } else if (key >= 'A' && key <= 'F') {
                setPixel(currentFrame, cursorX, cursorY, 10 + (key - 'A'));
                valueUpdated = true;
            } else if (key >= 'a' && key <= 'f') {
                setPixel(currentFrame, cursorX, cursorY, 10 + (key - 'a'));
                valueUpdated = true;
            }

            if (menuTogglePage == 0) {
                // PAGE 0: NAVIGATION & DYNAMIC GROW CONTROLS
                switch(key) {
                    case '\x11': if (cursorX > 0) cursorX--; break; // F1: Left Arrow
                    case '\x12': // F2: Right Arrow + Expansion (+2 Grid Size)
                        if (cursorX < currentW - 1) cursorX++;
                        else if (currentW + 2 <= maxDim) {
                            currentW += 2; currentH += 2; cursorX++;
                            forceFullRedraw = true;
                        }
                        break;
                    case '\x13': if (cursorY > 0) cursorY--; break; // F3: Up Arrow
                    case '\x14': // F4: Down Arrow + Expansion (+2 Grid Size)
                        if (cursorY < currentH - 1) cursorY++;
                        else if (currentH + 2 <= maxDim) {
                            currentW += 2; currentH += 2; cursorY++;
                            forceFullRedraw = true;
                        }
                        break;
		    case '\x15': // F5: Next Menu
                        menuTogglePage = 1;
                        kernelAPI.setFKeys(" SAVE", " TRIM", " ESC", "CLEAR", " MENU");
                        break;
                }
            } else if (menuTogglePage == 1) {
                // PAGE 1: SYSTEM FILE UTILITIES LAYOUT
                switch(key) {
                    case '\x11': // F1: Confirm Save Changes & Exit
                        shouldSave = true;
                        editing = false;
                        break;
                    case '\x12': // F2: Trim Canvas Bounds Downward (-2 Matrix Step Size)
                        if (currentW > 4 && currentH > 4) {
                            currentW -= 2; currentH -= 2;
                            if (cursorX >= currentW) cursorX = currentW - 1;
                            if (cursorY >= currentH) cursorY = currentH - 1;
                            forceFullRedraw = true;
                        }
                        break;
                    case '\x13': // F3: Direct Discard Exit
                        shouldSave = false;
                        editing = false;
                        break;
                    case '\x14': // F4: Clear Active Frame
                        for(int y = 0; y < currentH; y++) {
                            for(int x = 0; x < currentW; x++) setPixel(currentFrame, x, y, 0);
                        }
                        forceFullRedraw = true;
                        break;
		    case '\x15': // F5: Next Menu
                        menuTogglePage = 2;
                        kernelAPI.setFKeys("<FRAME", "FRAME>", "FRAME-", "FRAME+", " MENU");
                        break;
                }
            } else if (menuTogglePage == 2) {
                // PAGE 2: ANIMATION LAYER CONTROL PIPELINE
                switch(key) {
                    case '\x11': // F1: Jump backward one frame instance (<FRAME)
                        if (currentFrame > 1) {
                            currentFrame--;
                            forceFullRedraw = true;
                        }
                        break;
                    case '\x12': // F2: Advance forward one frame instance (FRAME>)
                        if (currentFrame < totalFrames) {
                            currentFrame++;
                            forceFullRedraw = true;
                        }
                        break;
                    case '\x13': // F3: Delete the last frame (FRAME-)
                        if (totalFrames > 1) {
                            totalFrames--;
                            if (currentFrame > totalFrames) currentFrame = totalFrames;
                            forceFullRedraw = true;
                        }
                        break;
                    case '\x14': // F4: Append a new frame containing currentFrame data (FRAME+)
                        if (totalFrames < maxFrames) {
                            int sourceFrame = currentFrame;
                            totalFrames++;
                            currentFrame = totalFrames;

                            for (int y = 0; y < currentH; y++) {
                                for (int x = 0; x < currentW; x++) {
                                    uint8_t pixelColor = getPixel(sourceFrame, x, y);
                                    setPixel(currentFrame, x, y, pixelColor);
                                }
                            }
                            forceFullRedraw = true;
                        }
                        break;
		    case '\x15': // F5: Next Menu
                        menuTogglePage = 0;
                        kernelAPI.setFKeys(" <", " >", " ^", " v", " MENU");
                        break;
                }
            }

            if (!forceFullRedraw) {
                if (prevCursorX != cursorX || prevCursorY != cursorY || valueUpdated) {
                    drawGraphicCellAt(prevCursorX, prevCursorY, false);
                }
                drawGraphicCellAt(cursorX, cursorY, true);
            }
            delay(200);
        }
        delay(KEY_FRAME_TIME);
    }

    kernelAPI.clearFKeys();
    kernelAPI.clear();

    if (shouldSave) {
        if (strlen(fixedFilename) == 0) {
            kernelAPI.setTextColor(5);
            kernelAPI.println("Save Sprite? Enter filename (blank to discard):");
            char userInputBuf[INPUT_BUF_SIZE];
            memset(userInputBuf, 0, sizeof(userInputBuf));

            kernelAPI.inputStr("> ", userInputBuf, FILENAME_SIZE - 1);
            if (userInputBuf[0] != '/') {
              snprintf(fixedFilename, FILENAME_SIZE, "/%s", userInputBuf);
	    } else {
              strncpy(fixedFilename, userInputBuf, FILENAME_SIZE - 1);
	    }
            trimCString(fixedFilename);
        }

        if (strlen(fixedFilename) > 0 && sdAvailable()) {
            File f = SD.open(fixedFilename, FILE_WRITE);
            if (f) {
                for (int frm = 1; frm <= totalFrames; frm++) {
                    for (int y = 0; y < currentH; y++) {
                        for (int x = 0; x < currentW; x += 2) {
                            uint8_t p1 = getPixel(frm, x, y);
                            uint8_t p2 = (x + 1 < currentW) ? getPixel(frm, x + 1, y) : 0;
                            uint8_t packedByte = (p1 << 4) | (p2 & 0x0F);
                            f.write(packedByte);
                        }
                    }
                }
                f.close();
                terminalPrintln("Raw multi-frame sprite strip saved successfully.");
            } else {
                terminalPrintln("Error: Failed to write output file onto SD media storage.");
            }
        } else {
            terminalPrintln("Changes discarded.");
        }
    } else {
        terminalPrintln("Sprite editor closed.\nChanges discarded.\nReady.");
    }

    free(memoryStripBuffer);
    currentActivePaletteId = savedFgColor;
    kernelAPI.setTextColor(currentActivePaletteId);
    return;
  }
#if defined(ENABLE_VI)
  if (strncmp(rawCmd, "VI", 2) == 0) {
    char targetFile[FILENAME_SIZE];
    memset((char*)targetFile, 0, FILENAME_SIZE);
    if (strlen(rawCmd) > 3 and rawCmd[2] == ' ') {
      const char* filenameParam = rawCmd + 3;
      if (filenameParam[0] != '/') {
        snprintf(targetFile, FILENAME_SIZE, "/%s", filenameParam);
      } else {
        strncpy(targetFile, filenameParam, FILENAME_SIZE - 1);
        targetFile[FILENAME_SIZE - 1] = '\0';
      }
      trimCString(targetFile);
    }
    terminalPrintln("STARTING VI...");
    visual_editor(targetFile);
    return;
  }
#endif
  else if (strcmp(firstToken, "EDIT") == 0) {
    strncpy(previousPrompt, currentPrompt, PROMPT_SIZE - 1);
    previousPrompt[PROMPT_SIZE - 1] = '\0';

    strncpy(currentPrompt, "ED> ", PROMPT_SIZE - 1);
    currentPrompt[PROMPT_SIZE - 1] = '\0';

    if (firstSpace != NULL) {
      memset(baseFilename, 0, FILENAME_SIZE);
      strncpy(baseFilename, firstSpace + 1, FILENAME_SIZE - 1);
      baseFilename[FILENAME_SIZE - 1] = '\0';
      stripQuotes(baseFilename);
      trimCString(baseFilename);

      memset(fixedFilename, 0, FILENAME_SIZE);
      if (baseFilename[0] != '/') {
        snprintf(fixedFilename, FILENAME_SIZE, "/%s", baseFilename);
      } else {
        strncpy(fixedFilename, baseFilename, FILENAME_SIZE - 1);
        fixedFilename[FILENAME_SIZE - 1] = '\0';
      }

      terminalPrint("EDITING: ");
      terminalPrintln(fixedFilename);
      terminalPrintln("TYPE H FOR HELP, L TO LIST, A TO APPEND,");
      terminalPrintln("O TO OPEN NEW LINE BELOW THE LINE NUMBER,");
      terminalPrintln("E TO EDIT, S TO SAVE & EXIT, Q TO QUIT.");

      #define MAX_EDIT_LINES 250
      String lines[MAX_EDIT_LINES];
      int fileLineCount = 0;

      if (sdAvailable() && SD.exists(fixedFilename)) {
        File f = SD.open(fixedFilename, FILE_READ);
        if (f) {
          while (f.available() && fileLineCount < MAX_EDIT_LINES) {
            String l = f.readStringUntil('\n');
            l.trim();
            lines[fileLineCount++] = l;
          }
          f.close();

          snprintf(logBuf, TERM_COLS, "LOADED %d LINES.", fileLineCount);
          terminalPrintln(logBuf);
        }
      }

      bool editing = true;
      while (editing) {
        if (activeRowIndex >= TERM_ROWS) {
            scrollOffset = activeRowIndex - TERM_ROWS + 1;
        } else {
            scrollOffset = 0;
        }

        char initialPrompt[PROMPT_SIZE + 4];
        snprintf(initialPrompt, PROMPT_SIZE, "%s%s", currentPrompt, cursor);
        terminalPrint(initialPrompt);

        memset(inputBuffer, 0, INPUT_BUF_SIZE);
        String userEntry = "";
        bool readingInput = true;

        while (readingInput) {
          char pressedKey = getKeyPress(true);
          if (pressedKey > 0) {
            handleKeyPress(pressedKey);
            if (pressedKey == '\n') {
              userEntry = String(inputBuffer);
              memset(inputBuffer, 0, INPUT_BUF_SIZE);
              readingInput = false;
            }
          }
          delay(10);
        }

        userEntry.trim();
        if (userEntry.equalsIgnoreCase("L") || userEntry.substring(0, 2).equalsIgnoreCase("L ")) {
          if (fileLineCount == 0) {
            terminalPrintln("[EMPTY]");
          } else {
            int startLine = 0;
            int endLine = fileLineCount;
            if (userEntry.substring(0, 2).equalsIgnoreCase("L ")) {
              int spIdx = userEntry.indexOf(' ');
              if (spIdx != -1) {
                String args = userEntry.substring(spIdx + 1);
                args.trim();
                int commaIdx = args.indexOf(',');
                if (commaIdx != -1) {
                  startLine = args.substring(0, commaIdx).toInt();
                  if (startLine > 0) startLine -= 1;
                  endLine = args.substring(commaIdx + 1).toInt();
                } else {
                  startLine = args.toInt();
                  if (startLine > 0) startLine -= 1;
                  endLine = startLine + 1;
                }
              }
            }

            if (startLine < 0) startLine = 0;
            if (endLine > fileLineCount) endLine = fileLineCount;

            for (int i = startLine; i < endLine; i++) {
              terminalPrintln((String(i + 1) + ": " + lines[i]).c_str());
            }
          }
	  continue;
        }
        else if (userEntry.equalsIgnoreCase("A")) {
          terminalPrintln("APPENDING MODE. ENTER BLANK LINE TO EXIT.");

          char tempPrompt[PROMPT_SIZE] = "";
          strncpy(tempPrompt, (String(fileLineCount + 1) + "+ ").c_str(), PROMPT_SIZE);
          strncpy(currentPrompt, tempPrompt, PROMPT_SIZE - 1);
          currentPrompt[PROMPT_SIZE - 1] = '\0';
	  terminalPrint(currentPrompt);
	  terminalPrint(cursor);

          while (fileLineCount < MAX_EDIT_LINES) {
            if (activeRowIndex >= TERM_ROWS) scrollOffset = activeRowIndex - TERM_ROWS + 1;
            String appendLine = "";
            memset(inputBuffer, 0, INPUT_BUF_SIZE);
            bool readingLine = true;
            while (readingLine) {
              char pressedKey = getKeyPress(true);
              if (pressedKey > 0) {
                handleKeyPress(pressedKey);
                if (pressedKey == '\n') {
                  readingLine = false;
                  appendLine = String(inputBuffer);
                  memset(inputBuffer, 0, INPUT_BUF_SIZE);
                }
              }
              delay(10);
            }

            appendLine.trim();
            if (appendLine.length() == 0) {
                strncpy(currentPrompt, "ED> ", PROMPT_SIZE - 1);
                currentPrompt[PROMPT_SIZE - 1] = '\0';
	        break;
	    }
            lines[fileLineCount++] = appendLine;
            strncpy(tempPrompt, (String(fileLineCount + 1) + "+ ").c_str(), PROMPT_SIZE);
            strncpy(currentPrompt, tempPrompt, PROMPT_SIZE - 1);
            currentPrompt[PROMPT_SIZE - 1] = '\0';
	    terminalPrint(currentPrompt);
	    terminalPrint(cursor);
          }
	  continue;
        }
	else if (userEntry.substring(0, 2).equalsIgnoreCase("O ")) {
          terminalPrintln("INSERTING NEW LINE. ENTER BLANK LINE TO EXIT.");

          int insertionPoint = 0;
          int spIdx = userEntry.indexOf(' ');
          if (spIdx != -1) {
            String args = userEntry.substring(spIdx + 1);
            args.trim();
            insertionPoint = args.toInt();
          }

          char tempPrompt[PROMPT_SIZE] = "";
          strncpy(tempPrompt, (String(insertionPoint + 1) + "% ").c_str(), PROMPT_SIZE);
          strncpy(currentPrompt, tempPrompt, PROMPT_SIZE - 1);
          currentPrompt[PROMPT_SIZE - 1] = '\0';
	  terminalPrint(currentPrompt);
	  terminalPrint(cursor);

          while (fileLineCount < MAX_EDIT_LINES) {
            if (insertionPoint > fileLineCount) {
                insertionPoint = fileLineCount;
            }

            if (activeRowIndex >= TERM_ROWS) scrollOffset = activeRowIndex - TERM_ROWS + 1;
            
            String appendLine = "";
            memset(inputBuffer, 0, INPUT_BUF_SIZE);
            bool readingLine = true;
            
            while (readingLine) {
              char pressedKey = getKeyPress(true);
              if (pressedKey > 0) {
                handleKeyPress(pressedKey);
                if (pressedKey == '\n') {
                  readingLine = false;
                  appendLine = String(inputBuffer);
                  memset(inputBuffer, 0, INPUT_BUF_SIZE);
                }
              }
              delay(10);
            }

            appendLine.trim();
            
            if (appendLine.length() == 0) {
                strncpy(currentPrompt, "ED> ", PROMPT_SIZE - 1);
                currentPrompt[PROMPT_SIZE - 1] = '\0';
                break;
            }

            for (int i = fileLineCount; i > insertionPoint; i--) {
                lines[i] = lines[i - 1];
            }
            
            lines[insertionPoint] = appendLine;
            fileLineCount++;
            insertionPoint++;

            strncpy(tempPrompt, (String(insertionPoint + 1) + "% ").c_str(), PROMPT_SIZE);
            strncpy(currentPrompt, tempPrompt, PROMPT_SIZE - 1);
            currentPrompt[PROMPT_SIZE - 1] = '\0';
            
            terminalPrint(currentPrompt);
            terminalPrint(cursor);
          }
          continue;
	}
        else if (userEntry.equalsIgnoreCase("S")) {
          if (sdAvailable()) {
            SD.remove(fixedFilename);
            File f = SD.open(fixedFilename, FILE_WRITE);
            if (f) {
              for (int i = 0; i < fileLineCount; i++) {
                f.println(lines[i]);
              }
              f.close();
              terminalPrintln("FILE SAVED.");
            } else {
              terminalPrintln("WRITE FAILED.");
            }
          }
          editing = false;
	  continue;
        }
        if (userEntry.equalsIgnoreCase("E") || userEntry.substring(0, 2).equalsIgnoreCase("E ")) {
          if (userEntry.equalsIgnoreCase("E")) {
            terminalPrintln("USAGE: E line");
	  } else {
	    int editLine = 0;
            int spIdx = userEntry.indexOf(' ');
            if (spIdx != -1) {
              String args = userEntry.substring(spIdx + 1);
              args.trim();
              editLine = args.toInt();
            }
            if (editLine < 1 || editLine > fileLineCount) {
              terminalPrintln("ERR: OUT OF RANGE");
	    } else {
              terminalPrintln("EDIT MODE. ENTER TO SAVE & EXIT. ESC TO CANCEL.");
              char tempPrompt[PROMPT_SIZE] = "";
              strncpy(tempPrompt, (String(editLine) + "* ").c_str(), PROMPT_SIZE);
              strncpy(currentPrompt, tempPrompt, PROMPT_SIZE);
              currentPrompt[PROMPT_SIZE - 1] = '\0';
	      terminalPrint(currentPrompt);

              if (activeRowIndex >= TERM_ROWS) scrollOffset = activeRowIndex - TERM_ROWS + 1;
              memset(inputBuffer, 0, INPUT_BUF_SIZE);
              memcpy(inputBuffer, lines[editLine-1].c_str(), INPUT_BUF_SIZE);
  	      terminalPrint(inputBuffer);
	      terminalPrint(cursor);
              inputCursorPos = strlen(inputBuffer);
	      if (inputCursorPos >= (TERM_COLS - strlen(currentPrompt))) {
		 activeRowIndex--;
	      }
              bool editingLine = true;
              while (editingLine) {
                char pressedKey = getKeyPress(true);
                if (pressedKey > 0) {
                  handleKeyPress(pressedKey);
                  if (pressedKey == TKN_F3) {
		    terminalBuffer[activeRowIndex][strlen(terminalBuffer[activeRowIndex]) - strlen(currentPrompt) - strlen(cursor)] = '\0';
                    strncpy(currentPrompt, "ED> ", PROMPT_SIZE);
                    currentPrompt[PROMPT_SIZE - 1] = '\0';
                    editingLine = false;
		  }
		  if (pressedKey == '\n') {
                    lines[editLine-1] =  String(inputBuffer);
                    memset(inputBuffer, 0, INPUT_BUF_SIZE);
                    strncpy(currentPrompt, "ED> ", PROMPT_SIZE);
                    currentPrompt[PROMPT_SIZE - 1] = '\0';
                    editingLine = false;
                  }
                }
                delay(10);
              }
	    }
          }
	  continue;
        }
        else if (userEntry.equalsIgnoreCase("H")) {
          terminalPrintln("TYPE H FOR HELP, L TO LIST, A TO APPEND,");
          terminalPrintln("O TO OPEN NEW LINE BELOW THE LINE NUMBER,");
          terminalPrintln("E TO EDIT, S TO SAVE & EXIT, Q TO QUIT.");
	  continue;
	}
        else if (userEntry.equalsIgnoreCase("Q")) {
          terminalPrintln("CHANGES DISCARDED.");
          editing = false;
	  continue;
        }
        else  {
          terminalPrintln("ERR: UNKNOWN COMMAND.");
	}
      }
    } else {
      terminalPrintln("ERR: SPECIFY FILENAME");
    }

    strncpy(currentPrompt, previousPrompt, PROMPT_SIZE);
    currentPrompt[PROMPT_SIZE - 1] = '\0';
    return;
  }
  else if (strcmp(firstToken, "EXEC") == 0) {
    if (firstSpace != NULL) {
      char restOfCmd[MAX_LINE_LEN];
      strncpy(restOfCmd, firstSpace + 1, MAX_LINE_LEN);
      restOfCmd[MAX_LINE_LEN - 1] = '\0';
      trimCString(restOfCmd);

      int argc = 0;
      const int MAX_ARGS = 8;
      char argTokens[MAX_ARGS][FILENAME_SIZE];
      for(int i = 0; i < MAX_ARGS; i++) argTokens[i][0] = '\0';

      char* nextSpace = strchr(restOfCmd, ' ');
      memset(baseFilename, 0, FILENAME_SIZE);
      if (nextSpace == NULL) {
        strlcpy(baseFilename, restOfCmd, FILENAME_SIZE);
      } else {
        int flen = nextSpace - restOfCmd;
        if (flen >= (int)FILENAME_SIZE) flen = FILENAME_SIZE - 1;
        strncpy(baseFilename, restOfCmd, flen);
        baseFilename[flen] = '\0';
      }
      stripQuotes(baseFilename);
      trimCString(baseFilename);

      memset(fixedFilename, 0, FILENAME_SIZE);
      if (baseFilename[0] != '/') {
        snprintf(fixedFilename, FILENAME_SIZE, "/%s", baseFilename);
      } else {
        strncpy(fixedFilename, baseFilename, FILENAME_SIZE);
        fixedFilename[FILENAME_SIZE - 1] = '\0';
      }

      strlcpy(argTokens[argc++], fixedFilename, FILENAME_SIZE);

      if (nextSpace != NULL) {
        char remainingArgs[MAX_LINE_LEN];
        strncpy(remainingArgs, nextSpace + 1, MAX_LINE_LEN);
        remainingArgs[MAX_LINE_LEN - 1] = '\0';
        trimCString(remainingArgs);

        while (strlen(remainingArgs) > 0 && argc < MAX_ARGS) {
          char* sp = strchr(remainingArgs, ' ');
          if (sp == NULL) {
            strlcpy(argTokens[argc++], remainingArgs, FILENAME_SIZE);
            break;
          } else {
            *sp = '\0';
            strlcpy(argTokens[argc++], remainingArgs, FILENAME_SIZE);
            char tmp[MAX_LINE_LEN];
            strncpy(tmp, sp + 1, MAX_LINE_LEN);
            tmp[MAX_LINE_LEN - 1] = '\0';
            trimCString(tmp);
            strcpy(remainingArgs, tmp);
          }
        }
      }

      if (!sdAvailable()) { terminalPrintln("ERR: NO DISK"); return; }

      File file = SD.open(fixedFilename, FILE_READ);
      if (!file) { terminalPrintln("NOT FOUND"); return; }

      MDBHeader header;
      if (file.read((uint8_t*)&header, sizeof(MDBHeader)) != sizeof(MDBHeader)) {
          terminalPrintln("ERR: INVALID HEADER READ");
          file.close();
          return;
      }

      size_t argvArraySize = (argc + 1) * sizeof(char*);
      size_t argsStringsSize = 0;
      for (int i = 0; i < argc; i++) argsStringsSize += (strlen(argTokens[i]) + 1);
      size_t alignedArgsStringsSize = (argsStringsSize + 3) & ~3;

      size_t totalDramAllocation = header.dramSize + argvArraySize + alignedArgsStringsSize;
      uint8_t* localDramBuffer = (uint8_t*)malloc(totalDramAllocation);
      uint8_t* localIramBuffer = (uint8_t*)heap_caps_malloc(header.iramSize, MALLOC_CAP_32BIT | MALLOC_CAP_EXEC);
      uint8_t* iramStagingArea = (uint8_t*)malloc(header.iramSize);

      if (localDramBuffer == NULL || localIramBuffer == NULL || iramStagingArea == NULL) {
          terminalPrintln("ERR: OUT OF RAM");
          if (localDramBuffer) free(localDramBuffer);
          if (localIramBuffer) heap_caps_free(localIramBuffer);
          if (iramStagingArea) free(iramStagingArea);
          file.close();
          return;
      }

      memset(localDramBuffer, 0, totalDramAllocation);

      // =========================
      // THE KERNEL SEGMENT LOADER
      // =========================
      size_t alignedIramSize = (header.iramSize + 3) & ~3;

      file.seek(sizeof(MDBHeader));
      file.read(iramStagingArea, header.iramSize);

      file.seek(sizeof(MDBHeader) + alignedIramSize);
      file.read(localDramBuffer, header.dramSize);
      size_t actualFileSize = file.size();

      file.close();

#if defined(SERIAL_DEBUG)
      Serial.printf("\n\r--- [MDB DEBUG: %s] ---\n\r", fixedFilename);
      Serial.printf("Header - dramSize:    %d (0x%04X)\n\r", header.dramSize, header.dramSize);
      Serial.printf("Header - iramSize:    %d (0x%04X)\n\r", header.iramSize, header.iramSize);
      Serial.printf("Header - iramSize(aligned):%d (0x%04X)\n\r", alignedIramSize, alignedIramSize);
      Serial.printf("Header - entryOffset: %d (0x%04X)\n\r", header.entryOffset, header.entryOffset);
      Serial.printf("Header - gotOffset:   %d (0x%04X)\n\r", header.gotFileOffset, header.gotFileOffset);
      Serial.printf("Runtime - localDramBuffer Alloc Base: 0x%08X\n\r", (uint32_t)localDramBuffer);
      Serial.printf("Runtime - localIramBuffer Alloc Base: 0x%08X\n\r", (uint32_t)localIramBuffer);

      Serial.printf("\nScanning Literal Table Entries across full IRAM...\n\r");
#endif
      // ========================================
      // UNIVERSAL DUAL-SEGMENT RELOCATION ENGINE
      // ========================================
      const uint32_t iramStart = sizeof(MDBHeader);
      const uint32_t iramEnd   = iramStart + alignedIramSize;
      const uint32_t dramStart = iramEnd;
      const uint32_t dramEnd   = dramStart + header.dramSize;

      // --- PHASE 1: SCAN AND PATCH FULL IRAM LITERAL POOL ---
      uint32_t* literalPool = (uint32_t*)iramStagingArea;
      size_t literalWordCount = header.entryOffset / 4;

      for (size_t i = 0; i < literalWordCount; i++) {
          uint32_t rawVal = literalPool[i];
          uint32_t patchedAddr = 0;
          const char* targetSegment = nullptr;

          if ((rawVal & 3) == 0) {
              if (rawVal >= iramStart && rawVal < iramEnd) {
                  patchedAddr = (rawVal - iramStart) + (uint32_t)localIramBuffer;
                  targetSegment = "IRAM";
              } else if (rawVal >= dramStart && rawVal <= dramEnd) {
                  patchedAddr = (rawVal - dramStart) + (uint32_t)localDramBuffer;
                  targetSegment = "DRAM";
              }
          }
          else {
              uint32_t baseAddr = rawVal & ~3;
              uint32_t byteOffset = rawVal & 3;

              if (byteOffset == 2) {
                  if (baseAddr >= iramStart && baseAddr < iramEnd) {

                      if (baseAddr + byteOffset < iramEnd) {
                          patchedAddr = (baseAddr - iramStart) + (uint32_t)localIramBuffer + byteOffset;
                          targetSegment = "IRAM_UNALIGNED";
                      }
                  }
              }
              else if (baseAddr >= dramStart && baseAddr <= dramEnd) {
                  if (byteOffset != 2 && (baseAddr + byteOffset <= dramEnd)) {
                      patchedAddr = (baseAddr - dramStart) + (uint32_t)localDramBuffer + byteOffset;
                      targetSegment = "DRAM_UNALIGNED";
                  }
              }
          }

          if (targetSegment) {
              literalPool[i] = patchedAddr;
#if defined(SERIAL_DEBUG)
               Serial.printf("  Pool [%d] @ 0x%04X (Raw: 0x%08X) -> 🛠️  PATCHED %s: 0x%08X\n\r",
                            i, (i * 4) + iramStart, rawVal, targetSegment, patchedAddr);
#endif
          }
      }

      memcpy(localIramBuffer, iramStagingArea, alignedIramSize);
      free(iramStagingArea);

      // --- PHASE 2: SCAN AND PATCH GLOBAL OFFSET TABLE (GOT) ---
      uint32_t gotDramOffset = header.gotFileOffset - iramEnd;

      if (gotDramOffset < header.dramSize && header.gotFileOffset < actualFileSize) {
          uint32_t* realGotTable = (uint32_t*)(localDramBuffer + gotDramOffset);

          size_t remainingDramBytes = header.dramSize - gotDramOffset;
          size_t gotWordCount = remainingDramBytes / 4;

          for (size_t i = 0; i < gotWordCount; i++) {
              uint32_t rawGot = realGotTable[i];

              if (rawGot >= iramStart && rawGot < iramEnd) {
                  realGotTable[i] = (rawGot - iramStart) + (uint32_t)localIramBuffer;
#if defined(SERIAL_DEBUG)
                  Serial.printf("  GOT [%d] (Raw: 0x%08X) -> 🛠️  PATCHED IRAM: 0x%08X\n\r", i, rawGot, realGotTable[i]);
#endif
              } else if (rawGot >= dramStart && rawGot <= dramEnd) {
                  realGotTable[i] = (rawGot - dramStart) + (uint32_t)localDramBuffer;
#if defined(SERIAL_DEBUG)
                  Serial.printf("  GOT [%d] (Raw: 0x%08X) -> 🛠️  PATCHED DRAM: 0x%08X\n\r", i, rawGot, realGotTable[i]);
#endif
              }
          }
      }

#if defined(SERIAL_DEBUG)
      Serial.printf("\n\rFirst 32 Bytes of DRAM Payload (Raw Character Look):\n\r");
      for (int i = 0; i < 32; i += 4) {
          Serial.printf("  DRAM + 0x%02X: %02X %02X %02X %02X | %c%c%c%c\n\r",
                        i,
                        localDramBuffer[i], localDramBuffer[i+1], localDramBuffer[i+2], localDramBuffer[i+3],
                        (localDramBuffer[i] >= 32 && localDramBuffer[i] <= 126) ? localDramBuffer[i] : '.',
                        (localDramBuffer[i+1] >= 32 && localDramBuffer[i+1] <= 126) ? localDramBuffer[i+1] : '.',
                        (localDramBuffer[i+2] >= 32 && localDramBuffer[i+2] <= 126) ? localDramBuffer[i+2] : '.',
                        (localDramBuffer[i+3] >= 32 && localDramBuffer[i+3] <= 126) ? localDramBuffer[i+3] : '.');
      }
      Serial.println("----------------------------------------\n\r");
#endif
      // =======================
      // DISPATCH EXECUTION TASK
      // =======================
      size_t alignedDramSize = (header.dramSize + 3) & ~3;

      ExecTaskParams* localTParams = (ExecTaskParams*)malloc(sizeof(ExecTaskParams));
      char** dramArgvArray = (char**)(localDramBuffer + alignedDramSize);
      char* dramArgsStringsPtr = (char*)(localDramBuffer + alignedDramSize + argvArraySize);

      for (int i = 0; i < argc; i++) {
          dramArgvArray[i] = dramArgsStringsPtr;
          strcpy(dramArgsStringsPtr, argTokens[i]);
          dramArgsStringsPtr += (strlen(argTokens[i]) + 1);
      }
      dramArgvArray[argc] = NULL;

      volatile bool binaryIsRunning = true;
      int appExitStatus = 0;
      TaskHandle_t binaryTaskHandle = NULL;

      localTParams->codeBuffer   = localIramBuffer;
      localTParams->dataBuffer   = localDramBuffer;
      localTParams->api          = &kernelAPI;
      localTParams->isRunning    = &binaryIsRunning;
      localTParams->argc         = argc;
      localTParams->argv         = dramArgvArray;
      localTParams->exitCode     = &appExitStatus;
      localTParams->entryOffset  = header.entryOffset;
      localTParams->dramSize     = header.dramSize;

      size_t totalTaskStackDepthWords = 5120;
      int mult = (header.iramSize + header.dramSize) / 512;
      totalTaskStackDepthWords += (512 * mult);
      if (totalTaskStackDepthWords < 6144) (totalTaskStackDepthWords = 6144);
      if (totalTaskStackDepthWords > 20480) (totalTaskStackDepthWords = 20480);

      BaseType_t taskCreated = xTaskCreatePinnedToCore(
          nativeBinaryTaskWorker,
          "NativeBinTask",
          totalTaskStackDepthWords,
          localTParams,
          1,
          &binaryTaskHandle,
          1
      );

      while (true) {
          if (binaryTaskHandle != NULL && eTaskGetState(binaryTaskHandle) == eDeleted) {
              binaryTaskHandle = NULL;
              break;
          }

          if (!binaryIsRunning) {
              vTaskDelay(pdMS_TO_TICKS(150));
              break;
          }

          if (digitalRead(HARD_BREAK_PIN) == LOW) {
            unsigned long pressStartTime = millis();
            bool triggeredLongPress = false;

            while (digitalRead(HARD_BREAK_PIN) == LOW) {
              if (!triggeredLongPress && (millis() - pressStartTime >= 2000)) {
                triggeredLongPress = true;
              }
              vTaskDelay(pdMS_TO_TICKS(10));
            }

            if (triggeredLongPress) {
                captureScreenshot();
            } else {
              if (millis() - pressStartTime > 50) {
                terminalPrintln("\nBREAK\n");
                if (binaryTaskHandle != NULL) {
                    vTaskDelete(binaryTaskHandle);
                    vTaskDelay(pdMS_TO_TICKS(50));
                    binaryTaskHandle = NULL;
                }
                appExitStatus = -1;
                break;
              }
            }
          }

          vTaskDelay(pdMS_TO_TICKS(10));
      }

      if (localIramBuffer != NULL) { heap_caps_free(localIramBuffer); localIramBuffer = NULL; }
      if (localDramBuffer != NULL) { free(localDramBuffer);           localDramBuffer = NULL; }
      if (localTParams != NULL)    { free(localTParams);              localTParams = NULL; }
      return;
    } else {
      terminalPrintln("ERR: SPECIFY BINARY");
    }
    return;
  }
  if (strcasecmp(cmd, "N:") == 0) {
    if (!netFsMounted) {
        terminalPrintln("Network drive N: not mounted.\nUse NETMOUNT <ip> [port]\n");
    } else {
        currentDrive = DRIVE_N;
    }
    return;
  }
  if (strcasecmp(cmd, "C:") == 0) {
    currentDrive = DRIVE_C;
    return;
  }
  else if (strcasecmp(firstToken, "NETMOUNT") == 0) {
    if (firstSpace == NULL) {
      terminalPrintln("Usage: NETMOUNT <host_ip> [port]\n");
      return;
    }

    char args[64];
    strncpy(args, firstSpace + 1, sizeof(args) - 1);
    args[sizeof(args) - 1] = '\0';
    trimCString(args);

    if (args[0] == '\0') {
      terminalPrintln("Usage: NETMOUNT <host_ip> [port]\n");
      return;
    }

    uint16_t port = 9000;
    char* spaceIdx = strchr(args, ' ');
    if (spaceIdx != NULL) {
      *spaceIdx = '\0';
      char* portStr = spaceIdx + 1;
      trimCString(portStr);
      if (portStr[0] != '\0') {
        port = static_cast<uint16_t>(atoi(portStr));
      }
    }

    if (mountNetFS(args, port)) {
      netFsMounted = true;
      terminalPrintln("Mounted as N:\\\n");
    } else {
      terminalPrintln("Failed to connect\n");
    }
    return;
  }
  else if (strcmp(firstToken, "NEW") == 0) {
    clearProgram();
    kernelAPI.clear();
    redrawTerminal();
    printLogo();
    return;
  }
  else if (strcmp(firstToken, "FREE") == 0) {
    uint32_t freeRam = ESP.getFreeHeap();
    char ramBuf[48];
    snprintf(ramBuf, 48, "FREE RAM: %u BYTES", freeRam);
    terminalPrintln(ramBuf);
    snprintf(ramBuf, 48, "(%u KB AVAILABLE)", freeRam / 1024);
    terminalPrintln(ramBuf);
    return;
  }
  else if (strcmp(firstToken, "MEMMAP") == 0) {
    bool includeVars = false;

    if (firstSpace != NULL) {
      char varArg[16];
      memset(varArg, 0, sizeof(varArg));
      strncpy(varArg, firstSpace + 1, sizeof(varArg) - 1);
      varArg[sizeof(varArg) - 1] = '\0';
      trimCString(varArg);

      if (strcasecmp(varArg, "VARS") == 0) {
        includeVars = true;
      }
    }

    printMemoryMap(includeVars);
    return;
  }
  else if (strcmp(firstToken, "HELP") == 0) {
    terminalPrintln("DOS:  DIR, DUMP, DUMPS, LOAD, LOAD$,");
    terminalPrintln("      SAVE, SAVE$, DELETE");
#if defined(ENABLE_PICOC)
    terminalPrintln("SYS:  CRUN, EDIT, EXEC, FREE, HELP,");
#else
    terminalPrintln("SYS:  EDIT, EXEC, FREE, HELP,");
#endif
    terminalPrintln("      LIST, MEMMAP, NEW, RUN, SPREDIT,");
#if defined(ENABLE_VI)
    terminalPrintln("      VI, WIFIUP, WIFIDOWN");
#else
    terminalPrintln("      WIFIUP, WIFIDOWN");
#endif
    terminalPrintln("CODE: BEEP, BGCOLOR, CIRCLE, CLEAR,");
    terminalPrintln("      COLOR, COS(, DELAY,");
    terminalPrintln("      FALSE, FILLCIRCLE, FILLRECT,");
#if defined(ENABLE_JPEG)
    terminalPrintln("      GOSUB, GOTO, HIGH, IF, IMVIEW,");
#else
    terminalPrintln("      GOSUB, GOTO, HIGH, IF,");
#endif
    terminalPrintln("      INKEY, INPUT, INREAD, INT(,");
    terminalPrintln("      IOSET, KEY, LET, LINE, LN(,");
    terminalPrintln("      LOW, PEEK, PLOT, POKE, PRINT,");
    terminalPrintln("      RECT, RETURN, RND, RND(, SIN(,");
    terminalPrintln("      SQR(, TERMHEIGHT, TERMWIDTH,");
    terminalPrintln("      TOUCH, TRUE, VAL(");
    return;
  }
  else {
    char lookupName[FILENAME_SIZE];
    strncpy(lookupName, firstToken, FILENAME_SIZE);
    lookupName[FILENAME_SIZE - 1] = '\0';
    trimCString(lookupName);

    if (sdAvailable() && strlen(lookupName) > 0) {
      char checkPath[FILENAME_SIZE];

      snprintf(checkPath, FILENAME_SIZE, "/%s.BIN", lookupName);
      if (SD.exists(checkPath)) {
        snprintf(cmd, MAX_LINE_LEN, "EXEC %s%s", checkPath, (firstSpace != NULL ? firstSpace : ""));
        cmd[MAX_LINE_LEN - 1] = '\0';
        continue;
      }

      snprintf(checkPath, FILENAME_SIZE, "/%s.BAS", lookupName);
      if (SD.exists(checkPath)) {
        snprintf(cmd, MAX_LINE_LEN, "RUN %s", checkPath);
        cmd[MAX_LINE_LEN - 1] = '\0';
        continue;
      }
    }
    int dummyIdx = 0;
    if (!runSingleLine(cmd, dummyIdx)) {
      terminalPrintln("UNKNOWN COMMAND OR FILE");
    }
    return;
  }
 }
}

bool runSingleLine(const char* rawLine, int &currentLineIdx) {
  char line[MAX_LINE_LEN];
  strncpy(line, rawLine, MAX_LINE_LEN);
  line[MAX_LINE_LEN - 1] = '\0';
  trimCString(line);

  int totalLen = strlen(line);
  if (totalLen == 0) return true;

  // ==========================================
  // 1. UNIFIED PRINT ENGINE
  // ==========================================
  if (strncmp(line, "PRINT ", 6) == 0 || strncmp(line, "PRINT(", 6) == 0) {
    char* payload = line + 6;
    if (line[5] == '(') {
      char* rParen = rindex(payload, ')');
      if (rParen) *rParen = '\0';
    }
    trimCString(payload);

    int startIdx = 0;
    int payloadLen = strlen(payload);
    while (startIdx < payloadLen) {
      int nextDelim = -1;
      bool insideQuotes = false;
      for (int i = startIdx; i < payloadLen; i++) {
        if (payload[i] == '"') insideQuotes = !insideQuotes;
        if (!insideQuotes && (payload[i] == ',' || payload[i] == ';')) {
          nextDelim = i;
          break;
        }
      }

      int endIdx = (nextDelim == -1) ? payloadLen : nextDelim;

      char token[MAX_LINE_LEN];
      int tokenChunk = endIdx - startIdx;
      if (tokenChunk >= (int)MAX_LINE_LEN) tokenChunk = MAX_LINE_LEN - 1;
      strncpy(token, payload + startIdx, tokenChunk);
      token[tokenChunk] = '\0';
      trimCString(token);
      int tLen = strlen(token);

      if (tLen > 0 && token[tLen - 1] == '$') {
        kernelAPI.print(getStringVariable(token));
      }
      else if (tLen >= 2 && token[0] == '"' && token[tLen - 1] == '"') {
        token[tLen - 1] = '\0';
        kernelAPI.print(token + 1);
      }
      else if (tLen > 0) {
        char valBuf[16];
        snprintf(valBuf, 16, "%d", evaluateExpression(token));
        kernelAPI.print(valBuf);
      }

      if (nextDelim != -1 && payload[nextDelim] == ',') {
        kernelAPI.print("    ");
      }

      startIdx = endIdx + 1;
    }

    kernelAPI.println("");
    return true;
  }

  // ==========================================
  // 2. CONTROL FLOW & BRANCH PRIMITIVES
  // ==========================================
  if (strncmp(line, "GOTO ", 5) == 0) {
    int targetLine = atoi(line + 5);
    for (int i = 0; i < programLineCount; i++) {
      if (programMemory[i].lineNumber == targetLine) {
        currentLineIdx = i;
        return true;
      }
    }
    memset(errBuf, 0, TERM_COLS);
    snprintf(errBuf, TERM_COLS, "ERR: GOTO TARGET MISSING %d", targetLine);
    kernelAPI.println(errBuf);
    return false;
  }

  if (strncmp(line, "GOSUB ", 6) == 0) {
    int targetLine = atoi(line + 6);
    if (stackPointer >= MAX_STACK_DEPTH) {
      kernelAPI.println("ERR: STACK OVERFLOW");
      return false;
    }

    subroutineCallStack[stackPointer] = currentLineIdx;
    stackPointer++;

    for (int i = 0; i < programLineCount; i++) {
      if (programMemory[i].lineNumber == targetLine) {
        currentLineIdx = i;
        return true;
      }
    }
    memset(errBuf, 0, TERM_COLS);
    snprintf(errBuf, TERM_COLS, "ERR: GOSUB TARGET MISSING %d", targetLine);
    kernelAPI.println(errBuf);
    return false;
  }

  if (strcmp(line, "RETURN") == 0) {
    if (stackPointer <= 0) {
      kernelAPI.println("ERR: RETURN WITHOUT GOSUB");
      return false;
    }
    stackPointer--;
    currentLineIdx = subroutineCallStack[stackPointer];
    return true;
  }

  if (strcmp(line, "END") == 0) { currentLineIdx = programLineCount; return true; }

  // ==========================================
  // 3. UNIFIED SOUND & TIMING DIRECTIVES
  // ==========================================
  if (strncmp(line, "DELAY ", 6) == 0 || strncmp(line, "PAUSE ", 6) == 0) {
    char* arg = line + 6;
    trimCString(arg);
    int ms = evaluateExpression(arg);
    if (ms > 0) {
      kernelAPI.delay((int)ms);
    }
    return true;
  }

  if (strncmp(line, "BEEP ", 5) == 0) {
    char* args = line + 5;
    char* commaIdx = strchr(args, ',');
    if (commaIdx != NULL) {
      *commaIdx = '\0';
      int freq = evaluateExpression(args);
      int duration = evaluateExpression(commaIdx + 1);
      if (freq > 0 && duration > 0) {
        kernelAPI.beep(freq, duration);
        return true;
      }
    }
    kernelAPI.println("ERR: INVALID BEEP ARGS");
    return false;
  }

  // ==========================================
  // 4. UNIFIED MEMORY STRUCT ADRESSING
  // ==========================================
  if (strncmp(line, "POKE ", 5) == 0) {
    char* args = line + 5;
    char* commaIdx = strchr(args, ',');
    if (commaIdx != NULL) {
      *commaIdx = '\0';
      int address = evaluateExpression(args);
      int value = evaluateExpression(commaIdx + 1);

      kernelAPI.poke(address, value);
      return true;
    }
    kernelAPI.println("ERR: INVALID POKE ARGS");
    return false;
  }

  // ==========================================
  // 5. UNIFIED GRAPHICS REDRAW MATRIX PIPELINES
  // ==========================================
  if (strncmp(line, "COLOR ", 6) == 0) {
    char* arg = line + 6;
    trimCString(arg);
    int colorId = evaluateExpression(arg);

    kernelAPI.setTextColor(colorId);
    return true;
  }

  if (strncmp(line, "BGCOLOR ", 8) == 0) {
    char* arg = line + 8;
    trimCString(arg);
    int colorId = evaluateExpression(arg);

    kernelAPI.setBgColor(colorId);
    return true;
  }

  if (strncmp(line, "FILLRECT ", 9) == 0) {
    char* args = line + 9;
    char* p1 = strchr(args, ','); if (!p1) { kernelAPI.println("ERR: RECT SYNTAX"); return false; } *p1 = '\0';
    char* p2 = strchr(p1 + 1, ','); if (!p2) { kernelAPI.println("ERR: RECT SYNTAX"); return false; } *p2 = '\0';
    char* p3 = strchr(p2 + 1, ','); if (!p3) { kernelAPI.println("ERR: RECT SYNTAX"); return false; } *p3 = '\0';
    char* p4 = strchr(p3 + 1, ','); if (!p4) { kernelAPI.println("ERR: RECT SYNTAX"); return false; } *p4 = '\0';

    int x       = evaluateExpression(args);
    int y       = evaluateExpression(p1 + 1);
    int w       = evaluateExpression(p2 + 1);
    int h       = evaluateExpression(p3 + 1);
    int colorId = evaluateExpression(p4 + 1);

    kernelAPI.fillRect(x, y, w, h, colorId);
    return true;
  }

  if (strncmp(line, "RECT ", 5) == 0) {
    char* args = line + 5;
    char* p1 = strchr(args, ','); if (!p1) { kernelAPI.println("ERR: RECT SYNTAX"); return false; } *p1 = '\0';
    char* p2 = strchr(p1 + 1, ','); if (!p2) { kernelAPI.println("ERR: RECT SYNTAX"); return false; } *p2 = '\0';
    char* p3 = strchr(p2 + 1, ','); if (!p3) { kernelAPI.println("ERR: RECT SYNTAX"); return false; } *p3 = '\0';
    char* p4 = strchr(p3 + 1, ','); if (!p4) { kernelAPI.println("ERR: RECT SYNTAX"); return false; } *p4 = '\0';

    int x       = evaluateExpression(args);
    int y       = evaluateExpression(p1 + 1);
    int w       = evaluateExpression(p2 + 1);
    int h       = evaluateExpression(p3 + 1);
    int colorId = evaluateExpression(p4 + 1);

    kernelAPI.drawRect(x, y, w, h, colorId);
    return true;
  }

  if (strncmp(line, "CIRCLE ", 7) == 0) {
    char* args = line + 7;
    char* p1 = strchr(args, ','); if (!p1) { kernelAPI.println("ERR: CIRCLE SYNTAX"); return false; } *p1 = '\0';
    char* p2 = strchr(p1 + 1, ','); if (!p2) { kernelAPI.println("ERR: CIRCLE SYNTAX"); return false; } *p2 = '\0';
    char* p3 = strchr(p2 + 1, ','); if (!p3) { kernelAPI.println("ERR: CIRCLE SYNTAX"); return false; } *p3 = '\0';

    int x       = evaluateExpression(args);
    int y       = evaluateExpression(p1 + 1);
    int r       = evaluateExpression(p2 + 1);
    int colorId = evaluateExpression(p3 + 1);

    kernelAPI.drawCircle(x, y, r, colorId);
    return true;
  }

  if (strncmp(line, "FILLCIRCLE ", 11) == 0) {
    char* args = line + 11;
    char* p1 = strchr(args, ','); if (!p1) { kernelAPI.println("ERR: CIRCLE SYNTAX"); return false; } *p1 = '\0';
    char* p2 = strchr(p1 + 1, ','); if (!p2) { kernelAPI.println("ERR: CIRCLE SYNTAX"); return false; } *p2 = '\0';
    char* p3 = strchr(p2 + 1, ','); if (!p3) { kernelAPI.println("ERR: CIRCLE SYNTAX"); return false; } *p3 = '\0';

    int x       = evaluateExpression(args);
    int y       = evaluateExpression(p1 + 1);
    int r       = evaluateExpression(p2 + 1);
    int colorId = evaluateExpression(p3 + 1);

    kernelAPI.fillCircle(x, y, r, colorId);
    return true;
  }

  if (strncmp(line, "LINE ", 5) == 0) {
    char* args = line + 5;
    char* p1 = strchr(args, ','); if (!p1) { kernelAPI.println("ERR: LINE SYNTAX"); return false; } *p1 = '\0';
    char* p2 = strchr(p1 + 1, ','); if (!p2) { kernelAPI.println("ERR: LINE SYNTAX"); return false; } *p2 = '\0';
    char* p3 = strchr(p2 + 1, ','); if (!p3) { kernelAPI.println("ERR: LINE SYNTAX"); return false; } *p3 = '\0';
    char* p4 = strchr(p3 + 1, ','); if (!p4) { kernelAPI.println("ERR: LINE SYNTAX"); return false; } *p4 = '\0';

    int x1      = evaluateExpression(args);
    int y1      = evaluateExpression(p1 + 1);
    int x2      = evaluateExpression(p2 + 1);
    int y2      = evaluateExpression(p3 + 1);
    int colorId = evaluateExpression(p4 + 1);

    kernelAPI.drawLine(x1, y1, x2, y2, colorId);
    return true;
  }

  if (strncmp(line, "PLOT ", 5) == 0) {
    char* args = line + 5;
    char* firstComma = strchr(args, ',');
    if (firstComma != NULL) {
      *firstComma = '\0';
      char* secondComma = strchr(firstComma + 1, ',');
      if (secondComma != NULL) {
        *secondComma = '\0';
        int x       = evaluateExpression(args);
        int y       = evaluateExpression(firstComma + 1);
        int colorId = evaluateExpression(secondComma + 1);

        kernelAPI.plot(x, y, colorId);
        return true;
      }
    }
    kernelAPI.println("ERR: INVALID PLOT ARGS");
    return false;
  }
#if defined(ENABLE_JPEG)
  if (strncmp(line, "IMVIEW ", 7) == 0) {
    char* args = line + 7;
    char* firstComma = strchr(args, ',');
    if (firstComma != NULL) {
      *firstComma = '\0';
      char* secondComma = strchr(firstComma + 1, ',');
      if (secondComma != NULL) {
        *secondComma = '\0';
        memset(baseFilename, 0, FILENAME_SIZE);
        strncpy(baseFilename, args, FILENAME_SIZE);
        baseFilename[FILENAME_SIZE - 1] = '\0';
        stripQuotes(baseFilename);
        trimCString(baseFilename);
        int x = evaluateExpression(firstComma + 1);
        int y = evaluateExpression(secondComma + 1);

        kernelAPI.drawJpeg(baseFilename, x, y);
        while (getKeyPress(true) == 0) delay(10);
        kernelAPI.clear();
	return true;
      }
    } else {
      terminalPrintln("ERR: INVALID IMVIEW ARGS");
    }
    return false;
  }
#endif
  if (strcmp(line, "CLEAR") == 0 || strcmp(line, "CLS") == 0) {
    kernelAPI.clear();
    return true;
  }

  // ==========================================
  // 6. UNIFIED UI KEYBOARD AND DATA INPUT
  // ==========================================
  if (strncmp(line, "INKEY ", 6) == 0) {
    char varTarget[MAX_LINE_LEN];
    strncpy(varTarget, line + 6, MAX_LINE_LEN);
    varTarget[MAX_LINE_LEN - 1] = '\0';
    trimCString(varTarget);

    if (strlen(varTarget) > 0) {
      char foundKey = (char)kernelAPI.inkey();
      int targetLen = strlen(varTarget);

      if (varTarget[targetLen - 1] == '$') {
        char kStr[2] = { foundKey, '\0' };
        setStringVariable(varTarget, kStr);
      } else {
        setVariable(varTarget, (int)foundKey);
      }
      return true;
    }
    kernelAPI.println("ERR: INVALID INKEY ARGS");
    return false;
  }

  if (strncmp(line, "INPUT ", 6) == 0 || strncmp(line, "KEY ", 4) == 0) {
    bool read_key = false;
    char args[MAX_LINE_LEN];
    if (strncmp(line, "KEY ", 4) == 0) {
      read_key = true;
      strncpy(args, line + 4, MAX_LINE_LEN);
    } else {
      strncpy(args, line + 6, MAX_LINE_LEN);
    }
    args[MAX_LINE_LEN - 1] = '\0';
    trimCString(args);

    char promptStr[PROMPT_SIZE] = "";
    char varTarget[MAX_LINE_LEN] = "";
    bool withNewline = false;

    char* commaIdx = strrchr(args, ',');
    char* scolanIdx = strrchr(args, ';');
    if (commaIdx != NULL) {
      withNewline = true;
      *commaIdx = '\0';
      strncpy(promptStr, args, PROMPT_SIZE);
      strncpy(varTarget, commaIdx + 1, MAX_LINE_LEN);
    } else if (scolanIdx != NULL) {
      withNewline = false;
      *scolanIdx = '\0';
      strncpy(promptStr, args, PROMPT_SIZE);
      strncpy(varTarget, scolanIdx + 1, MAX_LINE_LEN);
    } else {
      strncpy(varTarget, args, MAX_LINE_LEN);
    }
    trimCString(promptStr);
    trimCString(varTarget);

    int pLen = strlen(promptStr);
    if (pLen >= 2 && promptStr[0] == '"' && promptStr[pLen - 1] == '"') {
      promptStr[pLen - 1] = '\0';
      memmove(promptStr, promptStr + 1, pLen - 1);
    }

    if (strlen(varTarget) > 0) {
      char targetBuffer[INPUT_BUF_SIZE] = "";

      if (read_key) {
        char k = 0;
        while (k == 0) {
            k = (char)kernelAPI.inkey();
            delay(10);
        }
        targetBuffer[0] = k;
        targetBuffer[1] = '\0';
      }
      else {
        if (strlen(promptStr) > 0 && withNewline) {
            kernelAPI.println(promptStr);
            kernelAPI.inputStr("", targetBuffer, INPUT_BUF_SIZE);
        } else {
            kernelAPI.inputStr(strlen(promptStr) > 0 ? promptStr : NULL, targetBuffer, INPUT_BUF_SIZE);
        }
      }

      int vLen = strlen(varTarget);
      if (varTarget[vLen - 1] == '$') {
        setStringVariable(varTarget, targetBuffer);
      } else {
        setVariable(varTarget, evaluateExpression(targetBuffer));
      }
      return true;
    }

    kernelAPI.println("ERR: INVALID INPUT ARGS");
    return false;
  }

  // ==========================================
  // 7. MAPPED INTERPRETER LOGIC
  // ==========================================
  if (strncmp(line, "IF ", 3) == 0) {
    char upperLine[MAX_LINE_LEN];
    strncpy(upperLine, line, MAX_LINE_LEN);
    upperLine[MAX_LINE_LEN - 1] = '\0';
    for (int i = 0; upperLine[i]; i++) upperLine[i] = toupper((unsigned char)upperLine[i]);

    char* splitPtr = strstr(upperLine, "THEN");
    bool isThenSplit = (splitPtr != NULL);
    if (!isThenSplit) {
      splitPtr = strstr(upperLine, "GOTO");
    }

    if (splitPtr != NULL) {
      int splitOffset = splitPtr - upperLine;

      char expression[MAX_LINE_LEN];
      strncpy(expression, line + 3, splitOffset - 3);
      expression[splitOffset - 3] = '\0';
      trimCString(expression);

      char trailingAction[MAX_LINE_LEN];
      strncpy(trailingAction, line + splitOffset + 4, MAX_LINE_LEN);
      trailingAction[MAX_LINE_LEN - 1] = '\0';
      trimCString(trailingAction);

      enum Op { EQUAL, NOT_EQUAL, GREATER, LESS, G_EQUAL, L_EQUAL, NONE };
      Op foundOp = NONE; int opPos = -1; int opLen = 1;

      char* opSearch;
      if ((opSearch = strstr(expression, "==")) != NULL) { foundOp = EQUAL; opPos = opSearch - expression; opLen = 2; }
      else if ((opSearch = strstr(expression, "!=")) != NULL) { foundOp = NOT_EQUAL; opPos = opSearch - expression; opLen = 2; }
      else if ((opSearch = strstr(expression, ">=")) != NULL) { foundOp = G_EQUAL; opPos = opSearch - expression; opLen = 2; }
      else if ((opSearch = strstr(expression, "<=")) != NULL) { foundOp = L_EQUAL; opPos = opSearch - expression; opLen = 2; }
      else if ((opSearch = strstr(expression, ">")) != NULL)  { foundOp = GREATER; opPos = opSearch - expression; }
      else if ((opSearch = strstr(expression, "<")) != NULL)  { foundOp = LESS; opPos = opSearch - expression; }
      else if ((opSearch = strstr(expression, "=")) != NULL)   { foundOp = EQUAL; opPos = opSearch - expression; }

      if (foundOp != NONE) {
        char leftSide[MAX_LINE_LEN];
        strncpy(leftSide, expression, opPos);
        leftSide[opPos] = '\0';
        trimCString(leftSide);

        char rightSide[MAX_LINE_LEN];
        strncpy(rightSide, expression + opPos + opLen, MAX_LINE_LEN);
        rightSide[MAX_LINE_LEN - 1] = '\0';
        trimCString(rightSide);

        bool conditionMet = false;
        int lLen = strlen(leftSide);
        int rLen = strlen(rightSide);

        if (leftSide[lLen - 1] == '$' || rightSide[rLen - 1] == '$' || leftSide[0] == '"' || rightSide[0] == '"') {
          char leftStr[MAX_STR_LEN] = "";
          if (leftSide[lLen - 1] == '$') {
            strncpy(leftStr, getStringVariable(leftSide), MAX_STR_LEN);
          } else if (leftSide[0] == '"' && leftSide[lLen - 1] == '"') {
            strncpy(leftStr, leftSide + 1, lLen - 2);
            leftStr[lLen - 2] = '\0';
          }

          char rightStr[MAX_STR_LEN] = "";
          if (rightSide[rLen - 1] == '$') {
            strncpy(rightStr, getStringVariable(rightSide), MAX_STR_LEN);
          } else if (rightSide[0] == '"' && rightSide[rLen - 1] == '"') {
            strncpy(rightStr, rightSide + 1, rLen - 2);
            rightStr[rLen - 2] = '\0';
          }

          if (foundOp == EQUAL) conditionMet = (strcmp(leftStr, rightStr) == 0);
          else if (foundOp == NOT_EQUAL) conditionMet = (strcmp(leftStr, rightStr) != 0);
          else {
            kernelAPI.println("ERR: STRING ONLY SUPPORTS == AND !=");
            return false;
          }
        }
        else {
          int leftVal = evaluateExpression(leftSide);
          int rightVal = evaluateExpression(rightSide);
          switch (foundOp) {
            case EQUAL: conditionMet = (leftVal == rightVal); break;
            case NOT_EQUAL: conditionMet = (leftVal != rightVal); break;
            case GREATER: conditionMet = (leftVal > rightVal); break;
            case LESS: conditionMet = (leftVal < rightVal); break;
            case G_EQUAL: conditionMet = (leftVal >= rightVal); break;
            case L_EQUAL: conditionMet = (leftVal <= rightVal); break;
            default: break;
          }
        }

        if (conditionMet) {
          bool isPureNumericJump = true;
          for (int i = 0; trailingAction[i]; i++) {
            if (!isdigit((unsigned char)trailingAction[i])) { isPureNumericJump = false; break; }
          }

          if (isPureNumericJump && strlen(trailingAction) > 0) {
            int targetLine = atoi(trailingAction);
            for (int i = 0; i < programLineCount; i++) {
              if (programMemory[i].lineNumber == targetLine) { currentLineIdx = i; return true; }
            }
            memset(errBuf, 0, TERM_COLS);
            snprintf(errBuf, TERM_COLS, "ERR: LINE MISSING %d", targetLine);
            kernelAPI.println(errBuf);
            return false;
          }

          if (strncmp(trailingAction, "GOTO ", 5) == 0) {
            int targetLine = atoi(trailingAction + 5);
            for (int i = 0; i < programLineCount; i++) {
              if (programMemory[i].lineNumber == targetLine) { currentLineIdx = i; return true; }
            }
            memset(errBuf, 0, TERM_COLS);
            snprintf(errBuf, TERM_COLS, "ERR: LINE MISSING %d", targetLine);
            kernelAPI.println(errBuf);
            return false;
          }

          return runSingleLine(trailingAction, currentLineIdx);
        }
        return true;
      }
    }
    kernelAPI.println("SYNTAX ERROR: INVALID IF");
    return false;
  }

  // ==========================================
  // 8. HARDWARE CONTROLS (IOSET, HIGH, LOW)
  // ==========================================
  if (strncmp(line, "IOSET ", 6) == 0) {
    char* args = line + 6;
    char* commaIdx = strchr(args, ',');
    if (commaIdx != NULL) {
      *commaIdx = '\0';
      int pin = evaluateExpression(args);
      int mode = evaluateExpression(commaIdx + 1);

      kernelAPI.pinMode(pin, mode == 1 ? OUTPUT : INPUT);
      return true;
    }
    kernelAPI.println("ERR: INVALID IOSET ARGS");
    return false;
  }

  if (strncmp(line, "HIGH ", 5) == 0) {
    char* arg = line + 5;
    trimCString(arg);
    int pin = evaluateExpression(arg);

    kernelAPI.digitalWrite(pin, HIGH);
    return true;
  }

  if (strncmp(line, "LOW ", 4) == 0) {
    char* arg = line + 4;
    trimCString(arg);
    int pin = evaluateExpression(arg);

    kernelAPI.digitalWrite(pin, LOW);
    return true;
  }

  // ==========================================
  // 9. WI-FI MANAGEMENT ACTIONS
  // ==========================================
  if (strncmp(line, "WIFIUP ", 7) == 0) {
    char* args = line + 7;
    char* commaIdx = strchr(args, ',');
    if (commaIdx != NULL) {
      *commaIdx = '\0';
      char ssid[16];
      char pass[16];
      strncpy(ssid, args, 16); ssid[16-1] = '\0';
      strncpy(pass, commaIdx + 1, 16); pass[16-1] = '\0';
      trimCString(ssid); trimCString(pass);

      int sLen = strlen(ssid);
      if (sLen >= 2 && ssid[0] == '"' && ssid[sLen - 1] == '"') { ssid[sLen - 1] = '\0'; memmove(ssid, ssid + 1, sLen - 1); }
      int pLen = strlen(pass);
      if (pLen >= 2 && pass[0] == '"' && pass[pLen - 1] == '"') { pass[pLen - 1] = '\0'; memmove(pass, pass + 1, pLen - 1); }

      kernelAPI.println("PROVISIONING INTERNAL NETWORK CARD...");

      if (kernelAPI.wifiUp(ssid, pass) == 0) {
        IPAddress localIP = WiFi.localIP();
        char ipBuf[32];
        snprintf(ipBuf, 32, "IP: %d.%d.%d.%d", localIP[0], localIP[1], localIP[2], localIP[3]);
        kernelAPI.println(ipBuf);
      } else {
        kernelAPI.println("ERR: CONNECTION TIMEOUT OR BAD CREDENTIALS");
      }
      return true;
    }
    kernelAPI.println("ERR: INVALID WIFIUP ARGS (SSID,PASS)");
    return false;
  }

  if (strcmp(line, "WIFIDOWN") == 0) {
    kernelAPI.println("SHUTTING DOWN INTERNAL RADIO...");
    kernelAPI.wifiDown();
    kernelAPI.println("RADIO CORES OFFLINE.");
    return true;
  }

  // ==========================================
  // 10. FOR LOOP INITIALIZATION
  // ==========================================
  if (strncmp(line, "FOR ", 4) == 0) {
    char* args = line + 4;
    trimCString(args);

    char* eqIdx = strchr(args, '=');
    char* toIdx = strstr(args, " TO ");

    if (eqIdx != NULL && toIdx != NULL) {
      *eqIdx = '\0';
      *toIdx = '\0';
      char* varStr = args;
      char* startStr = eqIdx + 1;
      char* endStr = toIdx + 4;
      trimCString(varStr); trimCString(startStr); trimCString(endStr);

      int stepValue = 1;
      char* stepIdx = strstr(endStr, " STEP ");
      if (stepIdx != NULL) {
        *stepIdx = '\0';
        stepValue = evaluateExpression(stepIdx + 6);
        trimCString(endStr);
      }

      if (strlen(varStr) == 1 && isAlpha((unsigned char)varStr[0])) {
        char loopVar = varStr[0];
        int startVal = evaluateExpression(startStr);
        int targetVal = evaluateExpression(endStr);

        setVariable(varStr, startVal);

        if (forStackPointer >= MAX_FOR_NEST) {
          kernelAPI.println("ERR: FOR LOOP NEST OVERFLOW");
          return false;
        }

        forStack[forStackPointer].varName = loopVar;
        forStack[forStackPointer].targetValue = targetVal;
        forStack[forStackPointer].stepValue = stepValue;
        forStack[forStackPointer].lineMemoryIdx = currentLineIdx + 1;
        forStackPointer++;
        return true;
      }
    }
    kernelAPI.println("SYNTAX ERROR: INVALID FOR LOOP");
    return false;
  }
	
  // ==========================================
  // 11. NEXT LOOP EVALUATION
  // ==========================================
  if (strncmp(line, "NEXT", 4) == 0) {
    char varStr[MAX_VAR_NAME_LEN];
    strncpy(varStr, line + 4, MAX_VAR_NAME_LEN);
    varStr[MAX_VAR_NAME_LEN-1] = '\0';
    trimCString(varStr);
    if (forStackPointer <= 0) {
      kernelAPI.println("ERR: NEXT WITHOUT FOR");
      return false;
    }
    int activeIdx = forStackPointer - 1;
    if (strlen(varStr) == 1 && varStr[0] != forStack[activeIdx].varName) {
      kernelAPI.println("ERR: NEXT VARIABLE MISMATCH");
      return false;
    }
    char loopVar = forStack[activeIdx].varName;
    char varKey[2] = { loopVar, '\0' };
    int currentVal = getVariable(varKey);
    currentVal += forStack[activeIdx].stepValue;
    setVariable(varKey, currentVal);
    bool loopFinished = false;
    if (forStack[activeIdx].stepValue >= 0) {
      if (currentVal > forStack[activeIdx].targetValue) loopFinished = true;
    } else {
      if (currentVal < forStack[activeIdx].targetValue) loopFinished = true;
    }
    if (!loopFinished) {
      currentLineIdx = forStack[activeIdx].lineMemoryIdx;
    } else {
      forStackPointer--;
    }
    return true;
  }

  // ==========================================
  // 12. COMMENTS FILTER
  // ==========================================
  if (strncmp(line, "REM", 3) == 0) {
    return true;
  }

  // ==========================================
  // 13. VARIABLE ASSIGNMENT PIPELINE
  // ==========================================
  char* workLine = line;
  if (strncmp(workLine, "LET ", 4) == 0) {
    workLine += 4;
    trimCString(workLine);
  }

  char* eqIdx = strchr(workLine, '=');
  if (eqIdx != NULL) {
    *eqIdx = '\0';
    char* varName = workLine;
    char* rhs = eqIdx + 1;
    trimCString(varName); trimCString(rhs);
    int vNameLen = strlen(varName);

    if (vNameLen > 0 && isAlpha((unsigned char)varName[0])) {
      if (varName[vNameLen - 1] == '$') {
        int rLen = strlen(rhs);
        if (strncmp(rhs, "STR$(", 5) == 0 && rhs[rLen - 1] == ')') {
          rhs[rLen - 1] = '\0';
          char* innerExpr = rhs + 5;
          trimCString(innerExpr);
          int numericValue = evaluateExpression(innerExpr);
          char castBuffer[MAX_VAR_NAME_LEN];
          snprintf(castBuffer, MAX_VAR_NAME_LEN, "%d", numericValue);
          setStringVariable(varName, castBuffer);
          return true;
        }

        char* firstQuote = strchr(rhs, '"');
        char* lastQuote = strrchr(rhs, '"');

        if (firstQuote != NULL && lastQuote != NULL && firstQuote != lastQuote) {
          *lastQuote = '\0';
          char* strVal = firstQuote + 1;
          setStringVariable(varName, strVal);
          return true;
        }
        kernelAPI.println("ERR: STRING LITERAL OR STR$ EXPECTED");
        return false;
      }

      setVariable(varName, evaluateExpression(rhs));
      return true;
    }
  }
  kernelAPI.println("SYNTAX ERROR");
  return false;
}

#if defined(ENABLE_OLLAMA)
void writeEscapedToStream(WiFiClient* stream, const char* src) {
  if (!src) return;
  while (*src) {
    if (*src == '\\') stream->print(F("\\\\"));
    else if (*src == '"') stream->print(F("\\\""));
    else if (*src == '\n') stream->print(F("\\n"));
    else if (*src == '\r') stream->print(F("\\r"));
    else if (*src == '\t') stream->print(F("\\t"));
    else stream->print(*src);
    src++;
  }
}

void appendToBuffer(char* dest, const char* src, size_t destMaxSize) {
    size_t curLen = strlen(dest);
    size_t srcLen = strlen(src);
    if (curLen + srcLen < destMaxSize) {
        strcpy(dest + curLen, src);
    }
}

void slideWindowAppend(char* dest, const char* src, size_t maxWindowSize) {
    size_t srcLen = strlen(src);
    size_t destLen = strlen(dest);
    if (destLen + srcLen < maxWindowSize) {
        strcpy(dest + destLen, src);
    } else {
        size_t totalLen = destLen + srcLen;
        size_t chopAmt = totalLen - (maxWindowSize - 1);
        if (chopAmt < destLen) {
            memmove(dest, dest + chopAmt, destLen - chopAmt + 1);
            strcpy(dest + strlen(dest), src);
        } else {
            strncpy(dest, src + (srcLen - (maxWindowSize - 1)), maxWindowSize - 1);
            dest[maxWindowSize - 1] = '\0';
        }
    }
}

void decodeEscapes(char *str) {
    char *src = str;
    char *dst = str;

    while (*src) {
        if (strncmp(src, "\\003c", 5) == 0) {
            *dst++ = '<';
            src += 5;
        }
        else if (strncmp(src, "\\003e", 5) == 0) {
            *dst++ = '>';
            src += 5;
        }
        else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

static bool isBlockC = false;

static char uniBuf[8] = "";

int processIncomingToken(const char* token, bool &isRecordingCode, char* textAccumulator, size_t textAccumMaxSize, char* markdownBuffer, size_t mdMaxSize, bool &insideThinkBlock, char* fullAssistantResponse, size_t farMaxSize, int streamToConsole, char* outBuf, int outBufSize) {
    const char* cleanToken = token;
    int executeTextAccumulator = 0;

    // ================================
    // UNICODE ESCAPE TRANSLATION LAYER
    // ================================
    static char uniBuf[16] = "";

    if (uniBuf[0] != '\0' || strcmp(token, "\\u") == 0) {

        if (strcmp(token, "\\u") == 0) {
            strcpy(uniBuf, "\\u");
        } else {
            if (strlen(uniBuf) + strlen(token) < sizeof(uniBuf) - 1) {
                strcat(uniBuf, token);
            }
        }

        if (strlen(uniBuf) >= 6) {
            if (strcasecmp(uniBuf, "\\u003c") == 0) {
                cleanToken = "<";
            } else if (strcasecmp(uniBuf, "\\u003e") == 0) {
                cleanToken = ">";
            } else {
                cleanToken = uniBuf;
            }
            uniBuf[0] = '\0';
        } else {
            size_t currentLen = strlen(uniBuf);
            if ((currentLen == 3 && uniBuf[2] != '0') ||
                (currentLen == 4 && uniBuf[3] != '0') ||
                (currentLen == 5 && uniBuf[4] != '3')) {

                cleanToken = uniBuf;
                uniBuf[0] = '\0';
            } else {
                cleanToken = "";
            }
        }
    } else {
        if (strcmp(token, "\\n") == 0) cleanToken = "\n";
        else if (strcmp(token, "\\t") == 0) cleanToken = "\t";
        else if (strcmp(token, "\\\"") == 0) cleanToken = "\"";
        else if (strcmp(token, "\\\\") == 0) cleanToken = "\\";
    }

    // ===================
    // THINKING TAG FILTER
    // ===================
    if (strstr(cleanToken, "<think>") != NULL) {
        insideThinkBlock = true;
        if (showThinkingLogs && streamToConsole == 1) terminalPrint("\n[THINKING: ");
        return executeTextAccumulator;
    }
    if (strstr(cleanToken, "</think>") != NULL) {
        insideThinkBlock = false;
        if (showThinkingLogs && streamToConsole == 1) terminalPrintln("]\n");
        return executeTextAccumulator;
    }
    if (insideThinkBlock) {
        if (showThinkingLogs && streamToConsole == 1) {
            if (strcmp(token, "\\n") == 0) terminalPrint(" ");
            else if (strcmp(token, "\\t") != 0) terminalPrint(cleanToken);
        }
        return executeTextAccumulator;
    }

    appendToBuffer(fullAssistantResponse, cleanToken, farMaxSize);

    // ===================
    // MARKDOWN EXTRACTION
    // ===================
    if (true) {
        slideWindowAppend(markdownBuffer, cleanToken, mdMaxSize);

        if (!isRecordingCode) {
            if (strstr(markdownBuffer, "```basic") != NULL || strstr(markdownBuffer, "```BASIC") != NULL) {
                isRecordingCode = true;
                isBlockC = false;
                clearProgram();
                textAccumulator[0] = '\0';
                markdownBuffer[0] = '\0';
            }
            else if (strstr(markdownBuffer, "```c") != NULL || strstr(markdownBuffer, "```C") != NULL) {
                isRecordingCode = true;
                isBlockC = true;
                textAccumulator[0] = '\0';
                markdownBuffer[0] = '\0';
            }
        } else {
            if (strstr(markdownBuffer, "```") != NULL) {
                isRecordingCode = false;

                char* trimIdx = strstr(textAccumulator, "```");
                if (trimIdx != NULL) *trimIdx = '\0';

                if (isBlockC) {
#if defined(ENABLE_PICOC)
                    // ===============================
                    // ROUTE TO PICOC EXECUTION ENGINE
                    // ===============================
                    trimIdx = strstr(textAccumulator, "``");
                    if (trimIdx != NULL) *trimIdx = '\0';
                    trimIdx = strstr(textAccumulator, "`");
                    if (trimIdx != NULL) *trimIdx = '\0';
                    memset(outBuf, 0, outBufSize);
		    verifyCBuffer(textAccumulator, outBuf, outBufSize);
		    if (strlen(outBuf) > 0)
		        executeTextAccumulator = -1;
		    else
		        executeTextAccumulator = 1;
#endif
                } else {
                    // ==========================
                    // EXISTING BASIC PARSER LOOP
                    // ==========================
                    char* startPos = textAccumulator;
                    while (startPos != NULL && *startPos != '\0') {
                        char* nextNewline = strchr(startPos, '\n');
                        if (nextNewline != NULL) *nextNewline = '\0';

                        char codeLine[MAX_LINE_LEN];
                        strncpy(codeLine, startPos, MAX_LINE_LEN);
                        codeLine[MAX_LINE_LEN - 1] = '\0';
                        trimCString(codeLine);

                        if (strlen(codeLine) > 0) {
                            char* spaceIdx = strchr(codeLine, ' ');
                            if (spaceIdx != NULL) {
                                *spaceIdx = '\0';
                                bool isNum = true;
                                for (int i = 0; codeLine[i]; i++) {
                                    if (!isdigit((unsigned char)codeLine[i])) { isNum = false; break; }
                                }
                                if (isNum) {
                                    storeLine(atoi(codeLine), spaceIdx + 1);
                                }
                            }
                        }
                        if (nextNewline != NULL) startPos = nextNewline + 1;
                        else startPos = NULL;
                    }
                }
            } else {
                appendToBuffer(textAccumulator, cleanToken, textAccumMaxSize);
            }
        }
    }

    // ===========================
    // CONSOLE TEXT DRAWING ENGINE
    // ===========================
    if (streamToConsole == 1) {
        if (strcmp(token, "\\n") == 0)      terminalPrintln("");
        else if (strcmp(token, "\\t") == 0) terminalPrint("    ");
        else                     terminalPrint(cleanToken);
    } else {
	if (strlen(outBuf) + strlen(cleanToken) < outBufSize - 1)
	    strcat(outBuf, cleanToken);
    }
    return executeTextAccumulator;
}
#endif

bool isPinProtected(int pin) {
    if (pin < 0 || pin > 49) return false;
    return (pin == RND_SEED_PIN || pin == HARD_BREAK_PIN ||
            pin == AUDIO_EN_PIN || pin == AUDIO_DATA_PIN ||
            pin == SYS_SD_CS    || pin == SYS_SD_CLK     || pin == SYS_SD_CMD || pin == SYS_SD_D0 ||
            pin == TOUCH_CS     || pin == TOUCH_INT      || pin == TOUCH_SDA  || pin == TOUCH_SCL ||
            pin == TFT_BL       || pin == TFT_CS         || pin == TFT_SCK    || pin == TFT_DC    ||
            pin == TFT_MOSI     || pin == TFT_MISO       || pin == TFT_D0     || pin == TFT_D1    ||
            pin == TFT_D2       || pin == TFT_D3);
}

void host_sysDebugDump(const char* label, const void* memoryAddress, unsigned int byteCount, uint32_t virtualAddr) {
#if defined(SERIAL_DEBUG)
    const uint8_t* buffer = (const uint8_t*)memoryAddress;

    uint8_t misalignment = ((uint32_t)memoryAddress) & 3;
    if (misalignment != 0) {
        Serial.printf("\n\r⚠️  [HAL DETECTED MISALIGNMENT] '%s' at 0x%08X is offset by %d bytes!\n\r",
                      label, (uint32_t)memoryAddress, misalignment);
    } else {
        Serial.printf("\n\r✅ [HAL ALIGNMENT OK] '%s' sits at 4-byte boundary: 0x%08X\n\r",
                      label, (uint32_t)memoryAddress);
    }

    Serial.printf("=== [MICRO-GDB SWEEP: %s (%d Bytes)] ===\n\r", label, byteCount);
    Serial.printf("Virtual    | Hexadecimal Byte Matrix                  | Readable ASCII\n\r");
    Serial.printf("-----------+------------------------------------------+----------------");

    for (size_t i = 0; i < byteCount; i += 16) {
        Serial.printf("\n\r0x%08X | ", virtualAddr + i);

        for (size_t j = 0; j < 16; j++) {
            if (i + j < byteCount) {
                Serial.printf("%02X ", buffer[i + j]);
            } else {
                Serial.printf("   ");
            }
        }
        Serial.printf("| ");

        for (size_t j = 0; j < 16; j++) {
            if (i + j < byteCount) {
                uint8_t ch = buffer[i + j];
                if (ch >= 32 && ch <= 126) {
                    Serial.write(ch);
                } else {
                    Serial.write('.');
                }
            }
        }
    }
    Serial.printf("\n\r========================================================================\n\r");
    Serial.flush();
#endif
}

void getCell3x3Topology(const uint8_t* buffer, int cellX, int cellY, int cellW, int cellH, int stride, int targetColor, uint8_t out3x3[3][3]) {
    int subW = cellW / 3;
    int subH = cellH / 3;
    if (subW < 1) subW = 1;
    if (subH < 1) subH = 1;

    for (int subRow = 0; subRow < 3; subRow++) {
        for (int subCol = 0; subCol < 3; subCol++) {
            int startX = cellX + (subCol * subW);
            int startY = cellY + (subRow * subH);

            int wallCount = 0;
            int totalPixels = subW * subH;

            for (int y = startY; y < startY + subH; y++) {
                for (int x = startX; x < startX + subW; x++) {
                    uint32_t idx = (y * stride) + x;
                    uint8_t colorIdx = (idx % 2 == 0) ? (buffer[idx / 2] >> 4) & 0x0F : buffer[idx / 2] & 0x0F;
                    if (colorIdx == targetColor) wallCount++;
                }
            }
            out3x3[subRow][subCol] = ((wallCount * 100) / totalPixels > 20) ? 1 : 0;
        }
    }
}

void api_setup() {
  kernelAPI.print   = [] (const char* t) {
    if (t) terminalPrint(t);
  };

  kernelAPI.println = [] (const char* t) {
    if (t) terminalPrintln(t);
  };

  kernelAPI.clear   = [] () {
    for(int i=0;i<TOTAL_ROWS;i++) memset(terminalBuffer[i], 0, TERM_COLS + 1);
    for(int i=0;i<TOTAL_ROWS;i++) memset(colorBuffer[i], 0, TERM_COLS);
    activeRowIndex=0;
    scrollOffset = 0;
    cursorX = 0;
    cursorY = 0;
    if (MATRIX_ACTIVE) {
      bgCanvas.fillRect(0,0,TFT_WIDTH_DRAW,TFT_HEIGHT_DRAW,currentActiveBgPaletteId);
      bgCanvas.pushSprite(0, 0);
    } else {
      tft.fillRect(0,0,TFT_WIDTH_DRAW,TFT_HEIGHT_DRAW,getPaletteColor(currentActiveBgPaletteId));
    }
    redrawTerminal();
  };

  kernelAPI.beep    = [] (int f, int d) {
     playBeep(f, d);
  };

  kernelAPI.delay   = [] (int ms) {
    delay((uint32_t)ms);
  };

  kernelAPI.inkey   = [] () -> int {
    char foundKey = getKeyPress(false);
#if defined(BOARD_JC3248)
     canvas_bridge->flush();
#endif
    return (int)foundKey;
  };

  kernelAPI.setTextColor = [] (int colorId) {
    currentActivePaletteId = colorId;
  };

  kernelAPI.setBgColor = [] (int colorId) {
    currentActiveBgPaletteId = colorId;
  };

  kernelAPI.getTextColor = [] () -> int {
    return currentActivePaletteId;
  };

  kernelAPI.getBgColor = [] () -> int {
    return currentActiveBgPaletteId;
  };

  kernelAPI.getKeyboardShift = [] () -> int {
    if (shiftPressed)
      return 1;
    else
      return 0;
  };

  kernelAPI.setKeyboardShift = [] (int state) {
    if (state < 1)
      shiftPressed = false;
    else
      shiftPressed = true;
    drawKeyboard();
  };

  kernelAPI.plot = [] (int x, int y, int colorId) {
    if (x >= 0 && x < TFT_WIDTH_DRAW && y >= 0 && y < TFT_HEIGHT_DRAW) {
      if (MATRIX_ACTIVE) {
        bgCanvas.drawPixel(x, y, colorId);
      } else {
        tft.drawPixel(x, y, getPaletteColor(colorId));
      }
    }
  };

  kernelAPI.drawLine = [] (int x1, int y1, int x2, int y2, int colorId) {
    if (x1 >= 0 && x1 < TFT_WIDTH_DRAW && y1 >= 0 && y1 < TFT_HEIGHT_DRAW && x2 >= 0 && x2 < TFT_WIDTH_DRAW && y2 >= 0 && y2 < TFT_HEIGHT_DRAW) {
      if (MATRIX_ACTIVE) {
        bgCanvas.drawLine(x1, y1, x2, y2, colorId);
      } else {
        tft.drawLine(x1, y1, x2, y2, getPaletteColor(colorId));
      }
    }
  };

  kernelAPI.drawRect = [] (int x, int y, int w, int h, int colorId) {
     if (MATRIX_ACTIVE) {
      bgCanvas.drawRect(x, y, w, h, colorId);
    } else {
      tft.drawRect(x, y, w, h, getPaletteColor(colorId));
    }
  };

  kernelAPI.fillRect = [] (int x, int y, int w, int h, int colorId) {
     if (MATRIX_ACTIVE) {
      bgCanvas.fillRect(x, y, w, h, colorId);
    } else {
      tft.fillRect(x, y, w, h, getPaletteColor(colorId));
    }
  };

  kernelAPI.drawCircle = [] (int x, int y, int r, int colorId) {
    if (MATRIX_ACTIVE) {
      bgCanvas.drawCircle(x, y, r, colorId);
    } else {
      tft.drawCircle(x, y, r, getPaletteColor(colorId));
    }
  };

  kernelAPI.fillCircle = [] (int x, int y, int r, int colorId) {
    if (MATRIX_ACTIVE) {
      bgCanvas.fillCircle(x, y, r, colorId);
    } else {
      tft.fillCircle(x, y, r, getPaletteColor(colorId));
    }
  };

  kernelAPI.peek = [] (int address) -> int {
    if (address >= 0 && address < SYSTEM_RAM_SIZE) return systemRAM[address];
    return 0;
  };

  kernelAPI.poke = [] (int address, int value) {
    if (address >= 0 && address < SYSTEM_RAM_SIZE) {
      systemRAM[address] = value;
    }
  };

  kernelAPI.getRamSize = [] () -> int {
    return SYSTEM_RAM_SIZE;
  };

  kernelAPI.pinMode = [] (int pin, int mode) {
    if (!isPinProtected(pin)) {
      pinMode(pin, mode);
    }
  };

  kernelAPI.digitalWrite = [] (int pin, int val) {
    if (!isPinProtected(pin)) {
      digitalWrite(pin, val);
    }
  };

  kernelAPI.digitalRead = [] (int pin) -> int {
    return digitalRead(pin);
  };

  kernelAPI.inputStr = [] (const char* prompt, char* destBuffer, int maxLen) {
    if (!destBuffer || maxLen <= 0) return;
    strncpy(previousPrompt, currentPrompt, PROMPT_SIZE);
    if (prompt) {
      memset(currentPrompt, 0, PROMPT_SIZE);
      strncpy(currentPrompt, prompt, PROMPT_SIZE);
    } else {
      memset(currentPrompt, 0, PROMPT_SIZE);
    }

    if (currentPrompt && strlen(currentPrompt) > 0) {
      terminalPrint(currentPrompt);
      terminalPrint(cursor);
    } else {
      terminalPrint(cursor);
    }

    bool readingInput = true;
    memset(inputBuffer, 0, INPUT_BUF_SIZE);

    while (readingInput) {
      char pressedKey = getKeyPress(true);
      if (pressedKey > 0) {
        handleKeyPress(pressedKey);
        if (pressedKey == '\n') {
          uint32_t bytesToCopy = strlen(inputBuffer);

          if (bytesToCopy >= maxLen) bytesToCopy = maxLen - 1;

          memcpy(destBuffer, inputBuffer, bytesToCopy);
          destBuffer[bytesToCopy] = '\0';
          memset(inputBuffer, 0, INPUT_BUF_SIZE);

          readingInput = false;
        }
      }
      delay(10);
    }

    trimCString(destBuffer);

    strncpy(currentPrompt, previousPrompt, PROMPT_SIZE);
  };

  kernelAPI.wifiUp = [] (const char* ssid, const char* pass) -> int {
    char localSSID[16] = {0};
    char localPASS[16] = {0};
    bool useFallback = false;

    if (!ssid || !pass || strcmp(ssid, "CFG") == 0 || strcmp(pass, "CFG") == 0 || strlen(ssid) == 0) {
      useFallback = true;
    }

    if (useFallback) {
      File wifiFile = SD.open("/WIFI.CFG", FILE_READ);
      if (wifiFile) {
        int len = wifiFile.readBytesUntil('\n', localSSID, sizeof(localSSID) - 1);
        localSSID[len] = '\0';

        len = wifiFile.readBytesUntil('\n', localPASS, sizeof(localPASS) - 1);
        localPASS[len] = '\0';

        wifiFile.close();
      } else {
        return -1;
      }
    } else {
      strncpy(localSSID, ssid, sizeof(localSSID) - 1);
      localSSID[sizeof(localSSID) - 1] = '\0';

      strncpy(localPASS, pass, sizeof(localPASS) - 1);
      localPASS[sizeof(localPASS) - 1] = '\0';
    }

    trimCString(localSSID);
    trimCString(localPASS);

    if (strlen(localSSID) == 0) return -1;

    WiFi.mode(WIFI_STA);
    WiFi.begin(localSSID, localPASS);

    int timeout = 0;
    while (WiFi.status() != WL_CONNECTED && timeout < 20) {
      delay(500);
      timeout++;
    }

    if (WiFi.status() == WL_CONNECTED) {
      return 0;
    } else {
      WiFi.disconnect(true);
      WiFi.mode(WIFI_OFF);
      return -1;
    }
  };

  kernelAPI.wifiDown = [] () {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  };


  kernelAPI.ollamaStream = [] (const char* p, const char* s, const char* m, const char* sysPrompt, char* outBuf, int outBufSize, int streamToConsole) -> int {
#if defined(ENABLE_OLLAMA)
    if (WiFi.status() != WL_CONNECTED || !p || strlen(p) == 0 || !m) return -1;

    char localS[32] = {0};
    char localM[32] = {0};
    bool useFallback = false;

    if (!s || !m || strcmp(s, "CFG") == 0 || strcmp(m, "CFG") == 0 || strlen(m) == 0 || strlen(s) == 0) {
      useFallback = true;
    }

    if (useFallback) {
      if (cachedModel[0] == '\0' or cachedServer[0] == '\0') {
        File cfgFile = SD.open("/OLLAMA.CFG", FILE_READ);
        if (cfgFile) {
          int len = cfgFile.readBytesUntil('\n', localS, sizeof(localS) - 1);
          localS[len] = '\0';

          len = cfgFile.readBytesUntil('\n', localM, sizeof(localM) - 1);
          localM[len] = '\0';

          cfgFile.close();
          strncpy(cachedServer, localS, sizeof(cachedServer) - 1);
          cachedServer[sizeof(cachedServer) - 1] = '\0';

          strncpy(cachedModel, localM, sizeof(cachedModel) - 1);
          cachedModel[sizeof(cachedModel) - 1] = '\0';

        } else {
          return -1;
        }
      } else {
        strncpy(localS, cachedServer, sizeof(localS) - 1);
        localS[sizeof(localS) - 1] = '\0';

        strncpy(localM, cachedModel, sizeof(localM) - 1);
        localM[sizeof(localM) - 1] = '\0';
      }
    } else {
      strncpy(localS, s, sizeof(localS) - 1);
      localS[sizeof(localS) - 1] = '\0';

      strncpy(localM, m, sizeof(localM) - 1);
      localM[sizeof(localM) - 1] = '\0';
    }

    trimCString(localS);
    trimCString(localM);

    memset((char*)outBuf, 0, outBufSize);
    String inputStr = String(p);
    String thinking = "false";

    inputStr.trim();
    inputStr.toUpperCase();

    if (inputStr == "") {
      terminalPrintln("");
      return 0;
    }
    if (inputStr == "RESET" || inputStr == "FORGET" || inputStr == "NEW") {
      clearConversationContext();
      terminalPrintln("System: Memory cleared. Fresh session started.");
      return 0;
    }
    if (inputStr == "THINK") {
      showThinkingLogs = true;
      terminalPrintln("System: Thinking logs enabled (VISIBLE).");
      return 0;
    }
    if (inputStr == "NOTHINK") {
      showThinkingLogs = false;
      terminalPrintln("System: Thinking logs disabled (HIDDEN).");
      return 0;
    }
    if (showThinkingLogs) {
      thinking = "true";
    }

    activeContext = chatContext;

    if (strlen(activeContext) == 0) {
      snprintf(activeContext, CONTEXT_BUF_SIZE, "User: %s\nAssistant: ", p);
    } else {
      char newTurn[512];
      snprintf(newTurn, 512, "\nUser: %s\nAssistant: ", p);
      while ((strlen(activeContext) + strlen(newTurn)) >= CONTEXT_BUF_SIZE) {
        char* nextTurn = strstr(activeContext + 6, "User:");
        if (nextTurn) {
          memmove(activeContext, nextTurn, strlen(nextTurn) + 1);
        } else {
          activeContext[0] = '\0';
          break;
        }
      }
      strcat(activeContext, newTurn);
    }


    HTTPClient http;
    http.begin("http://" + String(localS) + "/api/generate");
    http.setTimeout((uint16_t)30000);
    http.addHeader("Content-Type", "application/json");

    String jsonPrompt = String(activeContext);
    jsonPrompt.replace("\\", "\\\\");
    jsonPrompt.replace("\"", "\\\"");
    jsonPrompt.replace("\n", "\\n");

    String systemInstructions = (sysPrompt && strlen(sysPrompt) > 0) ? String(sysPrompt) : "You are a witty multidisciplinary assistant.";

    systemInstructions.replace("\\", "\\\\");
    systemInstructions.replace("\"", "\\\"");
    systemInstructions.replace("\n", "\\n");

    String payload = "{"
          "\"model\":\"" + String(localM) + "\","
          "\"prompt\":\"" + jsonPrompt + "\","
          "\"system\":\"" + systemInstructions + "\","
          "\"stream\":true,"
	  "\"think\":" + thinking + ","
          "\"options\":{"
            "\"temperature\":0.1,"
            "\"stop\":[\"User:\",\"\\nUser:\"]"
          "}"
        "}";

    int code = http.POST(payload);

#if defined(SERIAL_DEBUG)
    jsonPrompt.replace("\\n", "\n\r");
    Serial.println(jsonPrompt);
#endif

    if (code == HTTP_CODE_OK) {
      WiFiClient* stream = http.getStreamPtr();

      bool isRecordingCode = false;

      #define WORK_ACC_SIZE 1536
      #define WORK_MD_SIZE 64
      #define WORK_FAR_SIZE 1024
      char* textAccumulator = (char*)malloc(WORK_ACC_SIZE);
      char markdownBuffer[WORK_MD_SIZE] = "";
      char* fullAssistantResponse = (char*)malloc(WORK_FAR_SIZE);
      if (textAccumulator) textAccumulator[0] = '\0';
      if (fullAssistantResponse) fullAssistantResponse[0] = '\0';

      bool insideThinkBlock = false;
      String responseWindow = "";
      bool insideResponseValue = false;
      bool escapeActive = false;

      int execAccumulator = 0;

      while (http.connected() && (stream->available() || insideResponseValue)) {
        if (!stream->available()) {
          delay(1);
          continue;
        }

        char c = stream->read();

        if (!insideResponseValue) {
          responseWindow += c;
          if (responseWindow.length() > 14) {
            responseWindow = responseWindow.substring(responseWindow.length() - 14);
          }

          if (responseWindow.endsWith("\"response\":\"")) {
            insideResponseValue = true;
            escapeActive = false;
            responseWindow = "";
          }
          else if (responseWindow.endsWith("\"thinking\":\"")) {
            if (showThinkingLogs) {
              insideResponseValue = true;
              escapeActive = false;
            }
            responseWindow = "";
          }
          continue;
        }

        if (insideResponseValue) {
          if (escapeActive) {
            String token = "\\" + String(c);
            escapeActive = false;
            if (textAccumulator && fullAssistantResponse) {
              int tempExecAccumulator = processIncomingToken(token.c_str(), isRecordingCode, textAccumulator,
			               WORK_ACC_SIZE, markdownBuffer, WORK_MD_SIZE, insideThinkBlock,
				       fullAssistantResponse, WORK_FAR_SIZE, streamToConsole, outBuf, outBufSize);
	      if (execAccumulator == 0 and tempExecAccumulator != 0) execAccumulator = tempExecAccumulator;
            }
          }
          else if (c == '\\') {
            escapeActive = true;
          }
          else if (c == '"') {
            insideResponseValue = false;
          }
          else {
            String token = String(c);
            if (textAccumulator && fullAssistantResponse) {
              int tempExecAccumulator = processIncomingToken(token.c_str(), isRecordingCode, textAccumulator, WORK_ACC_SIZE,
			               markdownBuffer, WORK_MD_SIZE, insideThinkBlock, fullAssistantResponse,
				       WORK_FAR_SIZE, streamToConsole, outBuf, outBufSize);
	      if (execAccumulator == 0 and tempExecAccumulator != 0) execAccumulator = tempExecAccumulator;
            }
          }
        }
        delay(1);
      }

      if (fullAssistantResponse && strlen(fullAssistantResponse) > 0) {
        String farStr = String(fullAssistantResponse);
        if (farStr.endsWith("User:")) {
          farStr = farStr.substring(0, farStr.length() - 5);
        }

        while ((strlen(activeContext) + farStr.length()) >= CONTEXT_BUF_SIZE) {
          char* nextTurn = strstr(activeContext + 6, "User:");
          if (nextTurn) {
            memmove(activeContext, nextTurn, strlen(nextTurn) + 1);
          } else {
            activeContext[0] = '\0';
            break;
          }
        }
        strcat(activeContext, farStr.c_str());
      }
      http.end();

#if defined(ENABLE_PICOC)
          if (execAccumulator < 0) {
            currentActivePaletteId = 2;
	    terminalPrintln("");
	    terminalPrintln(outBuf);
            currentActivePaletteId = 6;
	  } else if (execAccumulator > 0) {
	    executeCBuffer(textAccumulator);
	  }
#endif

      if (textAccumulator) free(textAccumulator);
      if (fullAssistantResponse) free(fullAssistantResponse);
#if defined(SERIAL_DEBUG)
      Serial.print("Response: ");
      Serial.println(outBuf);
#endif
      return 0;
    }

    http.end();
#endif
    return -1;
  };

  kernelAPI.getTouch    = kernel_getTouchState;

  kernelAPI.termWidth   = TFT_WIDTH_DRAW;

  kernelAPI.termHeight  = TFT_HEIGHT_DRAW;

  kernelAPI.charWidth   = CHAR_WIDTH;

  kernelAPI.charHeight  = CHAR_HEIGHT;

  kernelAPI.drawJpeg    = [] (const char* filename, int x, int y) -> void {
#if defined(ENABLE_JPEG)
    loadJpegToScreen(filename, x, y);
#endif
  };

  kernelAPI.setFKeys = [] (const char* l1, const char* l2, const char* l3, const char* l4, const char* l5) {
    strlcpy(fKeyLabels[0], l1 ? l1 : "F1", F_KEY_LABEL_SIZE);
    strlcpy(fKeyLabels[1], l2 ? l2 : "F2", F_KEY_LABEL_SIZE);
    strlcpy(fKeyLabels[2], l3 ? l3 : "F3", F_KEY_LABEL_SIZE);
    strlcpy(fKeyLabels[3], l4 ? l4 : "F4", F_KEY_LABEL_SIZE);
    strlcpy(fKeyLabels[4], l5 ? l5 : "F5", F_KEY_LABEL_SIZE);

    fKeysOverlayActive = true;
    drawStatusBar();
  };

  kernelAPI.clearFKeys = [] () {
    fKeysOverlayActive = false;
    drawStatusBar();
  };

  kernelAPI.malloc = [] (unsigned int size) -> void* {
    return malloc(size);
  };

  kernelAPI.free   = [] (void* ptr) {
    if (ptr) free(ptr);
  };

  kernelAPI.createSprite = [](const char* filename, int spriteSize) -> uint32_t {
    if (!filename || filename[0] == '\0' || !sdAvailable() || spriteSize <= 0) return 0;

    char safePath[64];
    if (filename[0] != '/') {
      snprintf(safePath, sizeof(safePath), "/%s", filename);
    } else {
      strncpy(safePath, filename, sizeof(safePath) - 1);
      safePath[sizeof(safePath) - 1] = '\0';
    }

    if (!SD.exists(safePath)) return 0;

    File f = SD.open(safePath, FILE_READ);
    if (!f) return 0;

    size_t fileSize = f.size();
    size_t bytesPerFrame = (spriteSize * spriteSize) / 2;

    int framesFound = fileSize / bytesPerFrame;
    if (framesFound <= 0) { f.close(); return 0; }

    uint8_t* rawFrameBuffer = (uint8_t*)malloc(bytesPerFrame);
    if (!rawFrameBuffer) { f.close(); return 0; }

    size_t* calculatedSizes = (size_t*)malloc(sizeof(size_t) * framesFound);
    if (!calculatedSizes) { free(rawFrameBuffer); f.close(); return 0; }

    size_t totalCompressedBytesPool = 0;
    for (int i = 0; i < framesFound; i++) {
        f.read(rawFrameBuffer, bytesPerFrame);
        calculatedSizes[i] = getCompressedSize4BitRLE(rawFrameBuffer, spriteSize);
        totalCompressedBytesPool += calculatedSizes[i];
    }

    OSSprite_t* spr = (OSSprite_t*)malloc(sizeof(OSSprite_t));
    uint8_t** framePointerTable = (uint8_t**)malloc(sizeof(uint8_t*) * framesFound);
    size_t* finalSizesTable = (size_t*)malloc(sizeof(size_t) * framesFound);

    uint8_t* masterFrameDataPool = (uint8_t*)malloc(totalCompressedBytesPool);

    if (!spr || !framePointerTable || !finalSizesTable || !masterFrameDataPool) {
        if (spr) free(spr);
        if (framePointerTable) free(framePointerTable);
        if (finalSizesTable) free(finalSizesTable);
        if (masterFrameDataPool) free(masterFrameDataPool);
        free(calculatedSizes); free(rawFrameBuffer); f.close();
        return 0;
    }

    spr->isOnScreen = false;
    spr->spriteSize = spriteSize;
    spr->totalFrames = framesFound;
    spr->currentFrame = 0;
    spr->lastX = 0;
    spr->lastY = 0;
    spr->rawFrames = framePointerTable;
    spr->frameSizes = finalSizesTable;

    size_t currentPoolOffset = 0;
    for (int i = 0; i < framesFound; i++) {
        spr->frameSizes[i] = calculatedSizes[i];
        spr->rawFrames[i] = masterFrameDataPool + currentPoolOffset;
        currentPoolOffset += calculatedSizes[i];
    }
    free(calculatedSizes);

    f.seek(0);
    for (int i = 0; i < framesFound; i++) {
        f.read(rawFrameBuffer, bytesPerFrame);
        compress4BitRLE(rawFrameBuffer, spr->rawFrames[i], spr->spriteSize);
    }
    free(rawFrameBuffer);

    spr->backupSize = (spriteSize * spriteSize) / 2 / 2;
    spr->backupSprite = (uint8_t*)malloc(spr->backupSize);
    if (spr->backupSprite) memset(spr->backupSprite, 0, spr->backupSize);

    f.close();
    return (uint32_t)spr;
  };

  kernelAPI.drawSprite = [](uint32_t spriteHandle, int x, int y, int color, int frame) {
    OSSprite_t* spr = (OSSprite_t*)spriteHandle;
    if (!spr) return;

    if (spr->totalFrames <= 1) {
        spr->currentFrame = 0;
    } else if (frame > -1) {
        spr->currentFrame = frame % spr->totalFrames;
    }

    tempSprite.deleteSprite();
    tempSprite.setColorDepth(COLOR_DEPTH);
    tempSprite.createSprite(spr->spriteSize, spr->spriteSize);
    tempSprite.createPalette((uint16_t*)ramOSPalette);

    if (spr->isOnScreen) {
      if (MATRIX_ACTIVE) {
        if (color > -1) {
            decompressRLEToCanvas(&tempSprite, 0, 0, (uint8_t*)spr->rawFrames[spr->currentFrame], spr->frameSizes[spr->currentFrame], spr->spriteSize);

            uint8_t* in = (uint8_t*)tempSprite.frameBuffer(0);
            uint8_t* out = (uint8_t*)renderSprite.frameBuffer(0);
            int totalPackedBytes = (spr->spriteSize * spr->spriteSize) / 2;

            for (int c = 0; c < totalPackedBytes; c++) {
              uint8_t inByte = in[c];
              uint8_t highIn = (inByte >> 4) & 0x0F;
              uint8_t lowIn  = inByte & 0x0F;

              uint8_t highOut = (highIn != 15) ? (color & 0x0F) : 15;
              uint8_t lowOut  = (lowIn  != 15) ? (color & 0x0F) : 15;

              out[c] = (highOut << 4) | lowOut;
            }

            uint8_t* bgBackup = (uint8_t*)tempSprite.frameBuffer(0);
            decompressRLEToCanvas(&tempSprite, 0, 0, (uint8_t*)spr->backupSprite, spr->backupSize, spr->spriteSize);

            for (int c = 0; c < totalPackedBytes; c++) {
              uint8_t maskByte = out[c];
              uint8_t highMask = (maskByte >> 4) & 0x0F;
              uint8_t lowMask  = maskByte & 0x0F;

              uint8_t highBg = (bgBackup[c] >> 4) & 0x0F;
              uint8_t lowBg  = bgBackup[c] & 0x0F;

              if (highMask != 15) highBg = highMask;
              if (lowMask  != 15) lowBg  = lowMask;

              bgBackup[c] = (highBg << 4) | lowBg;
            }
        } else {
            decompressRLEToCanvas(&tempSprite, 0, 0, (uint8_t*)spr->backupSprite, spr->backupSize, spr->spriteSize);
        }
        tempSprite.pushSprite(spr->lastX, spr->lastY);
      }
      spr->isOnScreen = false;
    }

    if (x < 0 || x > (TFT_WIDTH_DRAW - spr->spriteSize) || y < 0 || y > (TFT_HEIGHT_DRAW - spr->spriteSize)) {
      return;
    }

    renderSprite.deleteSprite();
    renderSprite.setColorDepth(COLOR_DEPTH);
    renderSprite.createSprite(spr->spriteSize, spr->spriteSize);
    renderSprite.createPalette((uint16_t*)ramOSPalette);
    if (MATRIX_ACTIVE) {
      uint8_t* inb = (uint8_t*)bgCanvas.frameBuffer(0);
      uint8_t* out_backup = (uint8_t*)tempSprite.frameBuffer(0);
      uint8_t* out_render = (uint8_t*)renderSprite.frameBuffer(0);

      int bytesPerSpriteRow = spr->spriteSize / (8 / COLOR_DEPTH);
      int bytesPerCanvasRow = TFT_WIDTH_DRAW / (8 / COLOR_DEPTH);

      int alignedX = x & ~1;
      int startByteX = alignedX >> 1;

      for (int row = 0; row < spr->spriteSize; row++) {
        int targetY = y + row;
        if (targetY >= TFT_HEIGHT_DRAW) break;

        int canvasSourceOffset = (targetY * bytesPerCanvasRow) + startByteX;
        int spriteDestOffset = row * bytesPerSpriteRow;

        memcpy(out_backup + spriteDestOffset, inb + canvasSourceOffset, bytesPerSpriteRow);
        memcpy(out_render + spriteDestOffset, inb + canvasSourceOffset, bytesPerSpriteRow);
      }
    }

    size_t exactSize = getCompressedSize4BitRLE((uint8_t*)tempSprite.frameBuffer(0), spr->spriteSize);
    if (exactSize > 0 and spr->backupSize < exactSize) {
      if (spr->backupSprite != NULL) {
        spr->backupSprite = (uint8_t*)realloc((uint8_t*)spr->backupSprite, exactSize);
      } else {
        spr->backupSprite = (uint8_t*)malloc(exactSize);
      }
    }
    spr->backupSize = compress4BitRLE((uint8_t*)tempSprite.frameBuffer(0), (uint8_t*)spr->backupSprite, spr->spriteSize);

    uint8_t* compressedFrame = spr->rawFrames[spr->currentFrame];
    size_t compressedSize = spr->frameSizes[spr->currentFrame];

    decompressRLEToCanvas(&tempSprite, 0, 0, compressedFrame, compressedSize, spr->spriteSize);

    uint8_t* in = (uint8_t*)tempSprite.frameBuffer(0);
    uint8_t* out = (uint8_t*)renderSprite.frameBuffer(0);
    int totalPackedBytes = (spr->spriteSize * spr->spriteSize) / (8 / COLOR_DEPTH);

    for (int c = 0; c < totalPackedBytes; c++) {
      uint8_t inByte  = in[c];
      uint8_t outByte = out[c];

      uint8_t highIn = (inByte >> 4) & 0x0F;
      uint8_t lowIn  = inByte & 0x0F;

      uint8_t highOut = (outByte >> 4) & 0x0F;
      uint8_t lowOut  = outByte & 0x0F;

      if (highIn != 15) highOut = highIn;
      if (lowIn  != 15) lowOut  = lowIn;

      out[c] = (highOut << 4) | lowOut;
    }

    spr->lastX = x;
    spr->lastY = y;
    spr->isOnScreen = true;

    renderSprite.pushSprite(x, y);

    if (frame == -1 && spr->totalFrames > 1) {
        spr->currentFrame = (spr->currentFrame + 1) % spr->totalFrames;
    }
  };

  kernelAPI.clearSprite = [](uint32_t spriteHandle) {
    OSSprite_t* spr = (OSSprite_t*)spriteHandle;
    if (!spr || !spr->isOnScreen || !MATRIX_ACTIVE) return;
    spr->isOnScreen = false;

    if (spr->backupSprite) {
        decompressRLEToCanvas(&renderSprite, spr->lastX, spr->lastY, (uint8_t*)spr->backupSprite, spr->backupSize, spr->spriteSize);
        renderSprite.pushSprite(spr->lastX, spr->lastY);
    }
  };

  kernelAPI.freeSprite = [](uint32_t spriteHandle) {
    OSSprite_t* spr = (OSSprite_t*)spriteHandle;
    if (!spr) return;

    if (spr->rawFrames) {
        if (spr->rawFrames[0]) free(spr->rawFrames[0]);
        free(spr->rawFrames);
    }
    if (spr->frameSizes) free(spr->frameSizes);
    if (spr->backupSprite) free(spr->backupSprite);
    free(spr);
  };

  kernelAPI.initGameMatrix = []() -> int {
    if (!MATRIX_ACTIVE) {
      tempSprite.deleteSprite();
      renderSprite.deleteSprite();
      bgCanvas.deleteSprite();

      bgCanvas.setColorDepth(COLOR_DEPTH);
      bgCanvas.createSprite(TFT_WIDTH_DRAW, TFT_HEIGHT_DRAW);
      bgCanvas.createPalette((uint16_t*)ramOSPalette);
    }
    kernelAPI.clear();
    bgCanvas.fillSprite(currentActiveBgPaletteId);
    bgCanvas.pushSprite(0, 0);
    return 1;
  };

  kernelAPI.flushGameMatrix = []() {
    if (MATRIX_ACTIVE) {
      bgCanvas.pushSprite(0, 0);
#if defined(BOARD_JC3248)
     canvas_bridge->flush();
#endif
    }
  };

  kernelAPI.closeGameMatrix = []() {
    renderSprite.deleteSprite();
    tempSprite.deleteSprite();
    bgCanvas.deleteSprite();
    kernelAPI.clear();
  };

  kernelAPI.sysDebugDump = host_sysDebugDump;

  kernelAPI.printAt = terminalPrintAt;
  kernelAPI.random = [] (int min, int max) -> int { return random(min, max); };

  kernelAPI.serialOpen  = host_serialOpen;
  kernelAPI.serialWrite = host_serialWrite;
  kernelAPI.serialRead  = host_serialRead;
  kernelAPI.serialClose = host_serialClose;

  kernelAPI.sdOpen = [](const char* filename, const char* mode) -> void* {
    char fullPath[64];
    snprintf(fullPath, sizeof(fullPath), "/sd%s", filename[0] == '/' ? filename : (std::string("/") + filename).c_str());

    FILE* f = fopen(fullPath, mode);

    return (void*)f;
  };

  kernelAPI.sdRead = [](void* fileHandle, void* buffer, uint32_t size, uint32_t count) -> uint32_t {
    if (!fileHandle || !buffer) return 0;
    fs::File* filePtr = (fs::File*)fileHandle;

    size_t bytesToRead = size * count;
    size_t bytesRead = filePtr->read((uint8_t*)buffer, bytesToRead);

    return bytesRead / size;
  };

  kernelAPI.sdWrite = [](void* fileHandle, const void* buffer, uint32_t size, uint32_t count) -> uint32_t {
    if (!fileHandle || !buffer) return 0;
    fs::File* filePtr = (fs::File*)fileHandle;

    size_t bytesToWrite = size * count;
    size_t bytesWritten = filePtr->write((const uint8_t*)buffer, bytesToWrite);

    return bytesWritten / size;
  };

  kernelAPI.sdClose = [](void* fileHandle) {
    if (fileHandle != nullptr) {
      FILE* f = (FILE*)fileHandle;
      fclose(f);
    }
  };

  kernelAPI.createCollisionMap = [](int x1, int y1, int x2, int y2, int color, int finalCols, int finalRows, int* map) -> uint32_t {
    if (!MATRIX_ACTIVE) return 0;
    uint8_t* inb = (uint8_t*)bgCanvas.frameBuffer(0);
    if (!inb) return 0;

    int stride = bgCanvas.width();
    int w = x2 - x1, h = y2 - y1;

    if (!map) return 0;

    const int W[9] = {
        2, 3, 2,
        3, 4, 3,
        2, 3, 2
    };

    for (int r = 0; r < finalRows; r++) {
        int sy = y1 + ((r * h) / finalRows);
        int ey = y1 + (((r + 1) * h) / finalRows);

        for (int c = 0; c < finalCols; c++) {
            int sx = x1 + ((c * w) / finalCols);
            int ex = x1 + (((c + 1) * w) / finalCols);

            uint8_t S[3][3] = { {0,0,0}, {0,0,0}, {0,0,0} };

            getCell3x3Topology(inb, sx, sy, (ex - sx), (ey - sy), stride, color, S);

            int structuralDotProduct = 0;
            uint8_t* flatS = &S[0][0];
            for (int i = 0; i < 9; i++) {
                structuralDotProduct += flatS[i] * W[i];
            }

            map[(r * finalCols) + c] = (structuralDotProduct < 1) ? 1 : 0;
        }
    }

#if defined(SERIAL_DEBUG)
    for (int r = 0; r < finalRows; r++) {
        if (r < 10) Serial.print("0");
        Serial.print(r); Serial.print(" | ");
        for (int c = 0; c < finalCols; c++) Serial.print(map[(r * finalCols) + c] == 0 ? "██" : "  ");
        Serial.println();
    }
#endif
    return (uint32_t)map;
  };

}
