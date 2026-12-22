#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace obs_music_dock {

// Inspects image header bytes and returns MIME type (image/jpeg, image/png, image/webp, image/gif, image/bmp).
std::string DetectImageMime(const std::vector<uint8_t>& bytes);

// Decodes image bytes using Windows Imaging Component (WIC) and picks a vibrant dominant accent color (#rrggbb).
// Returns fallback (#ff4757) if decoding fails or the image is monochrome/empty.
std::string ExtractAccentColor(const std::vector<uint8_t>& bytes, const std::string& fallback = "#ff4757");

} // namespace obs_music_dock
