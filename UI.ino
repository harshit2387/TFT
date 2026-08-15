#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h> 

// ---------------- TFT PINS (Hardware SPI) ----------------
#define TFT_CS   14
#define TFT_DC   21
#define TFT_RST  22
#define TFT_SCK  18
#define TFT_MISO 19
#define TFT_MOSI 23

// ---------------- TOUCH PINS (Custom Library-Free Read) ----------------
#define TOUCH_CLK  18   // Shared with TFT_SCK
#define TOUCH_DIN  23   // Shared with TFT_MOSI
#define TOUCH_DO   4    // Stays exactly on Pin 4!
#define TOUCH_CS   25

// ---------------- FINAL ACCURATE CALIBRATION VALUES ----------------
#define TS_MINX 300
#define TS_MAXX 1000   
#define TS_MINY 400
#define TS_MAXY 1700   

// Screen dimensions in Landscape
#define SCREEN_W 320
#define SCREEN_H 240

// --- CUSTOM 16-BIT COLOR DEFINITIONS ---
#define MY_DARKGREEN 0x03E0
#define MY_MAROON    0x7800
#define MY_YELLOW    0xFFE0

// Initialize display driver only
Adafruit_ST7789 tft = Adafruit_ST7789(TFT_CS, TFT_DC, TFT_RST);

int currentMenu = 0; 

// --- BIT-BANGING TOUCH CONTROLLER READ ENGINE ---
uint16_t readTouchChannel(uint8_t command) {
  uint16_t result = 0;

  pinMode(TOUCH_CLK, OUTPUT);
  pinMode(TOUCH_DIN, OUTPUT);
  digitalWrite(TOUCH_CLK, LOW);

  digitalWrite(TOUCH_CS, LOW);
  delayMicroseconds(2);

  for (int i = 7; i >= 0; i--) {
    digitalWrite(TOUCH_DIN, (command >> i) & 1);
    digitalWrite(TOUCH_CLK, HIGH);
    delayMicroseconds(4);
    digitalWrite(TOUCH_CLK, LOW);
    delayMicroseconds(4);
  }

  for (int i = 11; i >= 0; i--) {
    digitalWrite(TOUCH_CLK, HIGH);
    delayMicroseconds(4);
    if (digitalRead(TOUCH_DO)) {
      result |= (1 << i);
    }
    digitalWrite(TOUCH_CLK, LOW);
    delayMicroseconds(4);
  }

  digitalWrite(TOUCH_CS, HIGH);
  return result;
}

void setup() {
  Serial.begin(115200); 
  delay(500);
  Serial.println("--- Starting Hardware SPI + Final Swapped Calibration Map ---");

  pinMode(TFT_CS, OUTPUT);
  pinMode(TOUCH_CS, OUTPUT);
  pinMode(TOUCH_DO, INPUT);

  digitalWrite(TFT_CS, HIGH);   
  digitalWrite(TOUCH_CS, HIGH); 

  pinMode(TFT_RST, OUTPUT);
  digitalWrite(TFT_RST, HIGH);
  delay(100);
  digitalWrite(TFT_RST, LOW);
  delay(100);
  digitalWrite(TFT_RST, HIGH);
  delay(200);

  tft.init(240, 320);           
  tft.setRotation(1);           // Landscape Mode (320x240)
  
  drawMainMenu();
}

