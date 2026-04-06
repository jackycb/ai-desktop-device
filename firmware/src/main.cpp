/**
 * AI Desktop Companion Robot - XIAO ESP32-S3 Sense Firmware
 *
 * Flow (continuous conversation):
 * 1. Button press  -> Wake up, LED on
 * 2. Capture photo + VAD listen for speech
 * 3. Upload image + audio (mode=emotion_detect) -> play greeting/response
 * 4. Continuous loop: VAD listen -> upload audio (mode=chat) -> play response
 * 5. 2 minutes no speech -> sleep, LED off
 * 6. Button press -> wake up again (go to step 1)
 */

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <driver/i2s.h>
#include <math.h>
#include "esp_camera.h"
#include "config.h"

// ==================== Device State ====================
enum DeviceState {
    STATE_INIT,
    STATE_IDLE,
    STATE_ERROR,
    STATE_CAPTURING,
    STATE_UPLOADING,
    STATE_PLAYING
};

static DeviceState g_state = STATE_INIT;
static volatile bool g_stopRecording = false;

// Upload result for two-round conversation
struct UploadResult {
    bool success;
    String emotion;
    bool needFollowup;
};

// Hardware init status flags — used to prevent false recovery from ERROR state
static bool g_cameraReady  = false;
static bool g_micReady     = false;
static bool g_speakerReady = false;

static const char* stateToString(DeviceState s) {
    switch (s) {
        case STATE_INIT:      return "INIT";
        case STATE_IDLE:      return "IDLE";
        case STATE_ERROR:     return "ERROR";
        case STATE_CAPTURING: return "CAPTURING";
        case STATE_UPLOADING: return "UPLOADING";
        case STATE_PLAYING:   return "PLAYING";
        default:              return "UNKNOWN";
    }
}

static void printMemory(const char* label) {
    Serial.printf("[MEM] %s - Free heap: %d, Free PSRAM: %d\n",
        label, ESP.getFreeHeap(), heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

// ==================== Camera Init ====================
bool initCamera() {
    camera_config_t config;
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer   = LEDC_TIMER_0;
    config.pin_d0       = CAM_PIN_D0;
    config.pin_d1       = CAM_PIN_D1;
    config.pin_d2       = CAM_PIN_D2;
    config.pin_d3       = CAM_PIN_D3;
    config.pin_d4       = CAM_PIN_D4;
    config.pin_d5       = CAM_PIN_D5;
    config.pin_d6       = CAM_PIN_D6;
    config.pin_d7       = CAM_PIN_D7;
    config.pin_xclk     = CAM_PIN_XCLK;
    config.pin_pclk     = CAM_PIN_PCLK;
    config.pin_vsync    = CAM_PIN_VSYNC;
    config.pin_href     = CAM_PIN_HREF;
    config.pin_sccb_sda = CAM_PIN_SIOD;
    config.pin_sccb_scl = CAM_PIN_SIOC;
    config.pin_pwdn     = CAM_PIN_PWDN;
    config.pin_reset    = CAM_PIN_RESET;
    config.xclk_freq_hz = 20000000;
    config.pixel_format = PIXFORMAT_JPEG;
    config.frame_size   = FRAMESIZE_VGA;      // 640x480
    config.jpeg_quality = 12;                  // 0-63, lower is better
    config.fb_count     = 2;
    config.fb_location  = CAMERA_FB_IN_PSRAM;
    config.grab_mode    = CAMERA_GRAB_LATEST;

    esp_err_t err = esp_camera_init(&config);
    if (err != ESP_OK) {
        Serial.printf("[CAM] Init failed: 0x%x\n", err);
        return false;
    }

    sensor_t *s = esp_camera_sensor_get();
    if (s) {
        s->set_brightness(s, 1);
        s->set_saturation(s, 0);
    }

    Serial.println("[CAM] Init OK");
    return true;
}

// ==================== I2S PDM Microphone Init ====================
bool initMicrophone() {
    i2s_config_t i2s_mic_config = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX | I2S_MODE_PDM),
        .sample_rate = I2S_MIC_SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = 1024,
        .use_apll = false,
        .tx_desc_auto_clear = false,
        .fixed_mclk = 0,
    };

    i2s_pin_config_t mic_pin_config = {
        .bck_io_num   = I2S_PIN_NO_CHANGE,
        .ws_io_num    = I2S_MIC_CLK,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num  = I2S_MIC_DATA,
    };

    esp_err_t err = i2s_driver_install(I2S_MIC_PORT, &i2s_mic_config, 0, NULL);
    if (err != ESP_OK) {
        Serial.printf("[MIC] I2S driver install failed: 0x%x\n", err);
        return false;
    }

    err = i2s_set_pin(I2S_MIC_PORT, &mic_pin_config);
    if (err != ESP_OK) {
        Serial.printf("[MIC] I2S pin config failed: 0x%x\n", err);
        return false;
    }

    Serial.println("[MIC] PDM microphone init OK");
    return true;
}

