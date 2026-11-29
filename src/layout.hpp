// layout.hpp — caja de árbol + algoritmos de layout (block, inline, flex, tabla, absolute)
#pragma once
#include <memory>
#include <vector>
#include <string>
#include <unordered_map>
#include <deque>
#include "html.hpp"
#include "image.hpp"
#include "css.hpp"
#include "font.hpp"

namespace jp {

struct LayoutBox;

struct TextRun {
  std::string text;          // utf-8
  const Style* style = nullptr;
  std::shared_ptr<Font> font;
  float size = 16;
  float x = 0, y = 0;        // baseline absoluta en coords de documento
  float width = 0;
  Element* el = nullptr;     // para hit-testing de enlaces
  std::string href;          // enlace heredado
};

struct LayoutBox {
  enum Kind { Block, Line, Text, Atomic, Anonymous };
  Kind kind = Block;
  Element* el = nullptr;         // nullptr para anónimos
  const Style* style = nullptr;  // computado (puede ser nullptr para Line)
  std::string href;              // enlace más cercano (heredado)

  // geometría border-box en coordenadas absolutas de documento
  float x = 0, y = 0, w = 0, h = 0;
  float seq = -1;              // orden inline original (para re-recolectar tras materializar)
  float padding_left = 0, padding_top = 0, padding_right = 0, padding_bottom = 0;
  float border_left = 0, border_top = 0, border_right = 0, border_bottom = 0;
  float margin_left = 0, margin_top = 0, margin_right = 0, margin_bottom = 0;

  std::vector<std::unique_ptr<LayoutBox>> children;

  // texto (kind==Text): el run completo
  TextRun run;

  // imágenes (kind==Atomic y tiene imagen)
  std::shared_ptr<Image> image;
  float intrinsic_w = 0, intrinsic_h = 0;
  bool is_image = false;
  bool is_replaced_input = false;

  // baseline (para alineación en línea)
  float baseline = 0; // desde top del border-box hasta baseline

  // scroll de contenedor con overflow
  float scroll_x = 0, scroll_y = 0;

  // estado de hover para <a>
  bool hovered = false;

  // estilo propio para cajas anónimas (sin padding/bg heredado)
  Style anon_style;

  float content_x() const { return x + border_left + padding_left; }
  float content_y() const { return y + border_top + padding_top; }
  float content_w() const { return w - border_left - border_right - padding_left - padding_right; }
  float content_h() const { return h - border_top - border_bottom - padding_top - padding_bottom; }

  bool contains(float px, float py) const {
    return px >= x && px < x+w && py >= y && py < y+h;
  }
};

// Árbol de estilos: conserva Style con estabilidad de puntero
struct StyleTree {
  std::deque<Style> storage;
  std::unordered_map<const Element*, const Style*> map;

  const Style* allocate(const Element* el, Style s){
    storage.push_back(std::move(s));
    const Style* p = &storage.back();
    map[el] = p;
    return p;
  }
  const Style* get(const Element* el) const {
    auto it = map.find(el);
    return it==map.end() ? nullptr : it->second;
  }
};

// Construye estilos + caja de árbol + layout para el documento con el ancho dado.
// Devuelve el box raíz (border-box del <body> o del elemento raíz).
struct LayoutResult {
  std::unique_ptr<LayoutBox> root;
  StyleTree styles;
  // referencia a estilos del documento para hit-testing posterior
  float document_height = 0;
  float viewport_w = 0, viewport_h = 0;
};

// UA stylesheet + parseo de <style> + fetch de <link> lo hace el engine;
// aquí recibimos la hoja combinada ya.
LayoutResult layout_document(Document* doc, const Stylesheet& sheet,
                             float viewport_w, float viewport_h);

// re-layout con hover distinto (barato: solo reutiliza estilos si no cambia nada)
// (de momento el engine re-ejecuta layout_document completo)

} // namespace jp