void loop() {
  // STEP A: Pause hardware SPI and disconnect display line
  digitalWrite(TFT_CS, HIGH); 
  SPI.end(); 
  
  // STEP B: Forcefully read data from Pin 4 continuously
  uint16_t rawY = readTouchChannel(0x90); 
  uint16_t rawX = readTouchChannel(0xD0);

  // STEP C: Restart hardware SPI engine so display can draw graphics
  SPI.begin(TFT_SCK, TFT_MISO, TFT_MOSI, TFT_CS);
  digitalWrite(TFT_CS, LOW);

  // Filter out idling data packets
  if (rawX > 100 && rawX < 4000 && rawY > 100 && rawY < 4000) {
    
    // --- STEP 1: CORRECT FOR AXIS SWAP & ROTATION ---
    // Your logs show that moving left-to-right changes rawY, not rawX.
    // So we map rawY to the Screen Width (X) and rawX to the Screen Height (Y).
    int touchX = map(rawY, TS_MINY, TS_MAXY, 0, SCREEN_W);
    int touchY = map(rawX, TS_MINX, TS_MAXX, 0, SCREEN_H);
    
    // --- STEP 2: FIX INVERSIONS ---
    // Flip the coordinates so that pushing the right side highlights the right button
    touchX = SCREEN_W - touchX;
    touchY = SCREEN_H - touchY;

    // Constrain the coordinates to keep them safely within screen bounds
    touchX = constrain(touchX, 0, SCREEN_W);
    touchY = constrain(touchY, 0, SCREEN_H);

    // Print out the corrected coordinates to the serial log
    Serial.print("CORRECTED LIVE -> X: "); Serial.print(touchX);
    Serial.print(" | Y: "); Serial.println(touchY);

    // --- BUTTON PRESS DETECTION ---
    if (currentMenu == 0) {
      // Check Button 1 (Left Box: MODE A)
      // Boundaries are X: 20-140, Y: 140-200
      if (touchX >= 20 && touchX <= 140 && touchY >= 140 && touchY <= 200) {
        executeButtonAction(1);
        delay(800); // Debounce delay
      }
      // Check Button 2 (Right Box: MODE B)
      // Boundaries are X: 180-300, Y: 140-200
      else if (touchX >= 180 && touchX <= 300 && touchY >= 140 && touchY <= 200) {
        executeButtonAction(2);
        delay(800);
      }
    } else {
      // If inside a sub-menu, any touch brings you back to the start page
      currentMenu = 0;
      drawMainMenu();
      delay(800);
    }
  }
  delay(30); 
}

// --- UI DRAWING FUNCTIONS ---
void drawMainMenu() {
  tft.fillScreen(ST77XX_BLACK);
  
  tft.fillRect(0, 0, SCREEN_W, 40, ST77XX_BLUE);
  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(2);
  tft.setCursor(50, 12);
  tft.print("CONTROL PANEL UI");
  
  tft.setTextSize(1);
  tft.setCursor(20, 70);
  tft.setTextColor(ST77XX_GREEN);
  tft.print("System Status: READY");
  tft.setCursor(20, 90);
  tft.setTextColor(ST77XX_WHITE);
  tft.print("Select an option below to begin:");

  tft.fillRect(20, 140, 120, 60, MY_DARKGREEN);
  tft.drawRect(20, 140, 120, 60, ST77XX_WHITE);
  tft.setTextSize(2);
  tft.setCursor(45, 160);
  tft.print("MODE A");

  tft.fillRect(180, 140, 120, 60, MY_MAROON);
  tft.drawRect(180, 140, 120, 60, ST77XX_WHITE);
  tft.setCursor(205, 160);
  tft.print("MODE B");
}

void executeButtonAction(int buttonNum) {
  currentMenu = buttonNum;
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextSize(2);
  tft.setTextColor(ST77XX_WHITE);
  
  if (buttonNum == 1) {
    tft.fillRect(0, 0, SCREEN_W, 40, MY_DARKGREEN);
    tft.setCursor(10, 12);
    tft.print("Mode A Activated");
    tft.setCursor(30, 110);
    tft.print("Running Process A...");
  } 
  else if (buttonNum == 2) {
    tft.fillRect(0, 0, SCREEN_W, 40, MY_MAROON);
    tft.setCursor(10, 12);
    tft.print("Mode B Activated");
    tft.setCursor(30, 110);
    tft.print("Running Process B...");
  }
  
  tft.setTextSize(1);
  tft.setCursor(60, 210);
  tft.setTextColor(MY_YELLOW);
  tft.print("Tap anywhere to return to main menu");
}