// ==================== I2S Speaker Init ====================
bool initSpeaker() {
    i2s_config_t i2s_spk_config = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
        .sample_rate = I2S_SPK_SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_MSB,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 16,
        .dma_buf_len = 512,
        .use_apll = false,
        .tx_desc_auto_clear = true,
        .fixed_mclk = 0,
    };

    i2s_pin_config_t spk_pin_config = {
        .bck_io_num   = I2S_SPK_BCLK,
        .ws_io_num    = I2S_SPK_LRC,
        .data_out_num = I2S_SPK_DIN,
        .data_in_num  = I2S_PIN_NO_CHANGE,
    };

    esp_err_t err = i2s_driver_install(I2S_SPK_PORT, &i2s_spk_config, 0, NULL);
    if (err != ESP_OK) {
        Serial.printf("[SPK] I2S driver install failed: 0x%x\n", err);
        return false;
    }

    err = i2s_set_pin(I2S_SPK_PORT, &spk_pin_config);
    if (err != ESP_OK) {
        Serial.printf("[SPK] I2S pin config failed: 0x%x\n", err);
        return false;
    }

    Serial.println("[SPK] Init OK");
    return true;
}

// ==================== WiFi Connect ====================
void connectWiFi() {
    Serial.printf("[WIFI] Connecting to %s ...\n", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    WiFi.setSleep(false);

    int retry = 0;
    while (WiFi.status() != WL_CONNECTED && retry < 30) {
        delay(500);
        Serial.print(".");
        retry++;
    }

    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("\n[WIFI] Connected, IP: %s\n", WiFi.localIP().toString().c_str());
    } else {
        Serial.println("\n[WIFI] Connection failed, will retry...");
    }
}

// ==================== Capture Image ====================
camera_fb_t* captureImage() {
    // Discard a few frames to let auto-exposure stabilize
    for (int i = 0; i < 3; i++) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (fb) esp_camera_fb_return(fb);
        delay(100);
    }

    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
        Serial.println("[CAM] Capture failed");
        return nullptr;
    }
    Serial.printf("[CAM] Captured: %d x %d, size: %d bytes\n", fb->width, fb->height, fb->len);
    return fb;
}

// ==================== Button Detection (with debounce) ====================
bool waitForButtonPress(unsigned long timeoutMs) {
    unsigned long start = millis();
    // Wait for previous press to release
    while (digitalRead(BUTTON_PIN) == LOW) {
        if (timeoutMs > 0 && millis() - start > timeoutMs) return false;
        delay(10);
    }
    // Wait for new press
    while (true) {
        if (timeoutMs > 0 && millis() - start > timeoutMs) return false;
        if (digitalRead(BUTTON_PIN) == LOW) {
            delay(50); // debounce
            if (digitalRead(BUTTON_PIN) == LOW) {
                return true;
            }
        }
        delay(10);
    }
}

// ==================== Record Audio (button to stop) ====================
// Max recording RECORD_MAX_SEC seconds, button press stops early
// Returns PCM 16-bit data, caller is responsible for free()
uint8_t* recordAudio(size_t *outSize) {
    size_t maxBytes = I2S_MIC_SAMPLE_RATE * RECORD_MAX_SEC * sizeof(int16_t);

    // Check PSRAM availability before allocation
    size_t freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    Serial.printf("[MIC] Free PSRAM: %d bytes, need: %d bytes\n", freePsram, maxBytes);
    if (freePsram < maxBytes + MIN_FREE_PSRAM) {
        Serial.println("[MIC] Not enough PSRAM for recording");
        *outSize = 0;
        return nullptr;
    }

    uint8_t *audioBuffer = (uint8_t *)ps_malloc(maxBytes);
    if (!audioBuffer) {
        Serial.println("[MIC] PSRAM alloc failed");
        *outSize = 0;
        return nullptr;
    }

    Serial.printf("[MIC] Recording... press button again to stop (max %d sec)\n", RECORD_MAX_SEC);

    // Wait for previous button release
    while (digitalRead(BUTTON_PIN) == LOW) { delay(10); }
    delay(100); // extra debounce

    g_stopRecording = false;
    size_t bytesRead = 0;
    size_t totalRead = 0;
    size_t chunkSize = 1024;
    unsigned long startTime = millis();

    while (totalRead < maxBytes) {
        // Check button press (stop recording)
        if (digitalRead(BUTTON_PIN) == LOW) {
            delay(50); // debounce
            if (digitalRead(BUTTON_PIN) == LOW) {
                Serial.println("[MIC] Button detected, stopping recording");
                break;
            }
        }

        // Check timeout
        if (millis() - startTime > (unsigned long)RECORD_MAX_SEC * 1000) {
            Serial.println("[MIC] Max recording time reached");
            break;
        }

        size_t toRead = min(chunkSize, maxBytes - totalRead);
        i2s_read(I2S_MIC_PORT, audioBuffer + totalRead, toRead, &bytesRead, 100 / portTICK_PERIOD_MS);
        totalRead += bytesRead;
    }

    // Ensure even byte alignment
    totalRead &= ~1;

    float duration = (float)totalRead / (I2S_MIC_SAMPLE_RATE * sizeof(int16_t));
    Serial.printf("[MIC] Recording done: %d bytes (%.1f sec)\n", totalRead, duration);
    *outSize = totalRead;
    return audioBuffer;
}

