// paint.hpp — pinta el árbol de layout en un Canvas
#pragma once
#include "layout.hpp"
#include "canvas.hpp"

namespace jp {

struct PaintOptions {
  float scroll_x = 0, scroll_y = 0;
  float viewport_w = 0, viewport_h = 0;
  float clip_x = 0, clip_y = 0;      // origen del viewport en coords de pantalla
  Element* hover_el = nullptr;       // para resaltar enlaces
};

// pinta el documento completo (sin chrome de navegador)
void paint_document(Canvas& c, LayoutResult& lr, const PaintOptions& opts);

// hit-testing: devuelve el <a href> más alto en (doc_x, doc_y) o nullptr
std::string hit_test_link(LayoutResult& lr, float doc_x, float doc_y);

// elemento bajo el punto (para hover)
Element* hit_test_element(LayoutResult& lr, float doc_x, float doc_y);

} // namespace jp
