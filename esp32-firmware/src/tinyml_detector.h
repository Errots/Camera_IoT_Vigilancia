#pragma once

#include <Arduino.h>
#include <esp_camera.h>
#include <img_converters.h>

// CAMBIA ESTA LÍNEA por el header exacto dentro de lib/<tu_proyecto>/src/ 
#include <project_inferencing.h>
#include "edge-impulse-sdk/dsp/image/image.hpp"

struct TinyMLResult {
    bool ok = false;
    bool person_detected = false;
    float max_confidence = 0.0f;
    uint8_t person_count = 0;
    uint16_t cx = 0;  // Centroide X en coordenadas del modelo (solo FOMO)
    uint16_t cy = 0;  // Centroide Y en coordenadas del modelo (solo FOMO)
    int dsp_ms = 0;
    int inference_ms = 0;
};

class TinyMLDetector {
public:
    bool begin(uint16_t max_cam_width, uint16_t max_cam_height) {
        if (!psramFound()) {
            Serial.println("[TINYML] ERROR: PSRAM no disponible.");
            return false;
        }
        buf_capacity_ = (size_t)max_cam_width * max_cam_height * 3;
        snapshot_buf_ = (uint8_t*)ps_malloc(buf_capacity_);
        if (!snapshot_buf_) {
            Serial.printf("[TINYML] ERROR: No se pudo reservar %u bytes en PSRAM.\n",
                          (unsigned)buf_capacity_);
            return false;
        }
        active_buf_ = snapshot_buf_;
        Serial.printf("[TINYML] Listo | Modelo: %dx%d | Buffer PSRAM: %u KB\n",
                      EI_CLASSIFIER_INPUT_WIDTH,
                      EI_CLASSIFIER_INPUT_HEIGHT,
                      (unsigned)(buf_capacity_ / 1024));
        return true;
    }

    TinyMLResult detect(const camera_fb_t* fb, const char* target_label, float min_conf) {
        TinyMLResult out;
        if (!snapshot_buf_ || !fb || !fb->buf || fb->len == 0) {
            return out;
        }

        size_t needed = (size_t)fb->width * fb->height * 3;
        if (needed > buf_capacity_) {
            Serial.println("[TINYML] ERROR: Resolución del frame excede el buffer PSRAM.");
            return out;
        }

        // 1. Decodifica JPEG a BGR888 en PSRAM
        if (!fmt2rgb888(fb->buf, fb->len, fb->format, snapshot_buf_)) {
            Serial.println("[TINYML] ERROR: Falló fmt2rgb888.");
            return out;
        }

        // 2. Recorte centrado y reescalado in-place al tamaño del modelo (ej. 96x96)
        if (fb->width != EI_CLASSIFIER_INPUT_WIDTH || fb->height != EI_CLASSIFIER_INPUT_HEIGHT) {
            ei::image::processing::crop_and_interpolate_rgb888(
                snapshot_buf_,
                fb->width,
                fb->height,
                snapshot_buf_,
                EI_CLASSIFIER_INPUT_WIDTH,
                EI_CLASSIFIER_INPUT_HEIGHT
            );
        }

        // 3. Ejecuta el clasificador / detector de Edge Impulse
        ei::signal_t signal;
        signal.total_length = EI_CLASSIFIER_INPUT_WIDTH * EI_CLASSIFIER_INPUT_HEIGHT;
        signal.get_data = &TinyMLDetector::getDataCallback;

        ei_impulse_result_t result = { 0 };
        EI_IMPULSE_ERROR err = run_classifier(&signal, &result, false);
        if (err != EI_IMPULSE_OK) {
            Serial.printf("[TINYML] ERROR run_classifier (%d)\n", err);
            return out;
        }

        out.ok = true;
        out.dsp_ms = result.timing.dsp;
        out.inference_ms = result.timing.classification;

#if EI_CLASSIFIER_OBJECT_DETECTION == 1
        // Ruta FOMO (Object Detection)
        for (uint32_t i = 0; i < result.bounding_boxes_count; i++) {
            ei_impulse_result_bounding_box_t bb = result.bounding_boxes[i];
            if (bb.value == 0.0f) continue;

            if (strcmp(bb.label, target_label) == 0 && bb.value >= min_conf) {
                out.person_detected = true;
                out.person_count++;
                if (bb.value > out.max_confidence) {
                    out.max_confidence = bb.value;
                    out.cx = bb.x + (bb.width / 2);
                    out.cy = bb.y + (bb.height / 2);
                }
            }
        }
#else
        // Ruta Clasificación de Imagen (MobileNet)
        for (uint16_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; i++) {
            if (strcmp(ei_classifier_inferencing_categories[i], target_label) == 0) {
                float val = result.classification[i].value;
                if (val >= min_conf) {
                    out.person_detected = true;
                    out.person_count = 1;
                    out.max_confidence = val;
                }
            }
        }
#endif
        return out;
    }

private:
    uint8_t* snapshot_buf_ = nullptr;
    size_t buf_capacity_ = 0;
    inline static uint8_t* active_buf_ = nullptr;

    static int getDataCallback(size_t offset, size_t length, float* out_ptr) {
        size_t pixel_ix = offset * 3;
        for (size_t i = 0; i < length; i++) {
            // fmt2rgb888 escribe BGR; se reordena a 0xRRGGBB para Edge Impulse
            uint32_t r = active_buf_[pixel_ix + 2];
            uint32_t g = active_buf_[pixel_ix + 1];
            uint32_t b = active_buf_[pixel_ix];
            out_ptr[i] = (float)((r << 16) | (g << 8) | b);
            pixel_ix += 3;
        }
        return 0;
    }
};