// ==================== Record Audio with VAD (auto stop on silence) ====================
// Energy-based VAD with consecutive-frame confirmation to avoid noise spikes.
uint8_t* recordAudioVAD(size_t *outSize) {
    size_t maxBytes = I2S_MIC_SAMPLE_RATE * VAD_MAX_SEC * sizeof(int16_t);

    size_t freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    Serial.printf("[VAD] Free PSRAM: %d bytes, need: %d bytes\n", freePsram, maxBytes);
    if (freePsram < maxBytes + MIN_FREE_PSRAM) {
        Serial.println("[VAD] Not enough PSRAM for recording");
        *outSize = 0;
        return nullptr;
    }

    uint8_t *audioBuffer = (uint8_t *)ps_malloc(maxBytes);
    if (!audioBuffer) {
        Serial.println("[VAD] PSRAM alloc failed");
        *outSize = 0;
        return nullptr;
    }

    Serial.printf("[VAD] Listening... (max %d sec, silence %d ms, thresh %d, confirm %d chunks)\n",
                  VAD_MAX_SEC, VAD_SILENCE_MS, VAD_SPEECH_THRESH, VAD_CONFIRM_CHUNKS);

    bool speechConfirmed = false;   // true after VAD_CONFIRM_CHUNKS consecutive loud frames
    int  loudCount = 0;             // consecutive chunks above threshold
    unsigned long silenceStart = 0;
    size_t totalRead = 0;
    unsigned long startTime = millis();
    size_t chunkSize = 1024;

    while (totalRead < maxBytes) {
        // Timeout
        if (millis() - startTime > (unsigned long)VAD_MAX_SEC * 1000) {
            Serial.println("[VAD] Max time reached");
            break;
        }

        // Read chunk
        size_t bytesRead = 0;
        size_t toRead = min(chunkSize, maxBytes - totalRead);
        i2s_read(I2S_MIC_PORT, audioBuffer + totalRead, toRead, &bytesRead, 100 / portTICK_PERIOD_MS);

        if (bytesRead == 0) continue;

        // Calculate RMS energy of this chunk
        int16_t *samples = (int16_t *)(audioBuffer + totalRead);
        int numSamples = bytesRead / 2;
        int64_t energy = 0;
        for (int i = 0; i < numSamples; i++) {
            energy += (int64_t)samples[i] * samples[i];
        }
        int rms = (numSamples > 0) ? (int)sqrt((double)energy / numSamples) : 0;

        totalRead += bytesRead;

        // Skip lead-in period (speaker echo / DMA settling)
        if (millis() - startTime < VAD_LEAD_IN_MS) continue;

        if (rms > VAD_SPEECH_THRESH) {
            loudCount++;
            if (!speechConfirmed && loudCount >= VAD_CONFIRM_CHUNKS) {
                Serial.printf("[VAD] Speech confirmed! (RMS=%d, %d consecutive chunks)\n",
                              rms, loudCount);
                speechConfirmed = true;
            }
            silenceStart = millis(); // reset silence timer on any loud frame
        } else {
            loudCount = 0; // reset consecutive counter on quiet frame
            if (speechConfirmed) {
                if (millis() - silenceStart > VAD_SILENCE_MS) {
                    Serial.println("[VAD] Silence detected after speech, stopping");
                    break;
                }
            }
        }
    }

    totalRead &= ~1; // even alignment
    float duration = (float)totalRead / (I2S_MIC_SAMPLE_RATE * sizeof(int16_t));
    Serial.printf("[VAD] Recording done: %d bytes (%.1f sec), speech=%s\n",
                  totalRead, duration, speechConfirmed ? "yes" : "no");

    if (!speechConfirmed || totalRead == 0) {
        Serial.println("[VAD] No speech detected, discarding");
        free(audioBuffer);
        *outSize = 0;
        return nullptr;
    }

    *outSize = totalRead;
    return audioBuffer;
}

