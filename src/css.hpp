// css.hpp — parser CSS desde cero: selectores, cascada, herencia, estilos computados
#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <cstdint>
#include <cmath>

namespace jp {

// ======================== valores ========================
struct Color {
  uint8_t r=0,g=0,b=0,a=255;
  bool operator==(const Color& o) const { return r==o.r&&g==o.g&&b==o.b&&a==o.a; }
  uint32_t rgba() const { return (uint32_t)r | ((uint32_t)g<<8) | ((uint32_t)b<<16) | ((uint32_t)a<<24); }
  static Color from_rgb(uint32_t rgb, uint8_t a=255){ return Color{uint8_t(rgb>>16),uint8_t(rgb>>8),uint8_t(rgb),a}; }
};

// longitud: px (resuelto) o auto
struct Length {
  float px = 0;
  bool is_auto = false;
  bool is_percent = false;
  float percent = 0;
  static Length auto_(){ Length l; l.is_auto=true; return l; }
  static Length from_px(float v){ Length l; l.px=v; return l; }
  static Length from_pct(float p){ Length l; l.is_percent=true; l.percent=p; return l; }
  // resuelve contra referencia (para %)
  float resolve(float ref) const {
    if(is_auto) return 0;
    if(is_percent) return ref * percent / 100.f;
    return px;
  }
};

enum class Display { Block, Inline, InlineBlock, None, Flex, Table, TableRow, TableCell, ListItem, FlowRoot };
enum class Position { Static, Relative, Absolute, Fixed, Sticky };
enum class TextAlign { Left, Center, Right, Justify };
enum class FontWeight { Normal=400, Bold=700 };
enum class FlexDirection { Row, RowReverse, Column, ColumnReverse };
enum class JustifyContent { FlexStart, FlexEnd, Center, SpaceBetween, SpaceAround, SpaceEvenly };
enum class AlignItems { FlexStart, FlexEnd, Center, Baseline, Stretch };
enum class Overflow { Visible, Hidden, Auto, Scroll };
enum class BoxSizing { ContentBox, BorderBox };
enum class WhiteSpace { Normal, Nowrap, Pre, PreWrap };
enum class FontStyle { Normal, Italic };
enum class TextDecoration { None, Underline, Overline, LineThrough };
enum class VerticalAlign { Baseline, Top, Middle, Bottom, TextTop, TextBottom, Sub, Super };
enum class BorderStyle { None, Solid, Dashed, Dotted, Double, Groove, Ridge, Inset, Outset };
enum class ListStyleType { Disc, Circle, Square, Decimal, None };

// valores de keywords para pseudo-clases y estados — nada aquí

// ======================== selectores ========================
enum class Combinator { None, Descendant, Child, AdjacentSibling, GeneralSibling };
enum class AttrOp { Exists, Equals, Includes, DashMatch, Prefix, Suffix, Contains };

struct SimpleSelector {
  // compuesto: tipo (o *), #id, .clases, [attrs], :pseudo
  std::string type;                 // vacío = universal/no especificado
  std::vector<std::string> classes;
  std::string id;                   // vacío = sin id
  struct Attr { std::string name; AttrOp op; std::string value; };
  std::vector<Attr> attrs;
  struct Pseudo {
    std::string name;               // hover, first-child, nth-child, not, root...
    std::string arg;                // para :not() y :nth-child()
  };
  std::vector<Pseudo> pseudos;
};

struct CompoundSelector {
  SimpleSelector simple;
  Combinator combinator = Combinator::None; // combinador con el siguiente (izq→der: este combinator conecta al siguiente)
};

struct Selector {
  std::vector<CompoundSelector> parts; // de izquierda a derecha
  int specificity_a=0, specificity_b=0, specificity_c=0;
  int order = 0;                      // posición en la hoja de estilo
  std::string origin;                 // "user-agent" | "user" | "author" | "inline"
  bool important = false;

  void compute_specificity();
  bool matches(struct ElementRef& el, int nth_child_index = -1) const;
};

// ======================== reglas ========================
struct Declaration {
  std::string property;              // minúsculas
  std::string value;                 // valor crudo (para parseo por propiedad)
  bool important = false;
};

struct StyleRule {
  std::vector<Selector> selectors;
  std::vector<Declaration> declarations;
};

struct MediaCondition {
  // simple: (max-width: Npx) / (min-width) / (orientation) / (prefers-color-scheme)
  enum Kind { MaxWidth, MinWidth, MaxHeight, MinHeight, OrientationLandscape, OrientationPortrait, ColorSchemeDark, ColorSchemeLight, Always, Width, Height };
  Kind kind = Always;
  float value = 0;
};

struct Stylesheet {
  std::vector<StyleRule> rules;
  std::vector<std::pair<MediaCondition, Stylesheet>> media_blocks;
  std::string base_url;
};

// ======================== estilos computados ========================
struct Style {
  // box
  Display display = Display::Block;
  Position position = Position::Static;
  Length top=Length::auto_(), right=Length::auto_(), bottom=Length::auto_(), left=Length::auto_();
  Length width=Length::auto_(), height=Length::auto_();
  Length min_width=Length::from_px(0), max_width=Length::from_px(1e9f);
  Length min_height=Length::from_px(0), max_height=Length::from_px(1e9f);
  Length margin[4] = {};   // t r b l
  Length padding[4] = {};
  BoxSizing box_sizing = BoxSizing::ContentBox;

