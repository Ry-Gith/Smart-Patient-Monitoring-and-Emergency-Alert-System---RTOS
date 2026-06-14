#include <Arduino.h>
#include <LiquidCrystal_I2C.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <Wire.h>

LiquidCrystal_I2C lcd(0x27, 16, 2);
Adafruit_MPU6050 mpu;

struct PatientVitals {
    int heartRate;
    int oxygen;
    float temperature;
    bool isFallen;
};

QueueHandle_t xVitalsQueue;
TaskHandle_t xEmergencyTaskHandle = NULL;

// Pin Definitions
const int PANIC_BUTTON_PIN = 14;
const int BUZZER_PIN = 13;
const int POT_BPM_PIN = 34;
const int POT_SPO2_PIN = 35;
const int NTC_TEMP_PIN = 32;

volatile bool systemCritical = false;

void IRAM_ATTR vPanicButton_ISR() {
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    vTaskNotifyGiveFromISR(xEmergencyTaskHandle, &xHigherPriorityTaskWoken);
    if (xHigherPriorityTaskWoken) portYIELD_FROM_ISR();
}

void vEmergencyTask(void *pvParameters) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        systemCritical = true;
        digitalWrite(BUZZER_PIN, HIGH);
        
        vTaskDelay(pdMS_TO_TICKS(4000));
        
        digitalWrite(BUZZER_PIN, LOW);
        systemCritical = false;
        xQueueReset(xVitalsQueue); 
    }
}

void vVitalsAcquisitionTask(void *pvParameters) {
    PatientVitals vitals;
    for (;;) {
        if (!systemCritical) {
            vitals.heartRate = map(analogRead(POT_BPM_PIN), 0, 4095, 30, 180);
            vitals.oxygen = map(analogRead(POT_SPO2_PIN), 0, 4095, 70, 100);
            
            // --- KOREKSI TOTAL PERHITUNGAN SUHU ---
            int rawNTC = analogRead(NTC_TEMP_PIN);

            Serial.print("Raw ADC: ");
            Serial.println(rawNTC);
            
            // Gunakan rumus linear y = mx + c
            // Kita kalibrasi 2 titik: 
            // Titik A: rawNTC saat suhu 30C
            // Titik B: rawNTC saat suhu 45C
            // Kamu harus mencari nilai rawNTC ini di Serial Monitor saat simulasi
            
            float val_30C = 1845.0; // GANTI ANGKA INI sesuai hasil pembacaan Serial Monitor saat suhu 30C
            float val_45C = 1230.0; // GANTI ANGKA INI sesuai hasil pembacaan Serial Monitor saat suhu 45C
            
            vitals.temperature = 30.0 + (float)(rawNTC - val_30C) * (45.0 - 30.0) / (val_45C - val_30C);
            // --------------------------------------

            vitals.isFallen = false;

            if (vitals.heartRate > 150 || vitals.heartRate < 40 || 
                vitals.oxygen < 90 || vitals.temperature > 38.0 || vitals.temperature < 35.0) {
                xTaskNotifyGive(xEmergencyTaskHandle);
            }
            
            xQueueOverwrite(xVitalsQueue, &vitals);
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void vFallDetectionTask(void *pvParameters) {
    sensors_event_t a, g, temp;
    for (;;) {
        if (!systemCritical) {
            mpu.getEvent(&a, &g, &temp);
            if (sqrt(sq(a.acceleration.x) + sq(a.acceleration.y) + sq(a.acceleration.z)) > 25.0) {
                PatientVitals fall; fall.isFallen = true;
                xTaskNotifyGive(xEmergencyTaskHandle);
                xQueueOverwrite(xVitalsQueue, &fall);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void vTelemetryTask(void *pvParameters) {
    PatientVitals data;
    lcd.clear(); // Hapus hanya sekali di awal task
    for (;;) {
        if (systemCritical) {
            lcd.setCursor(0, 0); lcd.print("!!! EMERGENCY !!!");
            lcd.setCursor(0, 1); lcd.print("CHECK PATIENT   ");
        } else if (xQueueReceive(xVitalsQueue, &data, pdMS_TO_TICKS(100))) {
            lcd.setCursor(0, 0);
            lcd.print("BPM:"); lcd.print(data.heartRate); lcd.print(" SpO2:"); lcd.print(data.oxygen); lcd.print("%  ");
            lcd.setCursor(0, 1);
            lcd.print("Temp:"); lcd.print(data.temperature, 1); lcd.print("C     ");
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

void setup() {
    Serial.begin(115200);
    pinMode(PANIC_BUTTON_PIN, INPUT_PULLUP);
    pinMode(BUZZER_PIN, OUTPUT);
    lcd.init(); lcd.backlight();
    mpu.begin();
    
    xVitalsQueue = xQueueCreate(1, sizeof(PatientVitals));
    attachInterrupt(digitalPinToInterrupt(PANIC_BUTTON_PIN), vPanicButton_ISR, FALLING);

    xTaskCreatePinnedToCore(vEmergencyTask, "Emergency", 2048, NULL, 4, &xEmergencyTaskHandle, 1);
    xTaskCreatePinnedToCore(vVitalsAcquisitionTask, "Vitals", 2048, NULL, 3, NULL, 1);
    xTaskCreatePinnedToCore(vFallDetectionTask, "FallDet", 2048, NULL, 3, NULL, 1);
    xTaskCreatePinnedToCore(vTelemetryTask, "Telemetry", 2048, NULL, 1, NULL, 1);
}

void loop() {}