// ==================== Build WAV Header ====================
void buildWavHeader(uint8_t *header, size_t dataSize) {
    uint32_t fileSize = 36 + dataSize;
    uint32_t byteRate = I2S_MIC_SAMPLE_RATE * I2S_MIC_CHANNEL * (I2S_MIC_BITS / 8);
    uint16_t blockAlign = I2S_MIC_CHANNEL * (I2S_MIC_BITS / 8);

    // RIFF header
    memcpy(header, "RIFF", 4);
    memcpy(header + 4, &fileSize, 4);
    memcpy(header + 8, "WAVE", 4);

    // fmt chunk
    memcpy(header + 12, "fmt ", 4);
    uint32_t fmtSize = 16;
    memcpy(header + 16, &fmtSize, 4);
    uint16_t audioFormat = 1; // PCM
    memcpy(header + 20, &audioFormat, 2);
    uint16_t numChannels = I2S_MIC_CHANNEL;
    memcpy(header + 22, &numChannels, 2);
    uint32_t sampleRate = I2S_MIC_SAMPLE_RATE;
    memcpy(header + 24, &sampleRate, 4);
    memcpy(header + 28, &byteRate, 4);
    memcpy(header + 32, &blockAlign, 2);
    uint16_t bitsPerSample = I2S_MIC_BITS;
    memcpy(header + 34, &bitsPerSample, 2);

    // data chunk
    memcpy(header + 36, "data", 4);
    memcpy(header + 40, &dataSize, 4);
}

// ==================== Play PCM via I2S Speaker ====================
static void playPcmBuffer(uint8_t *pcmBuf, size_t totalBytes) {
    // Ensure even byte alignment (16-bit PCM)
    totalBytes &= ~1;
    Serial.printf("[SPK] Playing %d bytes of PCM data\n", totalBytes);

    size_t played = 0;
    while (played < totalBytes) {
        size_t chunk = min((size_t)1024, totalBytes - played);
        chunk &= ~1; // keep aligned
        size_t bw = 0;
        i2s_write(I2S_SPK_PORT, pcmBuf + played, chunk, &bw, portMAX_DELAY);
        played += bw;
    }

    // Write silence to flush DMA buffers
    uint8_t silence[512] = {0};
    for (int i = 0; i < 8; i++) {
        size_t bw;
        i2s_write(I2S_SPK_PORT, silence, sizeof(silence), &bw, portMAX_DELAY);
    }

    Serial.printf("[SPK] Playback done: %d bytes\n", played);
}

// ==================== HTTP Upload and Receive Audio Response ====================
// NOTE: This function takes OWNERSHIP of image (if non-null) and audio (if non-null) buffers.
//       It frees them internally. Caller must NOT free them after this call.
//       Supports: image+audio, image-only, audio-only.
UploadResult uploadAndGetResponse(camera_fb_t *image, uint8_t *audio, size_t audioSize,
                                   const char* mode, const char* emotion) {
    UploadResult result = {false, "", false};

    bool hasImage = (image != nullptr);
    bool hasAudio = (audio != nullptr && audioSize > 0);

    if (!hasImage && !hasAudio) {
        Serial.println("[HTTP] No data to send");
        return result;
    }

    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("[HTTP] WiFi not connected");
        if (image) esp_camera_fb_return(image);
        if (audio) free(audio);
        return result;
    }

    printMemory("Before upload");

    // Build URL with query parameters
    String scheme = SERVER_USE_TLS ? "https" : "http";
    String url = scheme + "://" + SERVER_HOST + ":" + String(SERVER_PORT) + SERVER_PATH;
    url += "?mode=" + String(mode);
    if (strlen(emotion) > 0) {
        url += "&emotion=" + String(emotion);
    }
    Serial.printf("[HTTP] Connecting to %s\n", url.c_str());

    HTTPClient http;

