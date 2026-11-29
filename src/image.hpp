// image.hpp — decodificación de imágenes desde cero: PNG, JPEG (baseline), GIF
#pragma once
#include <vector>
#include <cstdint>
#include <string>
#include <string_view>
#include <memory>

namespace jp {

struct Image {
  int w = 0, h = 0;
  std::vector<uint8_t> rgba; // w*h*4

  bool valid() const { return w>0 && h>0 && rgba.size() == (size_t)w*h*4; }
};

// detecta formato por magic bytes y decodifica. nullptr si falla o no soportado.
std::shared_ptr<Image> decode_image(const uint8_t* data, size_t len);
std::shared_ptr<Image> decode_image(const std::vector<uint8_t>& data);

// decodificadores individuales (devuelven nullptr si fallan)
std::shared_ptr<Image> decode_png(const uint8_t* data, size_t len);
std::shared_ptr<Image> decode_jpeg(const uint8_t* data, size_t len);
std::shared_ptr<Image> decode_gif(const uint8_t* data, size_t len);

// decodifica data-URL base64 (imágenes) — soporte básico
std::vector<uint8_t> base64_decode(std::string_view in);

} // namespace jp
