#ifndef CONFIG_H
#define CONFIG_H

// ==================== WiFi ====================
#ifndef WIFI_SSID
#define WIFI_SSID       "your-wifi-ssid"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD   "your-wifi-password"
#endif

// ==================== Server ====================
#ifndef SERVER_HOST
#define SERVER_HOST     "your-server-ip"
#endif
#ifndef SERVER_PORT
#define SERVER_PORT     5000
#endif
#ifndef SERVER_PATH
#define SERVER_PATH     "/api/analyze"
#endif

// ==================== TLS / HTTPS ====================
// SERVER_USE_TLS: 0 = plain HTTP (dev default), 1 = HTTPS
#ifndef SERVER_USE_TLS
#define SERVER_USE_TLS  0
#endif

// ALLOW_INSECURE_TLS: 1 = skip certificate verification (WiFiClientSecure::setInsecure)
// !! WARNING: Only for development/debugging. NEVER enable in production. !!
#ifndef ALLOW_INSECURE_TLS
#define ALLOW_INSECURE_TLS  0
#endif

// SERVER_CA_CERT: PEM-encoded CA certificate for HTTPS verification.
// When SERVER_USE_TLS=1 and ALLOW_INSECURE_TLS=0, this MUST be defined
// in config_local.h. Example:
//   #define SERVER_CA_CERT  "-----BEGIN CERTIFICATE-----\n...\n-----END CERTIFICATE-----\n"
// You can obtain it with:  openssl s_client -connect your-server:5000 -showcerts
#ifndef SERVER_CA_CERT
#define SERVER_CA_CERT  ""
#endif

// ==================== Device Auth ====================
#ifndef DEVICE_TOKEN
#define DEVICE_TOKEN    "change-me-to-a-secure-token"
#endif

// ==================== Memory & Safety Limits ====================
#ifndef MAX_IMAGE_SIZE
#define MAX_IMAGE_SIZE      (200 * 1024)    // 200KB max image
#endif
#ifndef MAX_AUDIO_SIZE
#define MAX_AUDIO_SIZE      (960 * 1024)    // 960KB max recording (30s * 16000Hz * 2bytes)
#endif
#ifndef MAX_RESPONSE_SIZE
#define MAX_RESPONSE_SIZE   (512 * 1024)    // 512KB max TTS response
#endif
#ifndef MIN_FREE_PSRAM
#define MIN_FREE_PSRAM      (50 * 1024)     // 50KB minimum free PSRAM before allocation
#endif
#ifndef RESPONSE_READ_CHUNK
#define RESPONSE_READ_CHUNK 4096            // chunk size for reading HTTP response
#endif

// ==================== Button ====================
#define BUTTON_PIN      D1              // GPIO2, external button (other end to GND)
#define BUTTON_DEBOUNCE_MS  300         // debounce time

// ==================== Recording ====================
#define I2S_MIC_PORT        I2S_NUM_0
#define I2S_MIC_SAMPLE_RATE 16000       // 16kHz sample rate
#define I2S_MIC_BITS        16          // 16-bit
#define I2S_MIC_CHANNEL     1           // mono
#define RECORD_MAX_SEC      30          // max recording duration (seconds)

// ==================== VAD (Voice Activity Detection) ====================
#define VAD_SILENCE_MS      1500        // stop after 1.5s silence following speech
#define VAD_MAX_SEC         15          // max VAD recording duration
#define VAD_SPEECH_THRESH   1000        // RMS energy threshold for speech detection
                                        // PDM mic noise floor is ~200-500; human speech typically 1500+
#define VAD_LEAD_IN_MS      800         // ignore first 800ms (speaker echo / DMA settling)
#define VAD_CONFIRM_CHUNKS  3           // require N consecutive loud chunks to confirm speech
                                        // prevents single noise spikes from triggering

// ==================== Idle / Sleep ====================
#define IDLE_TIMEOUT_MS     120000      // 2 minutes no speech → go to sleep

// XIAO ESP32S3 Sense onboard PDM microphone pins
#define I2S_MIC_CLK     42             // PDM CLK
#define I2S_MIC_DATA    41             // PDM DATA

// ==================== I2S Audio Output (MAX98357A) ====================
#define I2S_SPK_PORT        I2S_NUM_1
#define I2S_SPK_SAMPLE_RATE 16000
#define I2S_SPK_BITS        16
#define I2S_SPK_BCLK    D0             // GPIO1
#define I2S_SPK_LRC     D4             // GPIO4 (SDA)
#define I2S_SPK_DIN     D2             // GPIO3

// ==================== Camera Pins (XIAO ESP32S3 Sense) ====================
#define CAM_PIN_PWDN    -1
#define CAM_PIN_RESET   -1
#define CAM_PIN_XCLK    10
#define CAM_PIN_SIOD    40
#define CAM_PIN_SIOC    39
#define CAM_PIN_D7      48
#define CAM_PIN_D6      11
#define CAM_PIN_D5      12
#define CAM_PIN_D4      14
#define CAM_PIN_D3      16
#define CAM_PIN_D2      18
#define CAM_PIN_D1      17
#define CAM_PIN_D0      15
#define CAM_PIN_VSYNC   38
#define CAM_PIN_HREF    47
#define CAM_PIN_PCLK    13

#endif // CONFIG_H