#if SERVER_USE_TLS
    WiFiClientSecure tlsClient;
  #if ALLOW_INSECURE_TLS
    Serial.println("[TLS] WARNING: certificate verification DISABLED (insecure dev mode)");
    tlsClient.setInsecure();
  #else
    static const char* caCert = SERVER_CA_CERT;
    if (caCert[0] == '\0') {
        Serial.println("[TLS] FATAL: SERVER_USE_TLS=1 but SERVER_CA_CERT is empty.");
        Serial.println("[TLS] Define SERVER_CA_CERT in config_local.h or set ALLOW_INSECURE_TLS=1 for dev.");
        if (image) esp_camera_fb_return(image);
        if (audio) free(audio);
        return result;
    }
    tlsClient.setCACert(caCert);
    Serial.println("[TLS] Certificate verification enabled");
  #endif
    http.begin(tlsClient, url);
#else
    WiFiClient plainClient;
    http.begin(plainClient, url);
#endif
    http.setTimeout(60000);

    // Collect response headers we care about
    const char* headerKeys[] = {"X-Emotion", "X-Need-Followup", "X-AI-Reply"};
    http.collectHeaders(headerKeys, 3);

    // Build multipart/form-data
    String boundary = "----ESP32Boundary" + String(millis());
    http.addHeader("Content-Type", "multipart/form-data; boundary=" + boundary);
    http.addHeader("Authorization", String("Bearer ") + DEVICE_TOKEN);

    // WAV header (only needed if we have audio)
    uint8_t wavHeader[44];
    if (hasAudio) buildWavHeader(wavHeader, audioSize);

    // Pre-build multipart strings — flexible for any combination
    String firstBoundary = "--" + boundary + "\r\n";
    String nextBoundary = "\r\n--" + boundary + "\r\n";
    String partEnd = "\r\n--" + boundary + "--\r\n";

    String imageHeader, audioHeader;
    size_t totalSize = 0;

    if (hasImage) {
        imageHeader = firstBoundary +
            "Content-Disposition: form-data; name=\"image\"; filename=\"photo.jpg\"\r\n"
            "Content-Type: image/jpeg\r\n\r\n";
        totalSize += imageHeader.length() + image->len;
    }
    if (hasAudio) {
        audioHeader = (hasImage ? nextBoundary : firstBoundary) +
            "Content-Disposition: form-data; name=\"audio\"; filename=\"record.wav\"\r\n"
            "Content-Type: audio/wav\r\n\r\n";
        totalSize += audioHeader.length() + 44 + audioSize;
    }
    totalSize += partEnd.length();

    // Check PSRAM before allocating body
    size_t freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    Serial.printf("[HTTP] Free PSRAM before body alloc: %d, need: %d\n", freePsram, totalSize);
    if (freePsram < totalSize + MIN_FREE_PSRAM) {
        Serial.println("[HTTP] Not enough PSRAM for request body");
        if (image) esp_camera_fb_return(image);
        if (audio) free(audio);
        http.end();
        return result;
    }

    Serial.printf("[HTTP] Building request body: %d bytes\n", totalSize);
    uint8_t *body = (uint8_t *)ps_malloc(totalSize);
    if (!body) {
        Serial.println("[HTTP] PSRAM alloc failed for body");
        if (image) esp_camera_fb_return(image);
        if (audio) free(audio);
        http.end();
        return result;
    }

    // Copy data into body
    size_t offset = 0;
    if (hasImage) {
        memcpy(body + offset, imageHeader.c_str(), imageHeader.length()); offset += imageHeader.length();
        memcpy(body + offset, image->buf, image->len); offset += image->len;
    }
    if (hasAudio) {
        memcpy(body + offset, audioHeader.c_str(), audioHeader.length()); offset += audioHeader.length();
        memcpy(body + offset, wavHeader, 44); offset += 44;
        memcpy(body + offset, audio, audioSize); offset += audioSize;
    }
    memcpy(body + offset, partEnd.c_str(), partEnd.length()); offset += partEnd.length();

    // Release original buffers early
    if (image) { esp_camera_fb_return(image); image = nullptr; }
    if (audio) { free(audio); audio = nullptr; }

    printMemory("After body build, originals freed");

    // Send request
    Serial.println("[HTTP] Sending request...");
    int httpCode = http.sendRequest("POST", body, totalSize);
    free(body); body = nullptr;

    printMemory("After body sent and freed");
    Serial.printf("[HTTP] Response code: %d\n", httpCode);

    if (httpCode != 200) {
        Serial.printf("[HTTP] Request failed: %d\n", httpCode);
        http.end();
        return result;
    }

    // Parse custom response headers
    if (http.hasHeader("X-Emotion")) {
        result.emotion = http.header("X-Emotion");
        Serial.printf("[HTTP] X-Emotion: %s\n", result.emotion.c_str());
    }
    if (http.hasHeader("X-Need-Followup")) {
        String nf = http.header("X-Need-Followup");
        result.needFollowup = (nf == "true");
        Serial.printf("[HTTP] X-Need-Followup: %s\n", nf.c_str());
    }

    // Read response and play
    int len = http.getSize();
    Serial.printf("[HTTP] Response size: %d bytes\n", len);

    WiFiClient *respStream = http.getStreamPtr();
    if (!respStream) {
        Serial.println("[HTTP] No response stream");
        http.end();
        return result;
    }

    g_state = STATE_PLAYING;

    uint8_t *pcmBuf = nullptr;
    size_t totalRead = 0;

    if (len > 0) {
        if (len > MAX_RESPONSE_SIZE) {
            Serial.printf("[HTTP] Response too large: %d > %d, rejecting\n", len, MAX_RESPONSE_SIZE);
            http.end();
            return result;
        }

        freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        if (freePsram < (size_t)len + MIN_FREE_PSRAM) {
            Serial.printf("[HTTP] Not enough PSRAM for response: free=%d, need=%d\n", freePsram, len);
            http.end();
            return result;
        }

        pcmBuf = (uint8_t *)ps_malloc(len);
        if (!pcmBuf) {
            Serial.println("[HTTP] PSRAM alloc failed for response");
            http.end();
            return result;
        }

        unsigned long lastData = millis();
        while (totalRead < (size_t)len && (millis() - lastData < 10000)) {
            int avail = respStream->available();
            if (avail > 0) {
                size_t toRead = min((size_t)avail, (size_t)len - totalRead);
                int rd = respStream->readBytes(pcmBuf + totalRead, toRead);
                totalRead += rd;
                lastData = millis();
            } else if (respStream->connected()) {
                delay(5);
            } else {
                break;
            }
        }
    } else {
        freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        if (freePsram < MAX_RESPONSE_SIZE + MIN_FREE_PSRAM) {
            Serial.printf("[HTTP] Not enough PSRAM for streamed response: free=%d\n", freePsram);
            http.end();
            return result;
        }

        pcmBuf = (uint8_t *)ps_malloc(MAX_RESPONSE_SIZE);
        if (!pcmBuf) {
            Serial.println("[HTTP] PSRAM alloc failed for streamed response");
            http.end();
            return result;
        }

        unsigned long lastData = millis();
        while ((respStream->available() || respStream->connected()) && (millis() - lastData < 10000)) {
            int avail = respStream->available();
            if (avail > 0) {
                size_t toRead = min((size_t)avail, (size_t)(MAX_RESPONSE_SIZE - totalRead));
                if (toRead == 0) {
                    Serial.println("[HTTP] Response exceeds MAX_RESPONSE_SIZE, truncating");
                    break;
                }
                int rd = respStream->readBytes(pcmBuf + totalRead, toRead);
                totalRead += rd;
                lastData = millis();
            } else {
                delay(5);
            }
        }
    }

    Serial.printf("[HTTP] Read complete: %d bytes\n", totalRead);
    printMemory("After response read");

    if (totalRead > 0 && pcmBuf) {
        playPcmBuffer(pcmBuf, totalRead);
    }

    if (pcmBuf) { free(pcmBuf); pcmBuf = nullptr; }

    http.end();
    printMemory("After cleanup");
    result.success = (totalRead > 0);
    return result;
}

