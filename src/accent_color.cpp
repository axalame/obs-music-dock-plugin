#include "accent_color.h"

#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace obs_music_dock {

using Microsoft::WRL::ComPtr;

std::string DetectImageMime(const std::vector<uint8_t>& bytes) {
    if (bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF) {
        return "image/jpeg";
    }
    if (bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 0x50 && bytes[2] == 0x4E && bytes[3] == 0x47) {
        return "image/png";
    }
    if (bytes.size() >= 12 && bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' && bytes[3] == 'F' &&
        bytes[8] == 'W' && bytes[9] == 'E' && bytes[10] == 'B' && bytes[11] == 'P') {
        return "image/webp";
    }
    if (bytes.size() >= 6 && bytes[0] == 'G' && bytes[1] == 'I' && bytes[2] == 'F' && bytes[3] == '8') {
        return "image/gif";
    }
    if (bytes.size() >= 2 && bytes[0] == 'B' && bytes[1] == 'M') {
        return "image/bmp";
    }
    return "image/jpeg";
}

namespace {

void RgbToHsl(uint8_t r8, uint8_t g8, uint8_t b8, float& h, float& s, float& l) {
    float r = r8 / 255.0f;
    float g = g8 / 255.0f;
    float b = b8 / 255.0f;
    float maxC = std::max({r, g, b});
    float minC = std::min({r, g, b});
    float delta = maxC - minC;

    l = (maxC + minC) * 0.5f;
    if (delta < 1e-5f) {
        h = 0.0f;
        s = 0.0f;
        return;
    }

    s = l > 0.5f ? delta / (2.0f - maxC - minC) : delta / (maxC + minC);
    if (maxC == r) {
        h = (g - b) / delta + (g < b ? 6.0f : 0.0f);
    } else if (maxC == g) {
        h = (b - r) / delta + 2.0f;
    } else {
        h = (r - g) / delta + 4.0f;
    }
    h *= 60.0f;
}

std::string HslToHex(float h, float s, float l) {
    auto hue2rgb = [](float p, float q, float t) {
        if (t < 0.0f) t += 1.0f;
        if (t > 1.0f) t -= 1.0f;
        if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
        if (t < 0.5f) return q;
        if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
        return p;
    };

    float r, g, b;
    if (s < 1e-4f) {
        r = g = b = l;
    } else {
        float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
        float p = 2.0f * l - q;
        float hk = h / 360.0f;
        r = hue2rgb(p, q, hk + 1.0f / 3.0f);
        g = hue2rgb(p, q, hk);
        b = hue2rgb(p, q, hk - 1.0f / 3.0f);
    }

    auto toByte = [](float x) -> int {
        return static_cast<int>(std::round(std::clamp(x, 0.0f, 1.0f) * 255.0f));
    };
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%02x%02x%02x", toByte(r), toByte(g), toByte(b));
    return buf;
}

struct HueBucket {
    double weight = 0.0;
    double sumR = 0.0;
    double sumG = 0.0;
    double sumB = 0.0;
};

} // namespace

std::string ExtractAccentColor(const std::vector<uint8_t>& bytes, const std::string& fallback) {
    if (bytes.empty()) return fallback;

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory)
    );
    if (FAILED(hr) || !factory) return fallback;

    ComPtr<IWICStream> stream;
    hr = factory->CreateStream(&stream);
    if (FAILED(hr) || !stream) return fallback;

    // WIC InitializeFromMemory accepts non-const BYTE* but does not mutate it.
    hr = stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()));
    if (FAILED(hr)) return fallback;

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) return fallback;

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr) || !frame) return fallback;

    constexpr UINT kSampleSize = 32;
    ComPtr<IWICBitmapScaler> scaler;
    hr = factory->CreateBitmapScaler(&scaler);
    if (FAILED(hr) || !scaler) return fallback;

    hr = scaler->Initialize(frame.Get(), kSampleSize, kSampleSize, WICBitmapInterpolationModeLinear);
    if (FAILED(hr)) return fallback;

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr) || !converter) return fallback;

    hr = converter->Initialize(
        scaler.Get(),
        GUID_WICPixelFormat32bppBGRA,
        WICBitmapDitherTypeNone,
        nullptr,
        0.0f,
        WICBitmapPaletteTypeCustom
    );
    if (FAILED(hr)) return fallback;

    constexpr UINT kStride = kSampleSize * 4;
    std::vector<uint8_t> pixels(kStride * kSampleSize);
    hr = converter->CopyPixels(nullptr, kStride, static_cast<UINT>(pixels.size()), pixels.data());
    if (FAILED(hr)) return fallback;

    // 24 hue buckets (15 degrees each) weighted toward vibrant, well-lit pixels
    constexpr int kBuckets = 24;
    std::array<HueBucket, kBuckets> buckets{};
    double avgR = 0.0, avgG = 0.0, avgB = 0.0, totalAlpha = 0.0;

    for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
        uint8_t b = pixels[i];
        uint8_t g = pixels[i + 1];
        uint8_t r = pixels[i + 2];
        uint8_t a = pixels[i + 3];
        if (a < 128) continue;

        double alphaW = a / 255.0;
        avgR += r * alphaW;
        avgG += g * alphaW;
        avgB += b * alphaW;
        totalAlpha += alphaW;

        float h = 0.0f, s = 0.0f, l = 0.0f;
        RgbToHsl(r, g, b, h, s, l);
        if (s < 0.18f || l < 0.10f || l > 0.92f) continue;

        int idx = static_cast<int>(h / (360.0f / kBuckets)) % kBuckets;
        // Favor higher saturation and mid lightness
        double lumBias = 1.0 - std::abs(static_cast<double>(l) - 0.52) * 1.3;
        double w = alphaW * (0.2 + s * s * 2.5) * std::max(0.15, lumBias);
        buckets[idx].weight += w;
        buckets[idx].sumR += r * w;
        buckets[idx].sumG += g * w;
        buckets[idx].sumB += b * w;
    }

    int bestIdx = -1;
    double bestWeight = 0.0;
    for (int i = 0; i < kBuckets; ++i) {
        if (buckets[i].weight > bestWeight) {
            bestWeight = buckets[i].weight;
            bestIdx = i;
        }
    }

    uint8_t outR, outG, outB;
    if (bestIdx >= 0 && bestWeight > 0.01) {
        outR = static_cast<uint8_t>(std::clamp(buckets[bestIdx].sumR / bestWeight, 0.0, 255.0));
        outG = static_cast<uint8_t>(std::clamp(buckets[bestIdx].sumG / bestWeight, 0.0, 255.0));
        outB = static_cast<uint8_t>(std::clamp(buckets[bestIdx].sumB / bestWeight, 0.0, 255.0));
    } else if (totalAlpha > 0.0) {
        outR = static_cast<uint8_t>(std::clamp(avgR / totalAlpha, 0.0, 255.0));
        outG = static_cast<uint8_t>(std::clamp(avgG / totalAlpha, 0.0, 255.0));
        outB = static_cast<uint8_t>(std::clamp(avgB / totalAlpha, 0.0, 255.0));
    } else {
        return fallback;
    }

    // Clamp lightness and saturation so accent always pops cleanly against dark glass overlays
    float h = 0.0f, s = 0.0f, l = 0.0f;
    RgbToHsl(outR, outG, outB, h, s, l);
    if (s < 0.08f) {
        return fallback;
    }
    s = std::clamp(s, 0.55f, 0.90f);
    l = std::clamp(l, 0.52f, 0.68f);
    return HslToHex(h, s, l);
}

} // namespace obs_music_dock