  // bordes: 4 lados
  float border_width[4] = {0,0,0,0};
  BorderStyle border_style[4] = {BorderStyle::None,BorderStyle::None,BorderStyle::None,BorderStyle::None};
  Color border_color[4] = {};
  Length border_radius[4] = {}; // esquinas tl tr br bl (simplificado: px)

  // fondo
  Color background_color{255,255,255,0}; // alpha 0 = transparente
  std::string background_image;          // URL resuelta
  bool background_repeat = true;
  float opacity = 1.f;

  // texto
  Color color{0,0,0,255};
  std::vector<std::string> font_family;  // pila en orden
  float font_size = 16.f;
  int font_weight = 400;
  FontStyle font_style = FontStyle::Normal;
  float line_height = 0;                 // 0 = normal (1.2)
  bool line_height_normal = true;
  TextAlign text_align = TextAlign::Left;
  TextDecoration text_decoration = TextDecoration::None;
  WhiteSpace white_space = WhiteSpace::Normal;
  VerticalAlign vertical_align = VerticalAlign::Baseline;
  float letter_spacing = 0;

  // flex
  FlexDirection flex_direction = FlexDirection::Row;
  JustifyContent justify_content = JustifyContent::FlexStart;
  AlignItems align_items = AlignItems::Stretch;
  float flex_grow = 0, flex_shrink = 1;
  Length flex_basis = Length::auto_();
  float gap = 0;
  float order = 0;

  // overflow / scroll
  Overflow overflow_x = Overflow::Visible, overflow_y = Overflow::Visible;

  // lists
  ListStyleType list_style_type = ListStyleType::Disc;
  bool list_style_inside = true;

  // utilidades
  bool visible = true;                    // visibility: collapse→hidden
  bool is_flex_item = false;
  bool inline_style = false;

  bool inherited_property(const std::string& prop) const;
};

// ======================== API ========================
// Adaptador DOM↔CSS: los selectores combinados (descendiente, hijo, hermanos) usan estos punteros.
struct ElementRef {
  std::string_view tag;
  std::string id;   // dueño: Element::attr() devuelve un temporal
  const std::vector<std::string>* classes = nullptr;
  const std::vector<std::pair<std::string,std::string>>* attributes = nullptr;
  const ElementRef* parent = nullptr;
  const std::vector<ElementRef>* siblings = nullptr; // hermanos elementales del padre (incluye a este)
  int index_in_parent = 0; // 0-based entre hermanos elementales
  bool is_root = false;
  bool hover = false;
  bool link = false;
  bool visited = false;

  std::string_view attr(std::string_view name) const {
    if(!attributes) return {};
    for(auto& [k,v] : *attributes) if(k==name) return v;
    return {};
  }
  bool has_class(std::string_view c) const {
    if(classes){
      for(auto& x : *classes) if(x==c) return true;
    }
    // fallback: parsear el atributo class directamente
    std::string_view ca = attr("class");
    size_t i=0;
    while(i < ca.size()){
      while(i<ca.size() && (ca[i]==' '||ca[i]=='\t'||ca[i]=='\n'||ca[i]=='\r')) i++;
      size_t j=i;
      while(j<ca.size() && ca[j]!=' '&&ca[j]!='\t'&&ca[j]!='\n'&&ca[j]!='\r') j++;
      if(j>i && ca.substr(i,j-i)==c) return true;
      i=j;
    }
    return false;
  }
};

// parsea una hoja de estilo completa
Stylesheet parse_css(std::string_view text, const std::string& base_url);

// evalúa condición media contra viewport
bool media_matches(const MediaCondition& c, float vw, float vh);

// construye un mapa de propiedades para un elemento dado su hoja de estilo + inline
// y las calcula con herencia. `parent` puede ser nullptr para raíz.
struct ComputedInput {
  const Stylesheet* sheet = nullptr;
  std::string inline_style;
  const Style* parent_style = nullptr;
  std::string tag;
  std::string id;
  const std::vector<std::string>* classes = nullptr;
  const std::vector<std::pair<std::string,std::string>>* attributes = nullptr;
  int nth_child_index = 0;
  bool is_root = false;
  float viewport_w = 1280, viewport_h = 800;
  bool hover = false;
  bool link = false;
  bool visited = false;
};

// `self` debe estar enlazado (parent/siblings/index) para que los combinadores funcionen.
// Si es nullptr, se construye uno aislado (solo matchea selectores simples).
Style compute_style(const ComputedInput& in, struct ElementRef* self = nullptr);

// parsea color: #rgb #rrggbb rgb() rgba() named
bool parse_color(std::string_view s, Color& out);
bool parse_length(std::string_view s, Length& out);

} // namespace jp