// ==================== Continuous Conversation Loop ====================
// Button press → wake up → capture image + VAD → emotion detect → play
// → continuous VAD chat loop → 2 min idle → sleep
void processButtonPress() {
    if (g_state != STATE_IDLE) {
        Serial.printf("[WARN] Button pressed but state is %s, ignoring\n", stateToString(g_state));
        return;
    }

    Serial.println("\n========== 唤醒！开始对话 ==========");
    printMemory("Start of conversation");
    digitalWrite(LED_BUILTIN, LOW); // LED on (active low)

    // ===== Round 1: Capture image + VAD listen → emotion detect =====
    g_state = STATE_CAPTURING;
    Serial.println("[WAKE] Capturing image...");
    camera_fb_t *image = captureImage();
    if (!image) {
        Serial.println("[ERROR] Capture failed, aborting");
        digitalWrite(LED_BUILTIN, HIGH);
        g_state = STATE_IDLE;
        return;
    }

    if (image->len > MAX_IMAGE_SIZE) {
        Serial.printf("[CAM] Image too large: %d > %d\n", image->len, MAX_IMAGE_SIZE);
        esp_camera_fb_return(image);
        digitalWrite(LED_BUILTIN, HIGH);
        g_state = STATE_IDLE;
        return;
    }

    // VAD listen for first speech (user may or may not speak after pressing button)
    Serial.println("[WAKE] Listening for speech (VAD)...");
    size_t audioSize = 0;
    uint8_t *audioData = recordAudioVAD(&audioSize);
    // audioData may be nullptr if no speech — that's OK, we still send the image

    g_state = STATE_UPLOADING;
    Serial.println("[ROUND 1] Uploading for emotion detection...");
    // uploadAndGetResponse takes ownership of both buffers (handles nullptr audio gracefully)
    UploadResult r1 = uploadAndGetResponse(image, audioData, audioSize, "emotion_detect", "");

    if (!r1.success) {
        Serial.println("========== Round 1 Failed, going to sleep ==========\n");
        digitalWrite(LED_BUILTIN, HIGH);
        g_state = STATE_IDLE;
        return;
    }

    Serial.printf("[ROUND 1] Emotion: %s, needFollowup: %s\n",
                  r1.emotion.c_str(), r1.needFollowup ? "true" : "false");

    // ===== Continuous conversation loop =====
    unsigned long lastSpeechTime = millis();
    int roundNum = 2;
    bool pendingFollowup = r1.needFollowup;   // true when emotion is sad/happy
    String detectedEmotion = r1.emotion;       // carry emotion for followup round

    while (millis() - lastSpeechTime < IDLE_TIMEOUT_MS) {
        // Brief pause after response playback before listening again
        delay(300);

        Serial.printf("\n[LISTEN] Round %d - Waiting for speech... (idle %lu/%d ms, followup=%s)\n",
                      roundNum, millis() - lastSpeechTime, IDLE_TIMEOUT_MS,
                      pendingFollowup ? "yes" : "no");

        g_state = STATE_CAPTURING;
        size_t vadSize = 0;
        uint8_t *vadAudio = recordAudioVAD(&vadSize);

        if (vadAudio && vadSize > 0) {
            // Speech detected — decide mode FIRST, then capture image only if needed
            const char *mode = pendingFollowup ? "followup" : "chat";
            String emotionParam = pendingFollowup ? detectedEmotion : "";

            camera_fb_t *chatImage = nullptr;
            if (pendingFollowup) {
                // followup: audio-only, skip camera to save latency & PSRAM
                Serial.printf("[ROUND %d] Speech detected, followup mode (emotion=%s) — skipping camera\n",
                              roundNum, emotionParam.c_str());
            } else {
                // chat: capture fresh image + audio
                Serial.printf("[ROUND %d] Speech detected, capturing image...\n", roundNum);
                chatImage = captureImage();
                if (chatImage && chatImage->len > MAX_IMAGE_SIZE) {
                    Serial.printf("[CAM] Image too large: %d, skipping image\n", chatImage->len);
                    esp_camera_fb_return(chatImage);
                    chatImage = nullptr;
                }
            }

            g_state = STATE_UPLOADING;
            Serial.printf("[ROUND %d] Uploading %s (image=%s)...\n",
                          roundNum, mode, chatImage ? "yes" : "no");
            // uploadAndGetResponse takes ownership of both buffers
            UploadResult cr = uploadAndGetResponse(chatImage, vadAudio, vadSize, mode, emotionParam.c_str());

            if (cr.success) {
                lastSpeechTime = millis(); // reset idle timer
                if (pendingFollowup) {
                    pendingFollowup = false;  // clear only after successful followup
                    Serial.printf("[ROUND %d] Followup succeeded, reverting to chat mode\n", roundNum);
                }
                Serial.printf("[ROUND %d] %s complete!\n", roundNum, mode);
            } else {
                if (pendingFollowup) {
                    Serial.printf("[ROUND %d] Followup failed, will retry next round (emotion=%s)\n",
                                  roundNum, detectedEmotion.c_str());
                }
                Serial.printf("[ROUND %d] %s upload failed\n", roundNum, mode);
            }
            roundNum++;
        } else {
            // No speech in this VAD cycle
            if (vadAudio) free(vadAudio);
            unsigned long idleMs = millis() - lastSpeechTime;
            Serial.printf("[IDLE] No speech detected (%lu / %d ms)\n", idleMs, IDLE_TIMEOUT_MS);
        }
    }

    // ===== Sleep =====
    Serial.println("\n========== 2分钟无语音，进入睡眠 ==========");
    Serial.println("[SLEEP] Press button to wake up again.\n");
    digitalWrite(LED_BUILTIN, HIGH); // LED off
    g_state = STATE_IDLE;
    printMemory("End of conversation");
}

