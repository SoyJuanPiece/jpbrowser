// font.hpp — motor de fuentes TrueType desde cero (parseo TTF + rasterización de glifos)
#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <cstdint>
#include <unordered_map>

namespace jp {

struct GlyphBitmap {
  int w=0, h=0;
  int left=0, top=0;          // offset desde el punto de línea (baseline)
  std::vector<uint8_t> cover; // w*h, 0-255 cobertura AA
  float advance = 0;
};

struct FontFile; // TTF completo en memoria

class Font {
public:
  ~Font();
  Font(const Font&) = delete;
  Font& operator=(const Font&) = delete;
  // abre un archivo .ttf/.ttc (índice 0) o devuelve nullptr
  static std::shared_ptr<Font> open_file(const std::string& path, int ttc_index = 0);

  float units_per_em() const;
  float ascent() const;   // en px para el tamaño dado
  float descent() const;  // positivo hacia abajo
  float line_gap() const;
  float height() const { return ascent() + descent(); } // approx line height

  uint32_t glyph_for_codepoint(uint32_t cp);
  float advance(uint32_t glyph_id, float size);
  // rasteriza glifos a cobertura AA en tamaño px; oblique=aplica sesgo itálico
  // sintético (cuando la familia no tiene cara italic)
  GlyphBitmap rasterize(uint32_t glyph_id, float size, bool oblique = false);

  // familia declarada (nombre del name table)
  const std::string& family() const;
  const std::string& path() const;

  int weight() const;      // 100..900 (OS/2 usWeightClass; fallback nombre)
  bool is_bold() const;    // weight >= 600
  bool is_italic() const;  // cara italic/oblique real

  bool has_cff() const; // OpenType CFF (no soportado aún)

  struct Impl;                 // definido en font.cpp
  std::unique_ptr<Impl> impl;  // interno

private:
  Font() = default;
  friend class FontDb;
};

// Base de datos de fuentes del sistema
class FontDb {
public:
  static FontDb& get();
  void scan_system(); // busca en rutas conocidas (Linux/macOS/Windows)
  void add_font_dir(const std::string& dir);

  // resuelve una pila CSS font-family → Font*, eligiendo la cara más cercana
  // a weight/italic (ej. bold pide DejaVu Sans Bold si existe)
  // generic: "sans-serif"|"serif"|"monospace"|"cursive"|"fantasy"
  std::shared_ptr<Font> resolve(const std::vector<std::string>& families,
                                const std::string& generic = "sans-serif",
                                int weight = 400, bool italic = false);
  std::shared_ptr<Font> default_sans();
  std::shared_ptr<Font> default_serif();
  std::shared_ptr<Font> default_mono();

  size_t count() const;

private:
  FontDb() = default;

  // Índice ligero: se leen solo las tablas name/OS/2 de cada archivo.
  // El TTF completo se carga la primera vez que la página usa esa familia,
  // así arrancar no cuesta cientos de MB en C:/Windows/Fonts.
  struct Entry {
    std::string path;
    std::string family;     // tabla name (o nombre del archivo)
    std::string family_lc;  // family en minúsculas (matching sin asignar)
    int weight = 400;       // OS/2 usWeightClass
    bool italic = false;
    std::shared_ptr<Font> font;  // carga perezosa, se conserva
  };
  std::shared_ptr<Font> load(Entry& e);

  std::vector<Entry> entries;
  // La misma pila (familia, peso, estilo) se repite miles de veces por página;
  // resolverla escaneando todas las fuentes cada vez dominaba el layout.
  std::unordered_map<std::string, std::shared_ptr<Font>> resolve_cache;
  std::shared_ptr<Font> fallback_sans, fallback_serif, fallback_mono;
  bool scanned = false;
};

// utilidades de texto
float measure_text_width(Font* f, float size, std::string_view utf8, float letter_spacing = 0);
// ancho de un codepoint
float measure_cp(Font* f, float size, uint32_t cp, float letter_spacing = 0);

} // namespace jp