// ==================== Arduino Setup ====================
void setup() {
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n============================");
    Serial.println("  AI Desktop Device Starting...");
    Serial.println("============================\n");

    printMemory("Boot");

    // LED
    pinMode(LED_BUILTIN, OUTPUT);
    digitalWrite(LED_BUILTIN, HIGH); // off

    // Button (internal pull-up, press to ground)
    pinMode(BUTTON_PIN, INPUT_PULLUP);

    // Init camera
    g_cameraReady = initCamera();
    if (!g_cameraReady) {
        Serial.println("[FATAL] Camera init failed!");
    }

    // Init microphone
    g_micReady = initMicrophone();
    if (!g_micReady) {
        Serial.println("[FATAL] Mic init failed!");
    }

    // Init speaker
    g_speakerReady = initSpeaker();
    if (!g_speakerReady) {
        Serial.println("[FATAL] Speaker init failed!");
    }

    // Log connection mode
    Serial.printf("[CFG] Server: %s://%s:%d%s\n",
        SERVER_USE_TLS ? "https" : "http", SERVER_HOST, SERVER_PORT, SERVER_PATH);
#if SERVER_USE_TLS
  #if ALLOW_INSECURE_TLS
    Serial.println("[CFG] TLS: INSECURE (no cert verification - dev only!)");
  #else
    Serial.println("[CFG] TLS: enabled with CA certificate verification");
  #endif
#else
    Serial.println("[CFG] TLS: disabled (plain HTTP)");
#endif

    // Connect WiFi
    connectWiFi();
    bool wifiOk = (WiFi.status() == WL_CONNECTED);

    if (!g_cameraReady || !g_micReady || !g_speakerReady || !wifiOk) {
        g_state = STATE_ERROR;
        Serial.println("\n[ERROR] System init failed! Status:");
        Serial.printf("  Camera:  %s\n", g_cameraReady  ? "OK" : "FAILED");
        Serial.printf("  Mic:     %s\n", g_micReady      ? "OK" : "FAILED");
        Serial.printf("  Speaker: %s\n", g_speakerReady  ? "OK" : "FAILED");
        Serial.printf("  WiFi:    %s\n", wifiOk          ? "OK" : "FAILED");
        if (!g_cameraReady || !g_micReady || !g_speakerReady) {
            Serial.println("[ERROR] Hardware init failed - manual restart required.");
        } else {
            Serial.println("[ERROR] WiFi failed - will retry automatically.");
        }
        return;
    }

    g_state = STATE_IDLE;
    printMemory("Ready");
    Serial.println("\n[READY] System ready, press button to interact!\n");
}

// ==================== Arduino Loop ====================
void loop() {
    // Error state: blink LED and attempt recovery only if possible
    if (g_state == STATE_ERROR) {
        static unsigned long lastBlink = 0;
        if (millis() - lastBlink > 1000) {
            lastBlink = millis();
            digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));
        }

        // Hardware init failures cannot be recovered at runtime — require restart
        if (!g_cameraReady || !g_micReady || !g_speakerReady) {
            delay(100);
            return;
        }

        // Only WiFi was the problem — periodically retry
        static unsigned long lastRetry = 0;
        if (millis() - lastRetry > 30000) {
            lastRetry = millis();
            if (WiFi.status() != WL_CONNECTED) {
                Serial.println("[WIFI] Error state: attempting reconnect...");
                connectWiFi();
            }
            if (WiFi.status() == WL_CONNECTED) {
                Serial.println("[WIFI] Reconnected! All init conditions met, transitioning to IDLE.");
                g_state = STATE_IDLE;
                digitalWrite(LED_BUILTIN, HIGH); // LED off
            }
        }
        delay(100);
        return;
    }

    // Only accept button press in IDLE state
    if (g_state == STATE_IDLE) {
        static unsigned long lastPress = 0;
        if (digitalRead(BUTTON_PIN) == LOW) {
            unsigned long now = millis();
            if (now - lastPress > BUTTON_DEBOUNCE_MS) {
                lastPress = now;
                processButtonPress();
            }
        }
    }

    // WiFi reconnect check
    static unsigned long lastWiFiCheck = 0;
    if (millis() - lastWiFiCheck > 10000) {
        lastWiFiCheck = millis();
        if (WiFi.status() != WL_CONNECTED) {
            Serial.println("[WIFI] Disconnected, attempting reconnect...");
            connectWiFi();
        }
    }

    delay(50);
}
